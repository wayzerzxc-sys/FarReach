#version 450
layout(push_constant) uniform Grid {mat4 basis;} g;
layout(location=0) out vec3 ray;
layout(location=1) flat out vec4 origin;
layout(location=2) flat out vec3 sunVector;
layout(location=3) flat out int hemisphere;
void main(){
 hemisphere=gl_InstanceIndex;
 vec2 uv=vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2)*2-1;
 gl_Position=vec4(uv,0,1);
 ray=mat3(g.basis)*vec3(uv,1);
 origin=g.basis[3];
 sunVector=vec3(g.basis[0].w,g.basis[1].w,g.basis[2].w);
}
