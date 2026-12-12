#version 310 es
#extension GL_OES_EGL_image_external_essl3 : require
precision highp float;
in vec2 uv;
uniform highp samplerExternalOES source;
uniform mat4 transform;
layout(location=0) out vec4 color;
void main(){
 color=texture(source,(transform*vec4(uv,0.0,1.0)).xy);
}
