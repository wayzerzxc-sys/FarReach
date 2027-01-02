#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in mat4 model;
layout(location=7) in vec2 texcoord;
layout(location=14) in vec2 texcoord1;
layout(location=8) in vec4 tangent;
#include "deform.glsl"
layout(push_constant) uniform Transform { mat4 vp; } t;
layout(location=0) out vec3 pos;
layout(location=1) out vec3 norm;
layout(location=2) out vec3 tint;
layout(location=3) out vec4 uv;
layout(location=4) out vec4 tanWS;
mat3 cofactorNormalMatrix(mat3 m){
 vec3 c0=cross(m[1],m[2]);
 vec3 c1=cross(m[2],m[0]);
 vec3 c2=cross(m[0],m[1]);
 float det=dot(m[0],c0);
 return det<0.0 ? mat3(-c0,-c1,-c2) : mat3(c0,c1,c2);
}
void main(){
 mat4 transform=skinnedModel();
 mat4 delta=deformation();
 mat3 linear = mat3(transform);
 mat3 normals = cofactorNormalMatrix(linear);
 pos=(transform*vec4(position+delta[0].xyz,1)).xyz;
 norm=normals*(normal+delta[1].xyz);
 tanWS=vec4(linear*(tangent.xyz+delta[2].xyz),tangent.w);
 uv=vec4(texcoord,texcoord1);
 tint=color;
 gl_Position=t.vp*vec4(pos,1);
}
