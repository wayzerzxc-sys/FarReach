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
void main(){
 mat4 transform = model;
 mat3 normals = mat3(model);
 if (palette != 0u) {
   vec4 w = weights / max(dot(weights,vec4(1)), 1e-6);
   mat4 skin = bones[palette+joints.x]*w.x + bones[palette+joints.y]*w.y
             + bones[palette+joints.z]*w.z + bones[palette+joints.w]*w.w;
   transform = model * skin;
   mat3 linear = mat3(skin);
   if (abs(determinant(linear)) > 1e-8)
     normals *= transpose(inverse(linear));
 }
 pos=(transform*vec4(position,1)).xyz;
 norm=normals*normal;
 tanWS=vec4(mat3(transform)*tangent.xyz,tangent.w);
 uv=texcoord;
 tint=color;
 gl_Position=t.vp*vec4(pos,1);
}
