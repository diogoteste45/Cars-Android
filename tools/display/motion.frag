#version 310 es
precision highp float;
precision highp int;
in vec2 uv;
uniform highp sampler2D tex,prior;
layout(location=0) out vec4 flow;
float errorAt(vec2 p,vec2 d){
 vec3 delta=abs(textureLod(prior,p-d,0.0).rgb-textureLod(tex,p+d,0.0).rgb);
 return dot(delta,vec3(.25,.5,.25));
}
float sad(vec2 pixel,vec2 v){
 vec2 d=pixel*v;
 vec2 a=3.0*pixel,b=a*vec2(1.0,-1.0);
 return .2*(errorAt(uv,d)+errorAt(uv+a,d)+errorAt(uv-a,d)+
            errorAt(uv+b,d)+errorAt(uv-b,d));
}
void main(){
 vec2 pixel=1.0/vec2(textureSize(tex,0));
 vec2 v=vec2(0);
 float cost=sad(pixel,v);
 if(cost>.015){
  for(int level=0;level<3;level++){
   vec2 center=v;
   for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
    if(x==0&&y==0)continue;
    vec2 trial=center+float(4>>level)*vec2(x,y);
    float score=sad(pixel,trial)+.00018*dot(trial,trial);
    if(score<cost){cost=score;v=trial;}
   }
  }
 }
 flow=vec4((v+8.0)/16.0,1.0-smoothstep(.04,.16,cost),1.0);
}
