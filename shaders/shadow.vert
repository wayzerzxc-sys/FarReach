#version 450
layout(location=0) in vec3 position;
layout(location=3) in mat4 model;
#include "deform.glsl"
layout(push_constant) uniform Transform { mat4 vp; } t;
void main(){
 mat4 transform=skinnedModel();
 mat4 delta=deformation();
 gl_Position = t.vp * (transform * vec4(position+delta[0].xyz, 1.0));
}
