#version 310 es
precision highp float;
in vec2 uv;
uniform highp sampler2D tex,prior,motion;
layout(location=0) out vec4 color;
void main(){
 vec3 f=texture(motion,uv).rgb;
 vec2 d=(f.xy*16.0-8.0)/vec2(textureSize(tex,0));
 vec3 a=texture(prior,uv-d).rgb,b=texture(tex,uv+d).rgb;
 vec3 delta=abs(a-b);
 float confidence=f.z*(1.0-smoothstep(.08,.30,max(max(delta.r,delta.g),delta.b)));
 color=vec4(mix(texture(tex,uv).rgb,.5*(a+b),confidence),1.0);
}
