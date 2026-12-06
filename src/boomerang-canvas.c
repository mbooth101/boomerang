/* Copyright 2026 Mat Booth
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "boomerang-canvas.h"

#include "boomerang-animatable.h"

#include <epoxy/gl.h>

struct _BoomerangCanvas
{
  GtkGLArea parent_instance;

  char *filename;

  int scale_factor; /* UI scale factor from GTK */

  double drag_offset[2];

  bool flashlight_zoom;

  GLuint program;
  GLuint texture;
  GLuint vao;
  GLuint vbo;

  /* shader uniforms */
  GLfloat projection[16];
  GLfloat translate[2];
  GLfloat scale;
  GLfloat resolution[2]; /* size of the viewport */
  GLfloat pointer[2];    /* pointer location in viewport coordinates */
  GLint flashlight_enabled;
  GLint debugging;

  /* animation state */
  BoomerangAnimatable *flashlight_radius;
  BoomerangAnimatable *zoom_level;
  float zoom_anchor_mouse[2]; /* mouse position in normalised device space when the zoom started */
  float zoom_anchor_image[2]; /* screenshot position under the mouse when the zoom started */
};

G_DEFINE_FINAL_TYPE (BoomerangCanvas, boomerang_canvas, GTK_TYPE_GL_AREA)

/* two triangles that cover the entire viewport, given here as (x,y,u,v) tuples */
static const GLfloat geometry[] = {
  // clang-format off
  -1.0f, -1.0f, 0.0f, 1.0f, /* left bottom */
  -1.0f,  1.0f, 0.0f, 0.0f, /* left top */
   1.0f,  1.0f, 1.0f, 0.0f, /* right top */
  -1.0f, -1.0f, 0.0f, 1.0f, /* left bottom */
   1.0f,  1.0f, 1.0f, 0.0f, /* right top */
   1.0f, -1.0f, 1.0f, 1.0f, /* right bottom */
  // clang-format on
};

static GLuint
create_shader (GLenum shader_type, const char *shader_path, GError **error)
{
  GBytes *shader_source = g_resources_lookup_data (shader_path, G_RESOURCE_LOOKUP_FLAGS_NONE, error);
  if (shader_source == NULL)
    return 0;

  GLuint shader = glCreateShader (shader_type);
  const char *src = g_bytes_get_data (shader_source, NULL);
  glShaderSource (shader, 1, &src, NULL);
  g_bytes_unref (shader_source);

  glCompileShader (shader);

  GLint compile_status;
  glGetShaderiv (shader, GL_COMPILE_STATUS, &compile_status);
  if (compile_status == GL_FALSE)
    {
      GLint log_len;
      glGetShaderiv (shader, GL_INFO_LOG_LENGTH, &log_len);

      char *buffer = g_malloc (log_len + 1);
      glGetShaderInfoLog (shader, log_len, NULL, buffer);
      g_set_error (error, GDK_GL_ERROR, GDK_GL_ERROR_COMPILATION_FAILED, "Compilation error in %s shader:\n%s",
                   shader_type == GL_VERTEX_SHADER ? "vertex" : "fragment", buffer);
      g_free (buffer);

      glDeleteShader (shader);
      return 0;
    }

  return shader;
}

static GLuint
create_program (const char *vertex_path, const char *fragment_path, GError **error)
{
  GLuint vertex = create_shader (GL_VERTEX_SHADER, vertex_path, error);
  if (!vertex)
    {
      return 0;
    }

  GLuint fragment = create_shader (GL_FRAGMENT_SHADER, fragment_path, error);
  if (!fragment)
    {
      glDeleteShader (vertex);
      return 0;
    }

  GLuint program = glCreateProgram ();
  glAttachShader (program, vertex);
  glAttachShader (program, fragment);
  glLinkProgram (program);

  GLint link_status;
  glGetProgramiv (program, GL_LINK_STATUS, &link_status);
  if (link_status == GL_FALSE)
    {
      GLint log_len;
      glGetProgramiv (program, GL_INFO_LOG_LENGTH, &log_len);

      char *buffer = g_malloc (log_len + 1);
      glGetProgramInfoLog (program, log_len, NULL, buffer);
      g_set_error (error, GDK_GL_ERROR, GDK_GL_ERROR_LINK_FAILED, "Linkage error in shader program:\n%s", buffer);
      g_free (buffer);

      glDeleteShader (vertex);
      glDeleteShader (fragment);
      glDeleteProgram (program);
      return 0;
    }

  /* we can delete these now because the program will retain a reference to them until the program itself is deleted */
  glDeleteShader (vertex);
  glDeleteShader (fragment);
  return program;
}

static GLuint
create_texture (const char *texture_path, GError **error)
{
  GdkPixbuf *pixbuf = gdk_pixbuf_new_from_file (texture_path, error);
  if (pixbuf == NULL)
    return 0;

  int width = gdk_pixbuf_get_width (pixbuf);
  int height = gdk_pixbuf_get_height (pixbuf);
  int channels = gdk_pixbuf_get_n_channels (pixbuf);
  int format = (channels == 4 ? GL_RGBA : GL_RGB);

  GLuint texture = 0;
  glGenTextures (1, &texture);
  glActiveTexture (GL_TEXTURE0);
  glBindTexture (GL_TEXTURE_2D, texture);
  glTexImage2D (GL_TEXTURE_2D, 0, format, width, height, 0, format, GL_UNSIGNED_BYTE, gdk_pixbuf_get_pixels (pixbuf));
  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

  g_object_unref (pixbuf);

  return texture;
}

static double
canvas_clamp_translation (BoomerangCanvas *canvas, double translation)
{
  double limit = fmax (canvas->scale - 1.0, 0.0);
  return fmin (fmax (translation, -limit), limit);
}

static void
canvas_zoom_changed (BoomerangAnimatable *zoom, gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  canvas->scale = boomerang_animatable_get_value (zoom);

  /* update translation so the same point of the screenshot stays under the mouse */
  for (int i = 0; i < 2; i++)
    {
      double translation = canvas->zoom_anchor_mouse[i] - (canvas->zoom_anchor_image[i] * canvas->scale);
      canvas->translate[i] = canvas_clamp_translation (canvas, translation);
    }

  gtk_gl_area_queue_render (GTK_GL_AREA (data));
}

static void
canvas_flashlight_changed (BoomerangAnimatable *radius, gpointer data)
{
  gtk_gl_area_queue_render (GTK_GL_AREA (data));
}

static void
init_rendering (GtkWidget *widget, GError **error)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (widget);

  gtk_gl_area_make_current (GTK_GL_AREA (widget));

  glClearColor (0, 0, 0, 1.0);
  glFrontFace (GL_CW);
  glCullFace (GL_BACK);
  glEnable (GL_CULL_FACE);

  canvas->flashlight_zoom = false;
  canvas->flashlight_enabled = 0;
  canvas->flashlight_radius = boomerang_animatable_new (widget, 0.3, 0.05, 10.0);
  canvas->zoom_level = boomerang_animatable_new (widget, 1.0, 1.0, 10.0);
  g_signal_connect (canvas->flashlight_radius, "value-changed", G_CALLBACK (canvas_flashlight_changed), canvas);
  g_signal_connect (canvas->zoom_level, "value-changed", G_CALLBACK (canvas_zoom_changed), canvas);

  canvas->scale = 1;
  canvas->translate[0] = canvas->translate[1] = 0;

  /* initialise shader program */

  canvas->program = create_program ("/shaders/vertex.glsl", "/shaders/fragment.glsl", error);
  if (!canvas->program)
    return;

  /* initialise texture */

  canvas->texture = create_texture (canvas->filename, error);
  if (!canvas->texture)
    return;

  GLint screenshot_texture_loc = glGetUniformLocation (canvas->program, "screenshotTexture");
  glUniform1i (screenshot_texture_loc, canvas->texture);

  /* initialise geometry buffers */

  glGenVertexArrays (1, &canvas->vao);
  glBindVertexArray (canvas->vao);

  glGenBuffers (1, &canvas->vbo);
  glBindBuffer (GL_ARRAY_BUFFER, canvas->vbo);
  glBufferData (GL_ARRAY_BUFFER, sizeof (geometry), geometry, GL_STATIC_DRAW);

  GLint poscoord = glGetAttribLocation (canvas->program, "posCoord");
  GLint texcoord = glGetAttribLocation (canvas->program, "texCoord");
  glBindVertexArray (canvas->vao);
  glVertexAttribPointer (poscoord, 2, GL_FLOAT, false, 4 * sizeof (GLfloat), (void *)0);
  glVertexAttribPointer (texcoord, 2, GL_FLOAT, false, 4 * sizeof (GLfloat), (void *)8);
  glEnableVertexAttribArray (poscoord);
  glEnableVertexAttribArray (texcoord);
}

static void
canvas_zoom (BoomerangCanvas *canvas, float direction)
{
  float factor = 1.0 + (0.1 * direction);

  /* holding ctrl resizes the flashlight instead of zooming the screenshot */
  if (canvas->flashlight_zoom)
    {
      BoomerangAnimatable *radius = canvas->flashlight_radius;
      boomerang_animatable_start (radius, boomerang_animatable_get_target (radius) * factor);
      return;
    }

  /* get mouse position in normalised device space (i.e. such that the viewport spans -1 to 1) */
  canvas->zoom_anchor_mouse[0] = (2.0f * canvas->pointer[0] / canvas->resolution[0]) - 1.0f;
  canvas->zoom_anchor_mouse[1] = (2.0f * canvas->pointer[1] / canvas->resolution[1]) - 1.0f;

  /* get mouse position in screenshot space (i.e. such that the screenshot spans -1 to 1) */
  canvas->zoom_anchor_image[0] = (canvas->zoom_anchor_mouse[0] - canvas->translate[0]) / canvas->scale;
  canvas->zoom_anchor_image[1] = (canvas->zoom_anchor_mouse[1] - canvas->translate[1]) / canvas->scale;

  /* scale from the target rather than the current value, so that rapid zooming accumulates */
  BoomerangAnimatable *zoom = canvas->zoom_level;
  boomerang_animatable_start (zoom, boomerang_animatable_get_target (zoom) * factor);
}

static gboolean
canvas_scroll (GtkEventControllerScroll *controller, gdouble dx, gdouble dy, gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  canvas_zoom (canvas, -dy);

  gtk_gl_area_queue_render (GTK_GL_AREA (data));
  return TRUE;
}

static gboolean
canvas_key_pressed (GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                    gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  /* holding ctrl zooms the flashlight area instead of the screenshot */
  if (keyval == GDK_KEY_Control_L || keyval == GDK_KEY_Control_R)
    {
      canvas->flashlight_zoom = true;
      /* returning false after handling CTRL allows other handlers to handle other shortcut combos */
      return FALSE;
    }

  if (keyval == GDK_KEY_f)
    canvas->flashlight_enabled = canvas->flashlight_enabled ? 0 : 1;
  else if (keyval == GDK_KEY_equal || keyval == GDK_KEY_plus)
    canvas_zoom (canvas, 1);
  else if (keyval == GDK_KEY_minus || keyval == GDK_KEY_underscore)
    canvas_zoom (canvas, -1);
  else if (keyval == GDK_KEY_F12)
    canvas->debugging = canvas->debugging ? 0 : 1;
  else
    return FALSE;

  gtk_gl_area_queue_render (GTK_GL_AREA (data));
  return TRUE;
}

static void
canvas_key_released (GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state,
                     gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  if (keyval == GDK_KEY_Control_L || keyval == GDK_KEY_Control_R)
    canvas->flashlight_zoom = false;
}

static void
canvas_motion (GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  /* use the UI scale factor to convert from widget coordinates to viewport coordinates */
  canvas->pointer[0] = x * canvas->scale_factor;
  canvas->pointer[1] = y * canvas->scale_factor;

  /* widget coordinates have an inverted y-axis compared to the viewport */
  canvas->pointer[1] = canvas->resolution[1] - canvas->pointer[1];

  gtk_gl_area_queue_render (GTK_GL_AREA (data));
}

static void
canvas_drag_update (GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  /* use the UI scale factor to convert from widget offset to viewport offset,
   * and inverting the y-axis accordingly */
  canvas->drag_offset[0] = 2.0 * offset_x * canvas->scale_factor / canvas->resolution[0];
  canvas->drag_offset[1] = -2.0 * offset_y * canvas->scale_factor / canvas->resolution[1];

  /* clamp dragging so we can't pull the edge of the screenshot in from the edge of the screen */
  for (int i = 0; i < 2; i++)
    {
      double proposed = canvas->translate[i] + canvas->drag_offset[i];
      canvas->drag_offset[i] = canvas_clamp_translation (canvas, proposed) - canvas->translate[i];
    }

  gtk_gl_area_queue_render (GTK_GL_AREA (data));
}

static void
canvas_drag_end (GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer data)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (data);

  canvas_drag_update (gesture, offset_x, offset_y, data);

  canvas->translate[0] += canvas->drag_offset[0];
  canvas->translate[1] += canvas->drag_offset[1];
  canvas->drag_offset[0] = 0.0;
  canvas->drag_offset[1] = 0.0;
}

static void
canvas_realize (GtkWidget *widget)
{
  GError *error = NULL;
  init_rendering (widget, &error);
  if (error)
    {
      gtk_gl_area_set_error (GTK_GL_AREA (widget), error);
      g_error_free (error);
    }

  GtkEventController *motion_controller = gtk_event_controller_motion_new ();
  gtk_widget_add_controller (widget, motion_controller);
  g_signal_connect (motion_controller, "enter", G_CALLBACK (canvas_motion), widget);
  g_signal_connect (motion_controller, "motion", G_CALLBACK (canvas_motion), widget);

  GtkGesture *drag_gesture = gtk_gesture_drag_new ();
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (drag_gesture));
  g_signal_connect (drag_gesture, "drag-update", G_CALLBACK (canvas_drag_update), widget);
  g_signal_connect (drag_gesture, "drag-end", G_CALLBACK (canvas_drag_end), widget);

  GtkEventController *scroll_controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  gtk_widget_add_controller (widget, scroll_controller);
  g_signal_connect (scroll_controller, "scroll", G_CALLBACK (canvas_scroll), widget);

  GtkEventController *key_controller = gtk_event_controller_key_new ();
  gtk_widget_add_controller (widget, key_controller);
  g_signal_connect (key_controller, "key-pressed", G_CALLBACK (canvas_key_pressed), widget);
  g_signal_connect (key_controller, "key-released", G_CALLBACK (canvas_key_released), widget);
}

static void
canvas_unrealize (GtkWidget *widget)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (widget);

  gtk_gl_area_make_current (GTK_GL_AREA (widget));

  if (canvas->vbo)
    glDeleteBuffers (1, &canvas->vbo);
  if (canvas->vao)
    glDeleteVertexArrays (1, &canvas->vao);
  if (canvas->texture)
    glDeleteTextures (1, &canvas->texture);
  if (canvas->program)
    glDeleteProgram (canvas->program);

  g_clear_object (&canvas->flashlight_radius);
  g_clear_object (&canvas->zoom_level);
}

static void
canvas_resize (GtkGLArea *widget, int width, int height)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (widget);

  /* store the viewport resolution for later */
  canvas->resolution[0] = width;
  canvas->resolution[1] = height;

  /* this the same UI scale factor used by the underlying gl area widget to determine the size of the viewport,
   * and therefore the dimensions passed into this function */
  canvas->scale_factor = gtk_widget_get_scale_factor (GTK_WIDGET (widget));

  glViewport (0, 0, (GLint)width, (GLint)height);

  /* compute an orthographic projection */
  GLfloat left = -1.0f;
  GLfloat right = 1.0f;
  GLfloat bottom = -1.0f;
  GLfloat top = 1.0f;
  GLfloat near = -1.0f;
  GLfloat far = 1.0f;
  canvas->projection[0] = 2.0f / (right - left);
  canvas->projection[1] = 0.0f;
  canvas->projection[2] = 0.0f;
  canvas->projection[3] = 0.0f;
  canvas->projection[4] = 0.0f;
  canvas->projection[5] = 2.0f / (top - bottom);
  canvas->projection[6] = 0.0f;
  canvas->projection[7] = 0.0f;
  canvas->projection[8] = 0.0f;
  canvas->projection[9] = 0.0f;
  canvas->projection[10] = -2.0f / (far - near);
  canvas->projection[11] = 0.0f;
  canvas->projection[12] = -(right + left) / (right - left);
  canvas->projection[13] = -(top + bottom) / (top - bottom);
  canvas->projection[14] = -(far + near) / (far - near);
  canvas->projection[15] = 1.0f;
}

static gboolean
canvas_render (GtkGLArea *widget, GdkGLContext *context)
{
  BoomerangCanvas *canvas = BOOMERANG_CANVAS (widget);

  glClear (GL_COLOR_BUFFER_BIT);

  glUseProgram (canvas->program);
  glActiveTexture (GL_TEXTURE0);
  glBindTexture (GL_TEXTURE_2D, canvas->texture);
  glBindVertexArray (canvas->vao);

  GLint projection_loc = glGetUniformLocation (canvas->program, "projection");
  glUniformMatrix4fv (projection_loc, 1, GL_FALSE, &canvas->projection[0]);

  GLint translate_loc = glGetUniformLocation (canvas->program, "translate");
  glUniform2f (translate_loc, canvas->translate[0] + canvas->drag_offset[0],
               canvas->translate[1] + canvas->drag_offset[1]);

  GLint scale_loc = glGetUniformLocation (canvas->program, "scale");
  glUniform1f (scale_loc, canvas->scale);

  GLint resolution_loc = glGetUniformLocation (canvas->program, "resolution");
  glUniform2f (resolution_loc, canvas->resolution[0], canvas->resolution[1]);

  GLint pointer_loc = glGetUniformLocation (canvas->program, "pointer");
  glUniform2f (pointer_loc, canvas->pointer[0], canvas->pointer[1]);

  GLint fenabled_loc = glGetUniformLocation (canvas->program, "fenabled");
  glUniform1i (fenabled_loc, canvas->flashlight_enabled);

  GLint fradius_loc = glGetUniformLocation (canvas->program, "fradius");
  glUniform1f (fradius_loc, boomerang_animatable_get_value (canvas->flashlight_radius));

  /* below here uniforms used only for shader debugging */

  GLint debugging_loc = glGetUniformLocation (canvas->program, "debugging");
  glUniform1i (debugging_loc, canvas->debugging);

  GLint fradius_start_loc = glGetUniformLocation (canvas->program, "fradiusStart");
  glUniform1f (fradius_start_loc, boomerang_animatable_get_start (canvas->flashlight_radius));

  GLint fradius_target_loc = glGetUniformLocation (canvas->program, "fradiusTarget");
  glUniform1f (fradius_target_loc, boomerang_animatable_get_target (canvas->flashlight_radius));

  glDrawArrays (GL_TRIANGLES, 0, 6);

  glFlush ();

  return TRUE;
}

static void
boomerang_canvas_class_init (BoomerangCanvasClass *klass)
{
  GtkGLAreaClass *glarea_class = GTK_GL_AREA_CLASS (klass);
  glarea_class->resize = canvas_resize;
  glarea_class->render = canvas_render;
}

static void
boomerang_canvas_init (BoomerangCanvas *canvas)
{
  g_signal_connect (canvas, "realize", G_CALLBACK (canvas_realize), NULL);
  g_signal_connect (canvas, "unrealize", G_CALLBACK (canvas_unrealize), NULL);
}

void
boomerang_canvas_set_filename (BoomerangCanvas *canvas, const char *filename)
{
  g_return_if_fail (BOOMERANG_IS_CANVAS (canvas));

  canvas->filename = g_strdup (filename);
}
