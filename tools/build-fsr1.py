"""Prepare the optional GLES assets from AMD FidelityFX-FSR a21ffb8.
Pass the upstream checkout, NDK glslc and graphics assets directory.
"""
import pathlib
import subprocess
import sys
import re
import shutil

root, compiler, assets = map(pathlib.Path, sys.argv[1:])
out = assets / "display"
out.mkdir(parents=True, exist_ok=True)
shutil.copyfile(root / "license.txt", out / "AMD-FSR-LICENSE.txt")
for stage in ["easu", "rcas"]:
    source = """#version 310 es
#extension GL_GOOGLE_include_directive : require
precision highp float;
precision highp int;
uniform highp sampler2D tex;
uniform vec2 sizeOut;
layout(location=0) out vec4 color;
#define A_GPU 1
#define A_GLSL 1
#define A_SKIP_EXT 1
#include "ffx_a.h"
#define FSR_%s_F 1
#include "ffx_fsr1.h"
""" % stage.upper()
    source += """
vec4 FsrEasuRF(vec2 p){return textureGather(tex,p,0);}
vec4 FsrEasuGF(vec2 p){return textureGather(tex,p,1);}
vec4 FsrEasuBF(vec2 p){return textureGather(tex,p,2);}
void main(){
 vec2 sz=vec2(textureSize(tex,0));
 uvec4 a,b,c,d;
 FsrEasuCon(a,b,c,d,sz.x,sz.y,sz.x,sz.y,sizeOut.x,sizeOut.y);
 vec3 rgb;
 FsrEasuF(rgb,uvec2(gl_FragCoord.xy),a,b,c,d);
 color=vec4(rgb,1.0);
}
""" if stage=="easu" else """
vec4 FsrRcasLoadF(ivec2 p){
 return texelFetch(tex,clamp(p,ivec2(0),textureSize(tex,0)-1),0);
}
void FsrRcasInputF(inout float r,inout float g,inout float b){}
void main(){
 uvec4 con;
 FsrRcasCon(con,0.6);
 vec3 rgb;
 FsrRcasF(rgb.r,rgb.g,rgb.b,uvec2(gl_FragCoord.xy),con);
 color=vec4(rgb,1.0);
}
"""
    args=[str(compiler),"-E","-fshader-stage=frag","-I"+str(root/"ffx-fsr"),"-"]
    shader=subprocess.check_output(args,input=source,text=True)
    shader=re.sub(r"^#(line|extension).*","",shader,flags=re.M)
    shader=re.sub(r"\n\s*\n","\n",shader)
    # GLSL ES requires explicitly unsigned initializers.
    shader=re.sub(r"(con3?\[[23]\]\s*=\s*)0;",r"\g<1>0u;",shader)
    (out / (stage+".frag")).write_text(shader)
shutil.copytree(pathlib.Path(__file__).with_name("display"), out, dirs_exist_ok=True)
