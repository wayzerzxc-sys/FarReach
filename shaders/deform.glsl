layout(location=9) in uvec4 joints;
layout(location=10) in vec4 weights;
layout(location=11) in uint palette;
layout(location=12) in uvec4 joints1;
layout(location=13) in vec4 weights1;
layout(location=15) in uint morph;
layout(set=0,binding=3,std430) readonly buffer Bones { mat4 bones[]; };

mat4 deformation() {
 if (morph == 0u) return mat4(0);
 return bones[morph + 1u + uint(gl_VertexIndex) - uint(bones[morph][0].x)];
}
mat4 skinnedModel() {
 if (palette == 0u) return model;
 mat4 skin = mat4(0);
 for (int i=0; i<4; ++i) {
   if (weights[i]>0) skin += bones[palette+joints[i]]*weights[i];
   if (weights1[i]>0) skin += bones[palette+joints1[i]]*weights1[i];
 }
 return model * (skin / max(dot(weights+weights1,vec4(1)),1e-6));
}
