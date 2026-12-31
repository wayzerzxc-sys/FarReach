#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in mat4 model;
layout(location=7) in vec2 texcoord;
layout(location=8) in vec4 tangent;
layout(location=9) in uvec4 joints;
layout(location=10) in vec4 weights;
layout(location=11) in uint palette;
layout(set=0,binding=3,std430) readonly buffer Bones { mat4 bones[]; };
layout(push_constant) uniform Transform { mat4 vp; } t;
layout(location=0) out vec3 pos;
layout(location=1) out vec3 norm;
layout(location=2) out vec3 tint;
layout(location=3) out vec2 uv;
layout(location=4) out vec4 tanWS;
mat3 cofactorNormalMatrix(mat3 m){
 vec3 c0=cross(m[1],m[2]);
 vec3 c1=cross(m[2],m[0]);
 vec3 c2=cross(m[0],m[1]);
 float det=dot(m[0],c0);
 return det<0.0 ? mat3(-c0,-c1,-c2) : mat3(c0,c1,c2);
}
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
 mat3 linear = mat3(transform);
 mat3 normals = cofactorNormalMatrix(linear);
 pos=(transform*vec4(position,1)).xyz;
 norm=normals*normal;
 tanWS=vec4(linear*tangent.xyz,tangent.w);
 uv=texcoord;
 tint=color;
 gl_Position=t.vp*vec4(pos,1);
}
