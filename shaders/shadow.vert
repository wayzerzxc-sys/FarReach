#version 450
layout(location=0) in vec3 position;
layout(location=3) in mat4 model;
#include "deform.glsl"
layout(push_constant) uniform Transform { mat4 vp; } t;
invariant gl_Position;
void main(){
 mat4 transform=skinnedModel();
 vec3 p = position;
 if (morph != 0u) {
  vec4 hdr = bones[morph][0];
  if (hdr.y > 0.5) {
   p += bones[morph + 1u + uint(gl_VertexIndex) - uint(hdr.x)][0].xyz;
  }
  if (hdr.z > 0.5) {
   uint procIdx = uint(hdr.z);
   p = evalProceduralDeform(p, bones[procIdx + 0u], bones[procIdx + 1u]);
  }
 }
 vec4 worldPos = transform * vec4(p, 1.0);
 gl_Position = t.vp * worldPos;
}
