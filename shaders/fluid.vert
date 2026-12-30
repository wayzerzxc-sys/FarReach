#version 450

layout(location=0) in vec2 inCorner; // [-1, 1] quad corner

// Per-instance attributes (binding 1, 48 bytes)
layout(location=1) in vec4 inPosRadius;    // xyz = camera-relative center, w = radius
layout(location=2) in vec4 inVelLife;      // xyz = world velocity, w = life, film flag or 1 + jet spacing
layout(location=3) in vec4 inColorOpacity; // rgb = linear color, w = opacity

layout(location=0) out vec3 outCenterRel;
layout(location=1) out vec3 outRayRel;
layout(location=2) out vec3 outAxisU;
layout(location=3) out vec3 outAxisW;
layout(location=4) out vec3 outAxisT;
layout(location=5) out vec3 outRadii;     // (b, b, a)
layout(location=6) flat out vec4 outColorOp;
layout(location=7) out float outLife;

layout(set=0,binding=0) uniform Lighting {
  mat4 cascadeVP[3];
  vec4 cascadeSplits;
  vec4 sunDir, sun, sky, ground;
} lights;
#include "env_block.glsl"

layout(push_constant) uniform FluidPush {
  mat4 camVP;
  vec4 camRight; // xyz = right, w = nearPlane
  vec4 camUp;    // xyz = up,    w = aspect
} pc;

void main() {
  vec3 center = inPosRadius.xyz;
  float r = max(inPosRadius.w, 0.001);
  vec3 vel = inVelLife.xyz;
  if (inVelLife.w < 0.0) {
    // One world-aligned quad per tile, irrespective of sample count.
    outRayRel = center + vec3(inCorner.x, 0.0, inCorner.y) * r;
    outCenterRel = center;
    outAxisU = outAxisW = outAxisT = outRadii = vec3(0.0);
    outColorOp = inVelLife;
    outLife = -1.0;
    gl_Position = pc.camVP * vec4(outRayRel, 1.0);
    return;
  }
  float spd = length(vel);

  // A jet already contracts with speed in the solver. Its axial kernel
  // follows parcel spacing; isolated droplets deform at constant volume.
  vec3 T = spd > 0.25 ? (vel / spd) : vec3(0.0, 1.0, 0.0);
  bool jet = inVelLife.w > 1.0;
  float spacing = max(inVelLife.w - 1.0, 0.0);
  float stretch = clamp(1.0 + 0.055 * spd, 1.0, 1.45);
  float a = jet ? clamp(spacing * 1.6, r * 1.6, r * 8.0) : r * stretch;
  float b = jet ? r : r * inversesqrt(stretch);

  vec3 ref = abs(T.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
  vec3 U = normalize(cross(ref, T));
  vec3 W = cross(T, U);

  // Build tight camera-facing billboard covering the projected ellipsoid safely.
  vec3 camR = pc.camRight.xyz;
  vec3 camU = pc.camUp.xyz;
  vec2 projT = vec2(dot(T, camR), dot(T, camU));
  float pLen = length(projT);
  vec2 dir2 = pLen > 0.05 ? (projT / pLen) : vec2(1.0, 0.0);
  vec2 perp2 = vec2(-dir2.y, dir2.x);

  float longExtent = (pLen > 0.05 ? mix(b, a, clamp(pLen, 0.0, 1.0)) : max(b, a * 0.5)) * 1.48;
  float shortExtent = max(b, r) * 1.48;
  vec3 bLong = camR * dir2.x + camU * dir2.y;
  vec3 bShort = camR * perp2.x + camU * perp2.y;

  // Offset slightly toward camera so tight perspective near-plane still encloses front cap cleanly.
  vec3 viewDir = length(center) > 1e-4 ? normalize(center) : vec3(0.0, 0.0, -1.0);
  vec3 vertRel = center + bLong * (inCorner.x * longExtent) + bShort * (inCorner.y * shortExtent) - viewDir * (r * 0.15);

  outCenterRel = center;
  outRayRel = vertRel;
  outAxisU = U;
  outAxisW = W;
  outAxisT = T;
  outRadii = vec3(b, b, a);
  outColorOp = inColorOpacity;
  outLife = inVelLife.w;
  gl_Position = pc.camVP * vec4(vertRel, 1.0);
}
