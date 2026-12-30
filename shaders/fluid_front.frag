#version 450
#include "fluid_hit.glsl"
void main() {
  gl_FragDepth = env.camBasis0.w / hitFluid().x;
}
