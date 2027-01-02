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
invariant gl_Position;
mat3 cofactorNormalMatrix(mat3 m){
 vec3 c0=cross(m[1],m[2]);
 vec3 c1=cross(m[2],m[0]);
 vec3 c2=cross(m[0],m[1]);
 float det=dot(m[0],c0);
 return det<0.0 ? mat3(-c0,-c1,-c2) : mat3(c0,c1,c2);
}
void main(){
 mat4 transform=skinnedModel();
 vec3 p = position;
 vec3 n = normal;
 vec3 tg = tangent.xyz;
 if (morph != 0u) {
  vec4 hdr = bones[morph][0];
  if (hdr.y > 0.5) {
   mat4 delta = bones[morph + 1u + uint(gl_VertexIndex) - uint(hdr.x)];
   p += delta[0].xyz;
   n += delta[1].xyz;
   tg += delta[2].xyz;
  }
  if (hdr.z > 0.5) {
   applyProceduralDeform(p, n, tg, uint(hdr.z));
  }
 }
 mat3 linear = mat3(transform);
 mat3 normals = cofactorNormalMatrix(linear);
 vec4 worldPos = transform * vec4(p, 1.0);
 pos = worldPos.xyz;
 norm = normals * n;
 tanWS = vec4(linear * tg, tangent.w);
 uv = vec4(texcoord, texcoord1);
 tint = color;
 gl_Position = t.vp * worldPos;
}
