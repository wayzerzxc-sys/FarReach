#version 450

layout(location=0) in vec3 inCenterRel;
layout(location=1) in vec3 inRayRel;
layout(location=2) in vec3 inAxisU;
layout(location=3) in vec3 inAxisW;
layout(location=4) in vec3 inAxisT;
layout(location=5) in vec3 inRadii;
layout(location=6) in vec4 inColorOp;
layout(location=7) in float inLife;

layout(location=0) out vec4 pixel;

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

void main() {
  vec2 texSize = vec2(textureSize(sceneDepth, 0));
  vec2 screenUv = gl_FragCoord.xy / max(texSize, vec2(1.0));
  vec2 vpMin = env.viewportUv.xy;
  vec2 vpMax = env.viewportUv.zw;
  if (any(lessThan(screenUv, vpMin)) || any(greaterThan(screenUv, vpMax))) discard;

  vec3 rd = safeNormalize(inRayRel, vec3(0.0, 0.0, -1.0));
  vec3 ro = -inCenterRel;
  vec3 U = inAxisU;
  vec3 W = inAxisW;
  vec3 T = inAxisT;
  vec3 radii = max(inRadii, vec3(0.008));

  // Transform ray into unit-sphere local ellipsoid space.
  vec3 roL = vec3(dot(ro, U), dot(ro, W), dot(ro, T)) / radii;
  vec3 rdL = vec3(dot(rd, U), dot(rd, W), dot(rd, T)) / radii;

  float A = dot(rdL, rdL);
  float B = dot(roL, rdL);
  float C = dot(roL, roL) - 1.0;
  float disc = B * B - A * C;
  if (disc < 0.0) discard;

  float sqrtD = sqrt(disc);
  float tNear = (-B - sqrtD) / A;
  float tFar  = (-B + sqrtD) / A;
  float t = tNear > 0.001 ? tNear : tFar;
  if (t <= 0.001) discard;

  // Approximate fluid chord thickness for physical Beer-Lambert translucency.
  float thickness = max(0.0, tFar - max(tNear, 0.0));

  vec3 pRel = rd * t;
  float nearPlane = max(env.camBasis0.w, 1e-4);
  float zCam = dot(pRel, env.camBasis2.xyz);
  if (zCam <= nearPlane) discard;

  // Analytic Reverse-Z depth so hardware tests against opaque world cleanly.
  gl_FragDepth = clamp(nearPlane / zCam, 0.0, 1.0);

  float dScene = texture(sceneDepth, screenUv).r;
  float zScene = (dScene <= 1e-6) ? 1000.0 : (nearPlane / dScene);
  if (zCam >= zScene) discard;
  float softIntersect = smoothstep(0.0, radii.x * 1.15, zScene - zCam);

  // Analytic ellipsoid world normal.
  vec3 pL = roL + rdL * t;
  vec3 nL = pL / radii;
  vec3 N = safeNormalize(U * nL.x + W * nL.y + T * nL.z, -rd);
  vec3 V = -rd;
  if (dot(N, V) < 0.0) N = -N;

  float ndv = clamp(dot(N, V), 0.001, 1.0);
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0.0, 1.0, 0.0));
  vec3 sunCol = max(lights.sun.rgb, vec3(0.0));
  vec3 ambBase = mix(lights.ground.rgb, lights.sky.rgb, 0.65) * env.balanceParams.z;

  // Physically-based dielectric liquid Fresnel (high-gloss wet liquid surface).
  const float f0 = 0.04;
  float fresnel = f0 + (1.0 - f0) * pow(max(1.0 - ndv, 0.0), 4.5);

  // Sky / environment reflection via prefiltered IBL cubemap.
  vec3 R = reflect(-V, N);
  R.y = max(R.y, 0.04);
  float iblScale = max(env.iblParams.x, 0.35);
  vec3 iblRefl = textureLod(iblPrefilter, R, 0.25).rgb * (iblScale * 1.35);
  float horz = pow(1.0 - clamp(R.y, 0.0, 1.0), 2.8);
  vec3 skyFallback = mix(env.skyColor.rgb, env.horizonColor.rgb, horz) * (0.55 * env.balanceParams.z + 0.18);
  vec3 reflCol = max(iblRefl, skyFallback * 0.75);

  // Crisp dual-lobe GGX sun specular sparkle (wet glassy flowing liquid highlights).
  float ndl = max(dot(N, L), 0.0);
  vec3 H = safeNormalize(L + V, N);
  float ndh = clamp(dot(N, H), 0.0, 1.0);
  float vdh = clamp(dot(V, H), 0.0, 1.0);
  float sTight = ggxLobe(ndv, ndl, ndh, vdh, 0.032, f0);
  float sBroad = ggxLobe(ndv, ndl, ndh, vdh, 0.14, f0);
  vec3 spec = sunCol * (sTight * 1.45 + sBroad * 0.32);
  spec = min(spec, vec3(22.0));

  // Rich Beer-Lambert tinted liquid body (saturated deep core, glassy bright rim).
  vec3 rawCol = clamp(inColorOp.rgb, vec3(0.0), vec3(4.0));
  vec3 baseCol = pow(max(rawCol, vec3(1e-4)), vec3(1.55));
  vec3 sigma = (vec3(1.0) - clamp(baseCol * 0.85, vec3(0.0), vec3(0.96))) * 7.5 + vec3(0.8);
  float opticalLen = clamp(thickness * 1.8, 0.03, 0.9);
  vec3 transmit = exp(-opticalLen * sigma);
  float diffuseLit = 0.20 + 0.80 * ndl;
  vec3 bodyLit = baseCol * (ambBase * 0.55 + sunCol * diffuseLit * 0.18 + vec3(0.02));

  // Backlit subsurface scattering rim (vivid translucent glow through liquid arcs).
  float backSun = pow(clamp(dot(-V, L), 0.0, 1.0), 3.0);
  float rim = pow(1.0 - ndv, 2.0);
  vec3 sss = rawCol * sunCol * (0.20 * backSun + 0.09 * rim * (0.35 + 0.65 * backSun));

  // Combine rich deep body + crisp Fresnel sky reflection + wet specular + SSS rim.
  vec3 color = mix(bodyLit, reflCol, clamp(fresnel * 1.15, 0.04, 0.95)) + spec + sss;

  // Soft silhouette feather + Beer-Lambert opacity so overlapping droplets merge seamlessly.
  float edgeFeather = smoothstep(0.0, 0.52, ndv);
  float absorbAlpha = 1.0 - dot(transmit, vec3(0.3333));
  float alpha = clamp(inColorOp.a * mix(0.62, 1.0, absorbAlpha) * edgeFeather * softIntersect +
                      clamp(fresnel * 0.55 * edgeFeather, 0.0, 0.40) +
                      clamp(length(spec) * 0.12, 0.0, 0.35),
                      0.0, 0.97);

  // Subtle distance fog matching world.frag / EnvBlock.
  float fogDens = env.fogColor.w;
  if (fogDens > 1e-6) {
    float fogDist = max(length(pRel) - env.fogParams.x, 0.0);
    float fogAmt = clamp(1.0 - exp(-fogDist * fogDens), 0.0, 1.0);
    color = mix(color, env.fogColor.rgb, fogAmt);
  }
  if (any(isnan(color)) || any(isinf(color))) color = baseCol;
  pixel = vec4(max(color, vec3(0.0)), alpha);
}
