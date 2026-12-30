#version 450
#include "fluid_hit.glsl"
layout(set=1,binding=3) uniform sampler2D front;
layout(location=0) out vec4 mass;
void main() {
  vec3 hit = hitFluid();
  float z = env.camBasis0.w / max(texelFetch(front, ivec2(gl_FragCoord.xy), 0).r, 1e-8);
  // Attenuate samples behind the front sheet. Separate jets crossing in
  // screen space should not mix pigments until they actually touch.
  float gap = max(0.0, hit.x - z) / inRadii.x;
  float weight = 1.0 - smoothstep(0.6, 2.4, gap);
  float amount = hit.y * sqrt(hit.z) * inColorOp.a * weight;
  // Integral of the axial weight (1 - x^2) over [-a,a] is 4a/3.
  // Correct for overlap so denser sampling does not darken the jet.
  if (inLife > 1.0)
    amount *= min(1.0, 0.75 * (inLife - 1.0) / inRadii.z);
  mass = vec4(inColorOp.rgb, 1.0) * amount;
}
