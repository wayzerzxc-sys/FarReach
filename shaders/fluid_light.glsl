struct GpuLight {
  vec4 posRange;
  vec4 colorType;
  vec4 spotDirInner;
  vec4 shadowOuter;
};
layout(set=0,binding=0) uniform Lighting {
  mat4 cascadeVP[3];
  vec4 cascadeSplits;
  vec4 sunDir, sun, sky, ground;
  GpuLight points[16];
  mat4 spotVP[4];
  mat4 pointShadowVP[12];
} lights;
layout(set=0,binding=7) uniform samplerCube iblPrefilter;
#include "env_block.glsl"

layout(set=1,binding=0) uniform sampler2D sceneDepth;

const float PI = 3.14159265;

vec3 safeNormalize(vec3 v, vec3 fb) {
  float l2 = dot(v, v);
  return l2 > 1e-10 ? v * inversesqrt(l2) : fb;
}

float ggxLobe(float ndv, float ndl, float ndh, float vdh, float rough, float f0) {
  ndv = clamp(ndv, 0.001, 1.0);
  ndl = clamp(ndl, 0.0, 1.0);
  ndh = clamp(ndh, 0.0, 1.0);
  vdh = clamp(vdh, 0.0, 1.0);
  float a = max(rough * rough, 0.0003);
  float a2 = a * a;
  float denom = ndh * ndh * (a2 - 1.0) + 1.0;
  float D = a2 / max(PI * denom * denom, 1e-7);
  float G = 0.5 / max(ndl * sqrt(ndv * ndv * (1.0 - a2) + a2) +
                      ndv * sqrt(ndl * ndl * (1.0 - a2) + a2), 1e-5);
  float F = f0 + (1.0 - f0) * pow(max(1.0 - vdh, 0.0), 5.0);
  return D * G * F * ndl;
}

layout(set=1,binding=2) uniform sampler2D opaqueColor;
layout(set=0,binding=1) uniform sampler2DArrayShadow shadowMap;

float visibility(vec3 pos) {
  float dist = length(pos);
  if (dist >= lights.sunDir.w) return 1.0;
  int i = dist > lights.cascadeSplits.x ? 1 : 0;
  if (dist > lights.cascadeSplits.y) i = 2;
  i = min(i, max(0, int(lights.cascadeSplits.w) - 1));
  vec4 clip = lights.cascadeVP[i] * vec4(pos + vec3(0,0.008,0), 1.0);
  vec3 p = clip.xyz / max(clip.w, 1e-6);
  p.xy = p.xy * 0.5 + 0.5;
  if (any(lessThan(p, vec3(0))) || any(greaterThan(p, vec3(1)))) return 1.0;
  float bias = 0.0004 * cascadeBiasScale(lights.cascadeVP[i], lights.sunDir);
  return texture(shadowMap, vec4(p.xy, float(i), p.z + bias));
}

// Trace upward into opaque geometry, falling back to the environment outside the viewport.
vec3 filmReflection(vec3 origin, vec3 ray, vec3 sky) {
  if (ray.y <= 0.015) return sky;
  vec3 bx = env.camBasis0.xyz, by = env.camBasis1.xyz;
  vec2 invScale = 1.0 / max(vec2(dot(bx,bx), dot(by,by)), vec2(1e-6));
  float t = 0.055;
  for (int i = 0; i < 15; ++i) {
    vec3 p = origin + ray * t;
    float z = dot(p, env.camBasis2.xyz);
    if (z <= env.camBasis0.w) break;
    vec2 v = 0.5 + 0.5 * vec2(dot(p,bx), dot(p,by)) * invScale / z;
    vec2 edge = min(v, 1.0 - v);
    float border = min(edge.x, edge.y);
    if (border <= 0.0) break;
    vec2 uv = mix(env.viewportUv.xy, env.viewportUv.zw, v);
    float delta = z - env.camBasis0.w / max(textureLod(sceneDepth, uv, 0).r, 1e-8);
    if (delta > 0.0 && delta < 0.06 + t * 0.24)
      return mix(sky, textureLod(opaqueColor, uv, 0).rgb, smoothstep(0.0, 0.08, border));
    t = t * 1.24 + 0.05;
  }
  return sky;
}
