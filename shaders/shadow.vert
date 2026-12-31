#version 450
layout(location=0) in vec3 position;
layout(location=3) in mat4 model;
layout(location=9) in uvec4 joints;
layout(location=10) in vec4 weights;
layout(location=11) in uint palette;
layout(set=0,binding=3,std430) readonly buffer Bones { mat4 bones[]; };
layout(push_constant) uniform Transform { mat4 vp; } t;
void main(){
 mat4 transform = model;
 if (palette != 0u) {
   vec4 w = weights / max(dot(weights,vec4(1)), 1e-6);
   mat4 skin = bones[palette+joints.x]*w.x;
   if (w.y > 0.0001) skin += bones[palette+joints.y]*w.y;
   if (w.z > 0.0001) skin += bones[palette+joints.z]*w.z;
   if (w.w > 0.0001) skin += bones[palette+joints.w]*w.w;
   transform = model * skin;
 }
 gl_Position = t.vp * (transform * vec4(position, 1.0));
}
