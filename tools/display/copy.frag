#version 310 es
precision highp float;
in vec2 uv;
uniform highp sampler2D tex;
layout(location=0) out vec4 color;
void main(){color=texture(tex,uv);}
