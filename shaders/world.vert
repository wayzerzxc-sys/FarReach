#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in mat4 model;
layout(location=7) in vec2 texcoord;
layout(location=8) in vec4 tangent;
layout(push_constant) uniform Transform { mat4 vp; } t;
layout(location=0) out vec3 pos;
layout(location=1) out vec3 norm;
layout(location=2) out vec3 tint;
layout(location=3) out vec2 uv;
layout(location=4) out vec4 tanWS;
void main(){
 pos=(model*vec4(position,1)).xyz;
 norm=mat3(model)*normal;
 tanWS=vec4(mat3(model)*tangent.xyz,tangent.w);
 uv=texcoord;
 tint=color;
 gl_Position=t.vp*vec4(pos,1);
}
