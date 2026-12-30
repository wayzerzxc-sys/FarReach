#version 450

layout(location=0) in vec3 inCenterRel;
layout(location=1) in vec3 inRayRel;
layout(location=2) in vec3 inAxisU;
layout(location=3) in vec3 inAxisW;
layout(location=4) in vec3 inAxisT;
layout(location=5) in vec3 inRadii;
layout(location=6) flat in vec4 inColorOp;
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
  return texture(shadowMap, vec4(p.xy, float(i), p.z + 0.0004));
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

struct SampleRecord {
  vec4 posInvRadius2;
  vec4 velocityLife;
  vec4 colorOpacity;
};
layout(std430, set=1, binding=1) readonly buffer FilmSamples {
  SampleRecord samples[];
};

vec4 shadeFilm(vec2 uv) {
  // Reject unsupported portions of a tile at ledges and behind obstacles.
  float z = dot(inRayRel, env.camBasis2.xyz);
  float nearZ = env.camBasis0.w;
  float depth = texture(sceneDepth, uv).r;
  float floorZ = nearZ / max(depth, 1e-8);
  bool grid = depth < 1e-8 && abs(inRayRel.y + env.gain.w) < 0.025;
  if (z <= nearZ || floorZ < z - 0.002 ||
      (!grid && (floorZ - z) * abs(inRayRel.y / z) > 0.025)) discard;
  float density = 0.0;
  vec2 slope = vec2(0.0);
  vec4 tint = vec4(0.0);
  vec2 flow = vec2(0.0);
  vec2 wake = vec2(0.0);
  int first = int(inColorOp.x + 0.5);
  int end = first + int(inColorOp.y + 0.5);
  for (int i = first; i < end; ++i) {
    vec4 p = samples[i].posInvRadius2;
    vec2 d = inRayRel.xz - p.xz;
    float q = 1.0 - dot(d, d) * p.w;
    if (q <= 0.0) continue;
    vec4 c = samples[i].colorOpacity;
    float w = q * q * q;
    density += w;
    // A small droplet on top of an existing film loses its individual
    // curvature as it merges. Keep its silhouette at the outer edge.
    slope += (6.0 * min(p.w, 120.0) * q * q) * d;
    tint += c * w;
    vec2 v = samples[i].velocityLife.xz;
    flow += v * w;
    wake += d * (q * q * sqrt(p.w) * min(length(v), 3.0));
  }
  const float edge = 0.24;
  float aa = clamp(fwidth(density), 0.012, 0.15);
  if (density < edge - aa) discard;
  float coverage = smoothstep(edge - aa, edge + aa, density);
  tint /= max(density, 0.001);
  float h = max(0.0, density - edge);
  float thickness = 1.0 - exp(-0.8 * h);
  // A rounded meniscus and an almost level interior stop individual kernels
  // from reading as a collection of spheres under grazing light.
  slope *= 0.046 * exp(-3.2 * h) + 0.002 / (1.0 + h * h);
  slope += (0.18 * flow + 0.34 * wake) / max(density, 1.0);
  vec3 N = normalize(vec3(slope.x, 1.0, slope.y));
  vec3 V = normalize(-inRayRel);
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0,1,0));
  vec3 R = reflect(-V, N);
  float nv = max(dot(N, V), 0.01);
  float fresnel = 0.038 + 0.962 * pow(1.0 - nv, 4.0);
  vec3 sky = mix(env.horizonColor.rgb, env.skyColor.rgb, clamp(R.y, 0.0, 1.0));
  vec3 reflection = max(textureLod(iblPrefilter, R, 0.35).rgb * env.iblParams.x,
                        sky * 0.42);
  vec3 H = safeNormalize(V + L, N);
  float glint = ggxLobe(nv, max(dot(N, L), 0.0), max(dot(N, H), 0.0),
                        clamp(dot(V, H), 0.0, 1.0), 0.15, 0.025);
  float vis = visibility(inRayRel);
  reflection = filmReflection(inRayRel, R, reflection);
  vec2 bend = vec2(dot(N, env.camBasis0.xyz), dot(N, env.camBasis1.xyz));
  vec2 offset = bend * 0.018 * thickness / max(z, 0.25);
  vec2 refrUV = clamp(uv - offset, env.viewportUv.xy, env.viewportUv.zw);
  if (textureLod(sceneDepth, refrUV, 0).r > nearZ / z) refrUV = uv;
  vec3 base = textureLod(opaqueColor, refrUV, 0).rgb;
  vec3 pigment = clamp(tint.rgb, 0.0, 1.0);
  vec3 sigma = vec3(0.21) + (1.0 - pigment) * 2.4;
  vec3 transmit = exp(-sigma * (0.18 + thickness) * tint.a / max(nv, 0.42));
  vec3 scatter = pigment * (lights.sky.rgb * 0.12 + lights.sun.rgb * vis * 0.055);
  vec3 body = mix(scatter, base, transmit);
  float rim = exp(-h * 5.0);
  vec3 color = mix(body * (1.0 - rim * 0.24), reflection, fresnel)
             + lights.sun.rgb * vis * min(glint, 2.0);
  float fog = 1.0 - exp(-max(length(inRayRel) - env.fogParams.x, 0.0) * max(env.fogColor.w, 0.0));
  return vec4(mix(color, env.fogColor.rgb, fog), coverage * min(1.0, tint.a * 4.0));
}

void main() {
  vec2 texSize = vec2(textureSize(sceneDepth, 0));
  vec2 screenUv = gl_FragCoord.xy / max(texSize, vec2(1.0));
  vec2 vpMin = env.viewportUv.xy;
  vec2 vpMax = env.viewportUv.zw;
  if (any(lessThan(screenUv, vpMin)) || any(greaterThan(screenUv, vpMax))) discard;

  if (inLife < 0.0) {
    gl_FragDepth = gl_FragCoord.z;
    pixel = shadeFilm(screenUv);
    return;
  }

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
  // Suppress round end-cap highlights along fast, overlapping samples.
  vec3 radial = N - T * dot(N, T);
  float side = smoothstep(0.05, 0.48, dot(radial, radial));
  float axial = smoothstep(1.4, 2.8, radii.z / radii.x);
  N = safeNormalize(mix(N, safeNormalize(radial, N), side * axial * 0.9), N);
  vec3 V = -rd;
  if (dot(N, V) < 0.0) N = -N;

  float ndv = clamp(dot(N, V), 0.001, 1.0);
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0.0, 1.0, 0.0));
  vec3 sunCol = max(lights.sun.rgb, vec3(0.0)) * visibility(pRel);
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
  float edgeFeather = smoothstep(0.0, 0.52, ndv) * (1.0 - axial * smoothstep(0.42, 1.0, abs(pL.z)));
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
