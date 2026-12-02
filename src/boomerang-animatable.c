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

#include "boomerang-animatable.h"
#include "glib.h"

#include <math.h>

#define ANIMATION_DURATION 0.5 /* seconds */

enum
{
  VALUE_CHANGED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _BoomerangAnimatable
{
  GObject parent_instance;

  GtkWidget *widget;

  unsigned id;

  float value;
  float start;
  float target;

  float min;
  float max;

  double accumulated_seconds;

  int64_t last_time;
};

G_DEFINE_FINAL_TYPE (BoomerangAnimatable, boomerang_animatable, G_TYPE_OBJECT)

static double
ease_out_cubic (double timestep)
{
  /* cubic easing curve gives fast initial motion and slows down towards the finish */
  return 1 - pow (1 - timestep, 3);
}

static gboolean
animate_cb (GtkWidget *widget, GdkFrameClock *frame_clock, gpointer data)
{
  BoomerangAnimatable *anim = BOOMERANG_ANIMATABLE (data);

  /* calculate the time since last frame and add it to the accumulated time since the start of the animation */
  int64_t current_time = gdk_frame_clock_get_frame_time (frame_clock);
  if (anim->last_time > 0)
    {
      anim->accumulated_seconds += (current_time - anim->last_time) / (double)G_USEC_PER_SEC;
    }
  anim->last_time = current_time;

  gboolean done = G_SOURCE_CONTINUE;
  if (anim->accumulated_seconds < ANIMATION_DURATION)
    {
      double progress = ease_out_cubic (anim->accumulated_seconds / ANIMATION_DURATION);
      anim->value = anim->start + ((anim->target - anim->start) * progress);
    }
  else
    {
      /* animation has finished */
      anim->value = anim->target;
      done = G_SOURCE_REMOVE;
    }

  g_signal_emit (anim, signals[VALUE_CHANGED], 0);
  return done;
}

static void
animate_end_cb (gpointer data)
{
  BoomerangAnimatable *anim = BOOMERANG_ANIMATABLE (data);
  anim->id = 0;
  anim->last_time = 0;
}

static void
boomerang_animatable_dispose (GObject *object)
{
  BoomerangAnimatable *anim = BOOMERANG_ANIMATABLE (object);

  /* ensure callback is removed if we're disposed mid-animation */
  if (anim->id)
    gtk_widget_remove_tick_callback (anim->widget, anim->id);

  G_OBJECT_CLASS (boomerang_animatable_parent_class)->dispose (object);
}

static void
boomerang_animatable_class_init (BoomerangAnimatableClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  object_class->dispose = boomerang_animatable_dispose;

  /* emitted on every frame of an animation, including the final frame */
  signals[VALUE_CHANGED] = g_signal_new ("value-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
                                         NULL, G_TYPE_NONE, 0);
}

static void
boomerang_animatable_init (BoomerangAnimatable *anim)
{
  anim->id = 0;
}

void
boomerang_animatable_start (BoomerangAnimatable *anim, float target)
{
  /* reset start conditions animation */
  anim->accumulated_seconds = 0;
  anim->start = anim->value;

  /* set new target value */
  anim->target = target;
  anim->target = fmaxf (anim->target, anim->min);
  anim->target = fminf (anim->target, anim->max);

  /* add callback if animation is not already in progress */
  if (!anim->id && anim->target != anim->start)
    {
      anim->id = gtk_widget_add_tick_callback (anim->widget, animate_cb, anim, animate_end_cb);
    }
}

float
boomerang_animatable_get_value (BoomerangAnimatable *anim)
{
  return anim->value;
}

float
boomerang_animatable_get_start (BoomerangAnimatable *anim)
{
  return anim->start;
}

float
boomerang_animatable_get_target (BoomerangAnimatable *anim)
{
  return anim->target;
}

BoomerangAnimatable *
boomerang_animatable_new (GtkWidget *widget, float start, float min, float max)
{
  BoomerangAnimatable *anim = g_object_new (BOOMERANG_TYPE_ANIMATABLE, NULL);

  anim->widget = widget;

  anim->value = start;
  anim->start = start;
  anim->target = start;

  anim->min = min;
  anim->max = max;

  return anim;
}
