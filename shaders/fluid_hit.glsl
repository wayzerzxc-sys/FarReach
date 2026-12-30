layout(location=0) in vec3 inCenterRel;
layout(location=1) in vec3 inRayRel;
layout(location=2) in vec3 inAxisU;
layout(location=3) in vec3 inAxisW;
layout(location=4) in vec3 inAxisT;
layout(location=5) in vec3 inRadii;
layout(location=6) flat in vec4 inColorOp;
layout(location=7) in float inLife;


#include "env_block.glsl"
layout(set=1,binding=0) uniform sampler2D sceneDepth;

// Intersect in ellipsoid space. The cross product avoids subtracting
// near-equal squared distances for subpixel droplets far from the camera.
vec3 hitFluid() {
  vec3 ray = normalize(inRayRel);
  mat3 basis = transpose(mat3(inAxisU, inAxisW, inAxisT));
  vec3 ro = basis * (-inCenterRel) / inRadii;
  vec3 rd = basis * ray / inRadii;
  float invA = 1.0 / dot(rd, rd);
  vec3 perp = cross(ro, rd);
  float h = 1.0 - dot(perp, perp) * invA;
  if (h <= 0.0 || inColorOp.a < 0.005) discard;
  float mid = -dot(ro, rd) * invA;
  float halfChord = sqrt(h * invA);
  float forward = dot(ray, env.camBasis2.xyz);
  float nearZ = env.camBasis0.w;
  float z0 = max(nearZ, (mid - halfChord) * forward);
  float z1 = (mid + halfChord) * forward;
  float opaque = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
  z1 = min(z1, nearZ / max(opaque, 1e-8));
  if (z1 <= z0) discard;
  return vec3(z0, (z1 - z0) / max(forward, 0.001), h);
}
