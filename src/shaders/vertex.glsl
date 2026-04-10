#version 300 es
precision mediump float;

in vec2 posCoord;
in vec2 texCoord;
out vec2 textureCoord;

uniform mat4 projection;
uniform vec2 translate;
uniform float scale;

void main()
{
  textureCoord = texCoord;

  mat4 transformation = mat4(1.0);
  transformation[0][0] = scale;
  transformation[1][1] = scale;
  transformation[3][0] = translate.x;
  transformation[3][1] = translate.y;

  gl_Position = projection * transformation * vec4(posCoord, 0.0, 1.0);
}