#version 450

layout(location=0) in vec3 inPosWS;
layout(location=1) in vec2 inWaveXZ;
layout(location=2) in vec2 inRippleUv;
layout(location=3) in float inCrest;
layout(location=4) in float inRippleH;
layout(location=5) in vec2 inEdgeUv;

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
layout(set=0,binding=1) uniform sampler2DArrayShadow depthMap;
layout(set=0,binding=6) uniform samplerCube iblIrradiance;
layout(set=0,binding=7) uniform samplerCube iblPrefilter;
layout(set=0,binding=8) uniform sampler2D iblBrdfLut;
#include "env_block.glsl"
#include "clouds.glsl"

layout(set=1,binding=0) uniform sampler2D refractColor;
layout(set=1,binding=1) uniform sampler2D sceneDepth;
layout(set=1,binding=2) uniform sampler2D rippleMap;
layout(set=1,binding=3) uniform WaterUBO {
  mat4 camVP;
  vec4 originTime;      // xyz = waterOrigin - camPos, w = time
  vec4 sizeFlow;        // xy = size XZ, zw = flowVelXZ (m/s)
  vec4 waveParams;      // x = amplitude, y = wavelength, z = speed, w = steepness
  vec4 windRipple;      // xy = normalized windDir, z = rippleStrength, w = rippleActive (0/1)
  vec4 shallowColor;    // rgb = shallowColor, w = depthAbsorption
  vec4 deepColor;       // rgb = deepColor, w = refractionStrength
  vec4 foamParams;      // x = foamDistance, y = foamStrength, z = reflectivity, w = roughness
  vec4 rippleBounds;    // xy = rippleCenterXZ - camPos.xz, z = rippleWorldSize, w = rippleInvRes
  vec4 dyeBounds;       // xy = dyeCenterXZ - camPos.xz, z = dyeWorldSize, w = dyeActive (0/1)
} w;
layout(set=1,binding=4) uniform sampler2D dyeMap;

const float PI = 3.14159265;
const float TWO_PI = 6.283185307;
const float DIR_ANGLES[5]    = float[5](0.0, -0.58, 0.43, -1.12, 0.88);
const float LEN_SCALES[5]    = float[5](1.00, 0.62, 0.37, 0.21, 0.13);
const float AMP_WEIGHTS[5]   = float[5](0.46, 0.26, 0.15, 0.08, 0.05);
const float SPEED_SCALES[5]  = float[5](1.00, 1.18, 1.42, 1.75, 2.15);
const float STEEP_WEIGHTS[5] = float[5](1.00, 0.85, 0.70, 0.55, 0.45);

vec3 safeNormalize(vec3 v, vec3 fallback) {
  float len2 = dot(v, v);
  return len2 > 1e-10 ? v * inversesqrt(len2) : fallback;
}

float hash21(vec2 p) {
  p = fract(p * vec2(127.1, 311.7));
  p += dot(p, p + 34.23);
  return fract(p.x * p.y);
}

vec2 hash22(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.xx + p3.yz) * p3.zy);
}

// Smooth value noise returning (value, d/dx, d/dy) for crisp analytical capillary normals.
vec3 noiseGrad(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
  vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
  float a = hash21(i);
  float b = hash21(i + vec2(1.0, 0.0));
  float c = hash21(i + vec2(0.0, 1.0));
  float d = hash21(i + vec2(1.0, 1.0));
  float k0 = a;
  float k1 = b - a;
  float k2 = c - a;
  float k3 = a - b - c + d;
  float val = k0 + k1 * u.x + k2 * u.y + k3 * u.x * u.y;
  vec2 grad = du * vec2(k1 + k3 * u.y, k2 + k3 * u.x);
  return vec3(val, grad);
}

// Multi-scale rotated scrolling capillary wave normal perturbation (4 octaves).
// Shatters sky, SSR, and sun specular into realistic crisp sparkling facets.
vec2 capillarySlope(vec2 p, float t, vec2 windDir) {
  float ang = atan(windDir.y, windDir.x);
  float c0 = cos(ang), s0 = sin(ang);
  mat2 rWind = mat2(c0, -s0, s0, c0);
  vec2 wp = rWind * p;

  vec2 slope = vec2(0.0);
  // Octave 1: medium crossing swell ripples
  vec3 n1 = noiseGrad(wp * 1.45 + vec2(t * 0.42, -t * 0.23));
  slope += n1.yz * 0.085;
  // Octave 2: cross-wind choppy capillary wavelets
  const mat2 rot2 = mat2(0.7986, -0.6018, 0.6018, 0.7986);
  vec3 n2 = noiseGrad(rot2 * wp * 3.15 + vec2(-t * 0.68, t * 0.51));
  slope += (transpose(rot2) * n2.yz) * 0.068;
  // Octave 3: fine wind shimmer ripples
  const mat2 rot3 = mat2(-0.5299, -0.8480, 0.8480, -0.5299);
  vec3 n3 = noiseGrad(rot3 * wp * 6.85 + vec2(t * 0.95, t * 0.74));
  slope += (transpose(rot3) * n3.yz) * 0.044;
  // Octave 4: crisp micro-facets for dancing sun diamond glints
  const mat2 rot4 = mat2(0.2756, 0.9613, -0.9613, 0.2756);
  vec3 n4 = noiseGrad(rot4 * wp * 13.6 + vec2(-t * 1.28, -t * 1.05));
  slope += (transpose(rot4) * n4.yz) * 0.026;

  // Rotate slope back to world XZ
  return transpose(rWind) * slope;
}

// Sharp cellular Voronoi caustic filament network (bright sunlit webbing).
float voronoiCaustic(vec2 uv, float t) {
  vec2 i = floor(uv);
  vec2 f = fract(uv);
  float d1 = 8.0;
  float d2 = 8.0;
  for (int y = -1; y <= 1; ++y) {
    for (int x = -1; x <= 1; ++x) {
      vec2 g = vec2(float(x), float(y));
      vec2 o = hash22(i + g);
      o = 0.5 + 0.42 * sin(t * 1.35 + TWO_PI * o);
      vec2 r = g + o - f;
      float d = dot(r, r);
      if (d < d1) {
        d2 = d1;
        d1 = d;
      } else if (d < d2) {
        d2 = d;
      }
    }
  }
  float edge = sqrt(d2) - sqrt(d1);
  // Razor-sharp bright ridge where Voronoi cells meet (real pool caustic filaments).
  float ridge = 1.0 - smoothstep(0.0, 0.14, edge);
  float glow = exp(-edge * 6.5) * 0.35;
  return ridge * ridge * 1.25 + glow;
}

vec3 chromaticCaustics(vec2 bedXZ, float t, vec2 dispDir) {
  // Fast 2-evaluation Voronoi cellular caustics (3x faster on GTX 1050 than 6 taps!)
  // with subtle analytical RGB dispersion across bright filament ridges.
  vec2 p1 = bedXZ * 1.55 + vec2(t * 0.09, -t * 0.07);
  vec2 p2 = mat2(0.82, -0.57, 0.57, 0.82) * bedXZ * 2.15 + vec2(-t * 0.11, t * 0.08);
  float c1 = voronoiCaustic(p1, t);
  float c2 = voronoiCaustic(p2, t * 1.13);
  float base = c1 * 0.65 + c2 * 0.55;
  // Subtle chromatic prism fringing along filament edges using screen-space derivatives.
  float dc = clamp(dFdx(base) * dispDir.x + dFdy(base) * dispDir.y, -0.35, 0.35);
  float r = max(0.0, base + dc * 0.55);
  float g = max(0.0, base);
  float b = max(0.0, base - dc * 0.55);
  return vec3(r, g, b);
}

float waterIgn(vec2 p) {
  return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

float sampleCascade(int c, vec3 pWS, vec3 geomN) {
  float ndl = max(dot(geomN, lights.sunDir.xyz), 0.0);
  vec2 stepSize = 1.0 / vec2(textureSize(depthMap, 0).xy);
  float cascadeScale = (c == 0) ? 0.012 : ((c == 1) ? 0.028 : 0.06);
  vec3 biasedPos = pWS + geomN * (cascadeScale * (1.0 - ndl * 0.75));
  vec4 clip = lights.cascadeVP[c] * vec4(biasedPos, 1.0);
  vec3 p = clip.xyz / max(clip.w, 1e-6);
  p.xy = p.xy * 0.5 + 0.5;
  if (any(lessThan(p, vec3(0.0))) || any(greaterThan(p, vec3(1.0)))) return 1.0;
  float bias = 0.00022 + 0.00018 * float(c) + (1.0 - ndl) * 0.00032;
  bias *= cascadeBiasScale(lights.cascadeVP[c], lights.sunDir);
  // IGN-rotated 12-tap Vogel spiral for soft, diffused water & caustic shadows.
  float rot = waterIgn(gl_FragCoord.xy) * TWO_PI;
  float radius = (c == 0) ? 3.6 : ((c == 1) ? 2.6 : 1.8);
  const float golden = 2.39996323;
  float t = 0.0;
  for (int i = 0; i < 12; ++i) {
    float r = sqrt((float(i) + 0.5) / 12.0) * radius;
    float a = float(i) * golden + rot;
    t += texture(depthMap, vec4(p.xy + vec2(cos(a), sin(a)) * r * stepSize, float(c), p.z + bias));
  }
  return t * (1.0 / 12.0);
}

float sunShadow(float dist, vec3 geomN, vec3 worldPosRel) {
  if (lights.sunDir.w == 0.0) return 1.0;
  float maxDist = lights.sunDir.w;
  if (dist > maxDist) return 1.0;
  int count = int(max(lights.cascadeSplits.w, 1.0));
  int c = 0;
  if (count > 1 && dist > lights.cascadeSplits.x) c = 1;
  if (count > 2 && dist > lights.cascadeSplits.y) c = 2;
  float vis = sampleCascade(c, worldPosRel, geomN);
  if (c + 1 < count) {
    float splitEnd = c == 0 ? lights.cascadeSplits.x : lights.cascadeSplits.y;
    float band = max(splitEnd * 0.18, 0.8);
    float blend = smoothstep(splitEnd - band, splitEnd, dist);
    if (blend > 0.001) vis = mix(vis, sampleCascade(c + 1, worldPosRel, geomN), blend);
  }
  return mix(vis, 1.0, smoothstep(maxDist * 0.82, maxDist, dist));
}

vec3 evalGerstnerNormal(vec2 waveXZ, float time, out float outCrest) {
  float baseAmp = max(0.0, w.waveParams.x);
  float baseLen = max(0.25, w.waveParams.y);
  float baseSpeed = w.waveParams.z;
  float baseSteep = clamp(w.waveParams.w, 0.0, 0.95);
  vec2 baseDir = w.windRipple.xy;
  float bLen = length(baseDir);
  baseDir = bLen > 1e-5 ? baseDir / bLen : vec2(0.8, 0.6);

  outCrest = inCrest;
  if (baseAmp <= 1e-5) return vec3(0.0, 1.0, 0.0);

  float qArr[5], aArr[5], kArr[5], oArr[5];
  vec2 dArr[5];
  float qSum = 0.0;
  for (int i = 0; i < 5; ++i) {
    float cs = cos(DIR_ANGLES[i]);
    float sn = sin(DIR_ANGLES[i]);
    dArr[i] = vec2(baseDir.x * cs - baseDir.y * sn, baseDir.x * sn + baseDir.y * cs);
    float wl = max(0.15, baseLen * LEN_SCALES[i]);
    float k = TWO_PI / wl;
    float a = baseAmp * AMP_WEIGHTS[i];
    float omega = sqrt(9.81 * k) * baseSpeed * SPEED_SCALES[i];
    float q = (a * k > 1e-5) ? (baseSteep * STEEP_WEIGHTS[i] / (5.0 * a * k)) : 0.0;
    qSum += q * a * k;
    kArr[i] = k;
    aArr[i] = a;
    oArr[i] = omega;
    qArr[i] = q;
  }
  float qScale = qSum > 0.9 ? (0.9 / qSum) : 1.0;

  vec3 n = vec3(0.0, 1.0, 0.0);
  float crest = 0.0;
  for (int i = 0; i < 5; ++i) {
    float a = aArr[i];
    if (a <= 1e-6) continue;
    float q = qArr[i] * qScale;
    float phase = kArr[i] * dot(dArr[i], waveXZ) - oArr[i] * time;
    float s = sin(phase);
    float c = cos(phase);
    float wa = kArr[i] * a;
    n.x -= dArr[i].x * wa * c;
    n.z -= dArr[i].y * wa * c;
    n.y -= q * wa * s;
    crest += max(0.0, s) * AMP_WEIGHTS[i];
  }
  outCrest = clamp(crest, 0.0, 1.0);
  return safeNormalize(n, vec3(0.0, 1.0, 0.0));
}

// Lightweight screen-space reflection (14 steps + 2 binary refinements) for GTX 1050.
// Reflects ONLY above-water geometry (characters, pool walls, floating objects) over IBL sky fallback.
bool traceSSR(vec3 originRel, vec3 dir, float nearPlane, vec2 vpMin, vec2 vpMax,
              out vec3 hitColor, out float hitAlpha) {
  hitColor = vec3(0.0);
  hitAlpha = 0.0;
  // Never trace downward or near-horizontal rays into underwater pool tiles/floor.
  if (dir.y <= 0.025) return false;

  float jitter = waterIgn(gl_FragCoord.xy);
  float stepLen = 0.14;
  float t = 0.10 + jitter * 0.09;
  float prevT = 0.02;
  vec2 hitUv = vec2(0.0);
  float hitDiff = 0.0;
  float hitThick = 1.0;
  bool found = false;
  vec2 vpSpan = max(vpMax - vpMin, vec2(1e-5));

  for (int i = 0; i < 14; ++i) {
    vec3 p = originRel + dir * t;
    if (p.y < originRel.y + 0.02) {
      prevT = t;
      t += stepLen;
      stepLen *= 1.18;
      continue;
    }
    vec4 clip = w.camVP * vec4(p, 1.0);
    if (clip.w <= 1e-4) break;
    vec2 vpUv = (clip.xy / clip.w) * 0.5 + 0.5;
    if (any(lessThan(vpUv, vec2(0.002))) || any(greaterThan(vpUv, vec2(0.998)))) break;
    vec2 sUv = mix(vpMin, vpMax, vpUv);
    float dHit = textureLod(sceneDepth, sUv, 0.0).r;
    if (dHit > 1e-6) {
      float zScene = nearPlane / dHit;
      float zRay = dot(p, env.camBasis2.xyz);
      float diff = zRay - zScene;
      float thickness = 0.10 + stepLen * 0.90;
      if (diff > 0.015 && diff < thickness) {
        // Initialize hitUv to coarse hit so binary refinement can never jump to (0, 0).
        hitUv = sUv;
        hitDiff = diff;
        hitThick = thickness;
        float lo = prevT;
        float hi = t;
        for (int b = 0; b < 2; ++b) {
          float mid = 0.5 * (lo + hi);
          vec3 mp = originRel + dir * mid;
          if (mp.y < originRel.y + 0.015) {
            lo = mid;
            continue;
          }
          vec4 mc = w.camVP * vec4(mp, 1.0);
          if (mc.w <= 1e-4) break;
          vec2 mVp = (mc.xy / mc.w) * 0.5 + 0.5;
          if (any(lessThan(mVp, vec2(0.002))) || any(greaterThan(mVp, vec2(0.998)))) break;
          vec2 mUv = mix(vpMin, vpMax, mVp);
          float md = textureLod(sceneDepth, mUv, 0.0).r;
          float mz = (md > 1e-6) ? (nearPlane / md) : 1000.0;
          float mDiff = dot(mp, env.camBasis2.xyz) - mz;
          if (mDiff > 0.0) {
            hi = mid;
            hitUv = mUv;
            hitDiff = mDiff;
          } else {
            lo = mid;
          }
        }
        found = true;
        break;
      }
    }
    prevT = t;
    t += stepLen;
    stepLen *= 1.18;
  }

  if (!found) return false;
  // Re-verify actual hit point is NOT sky and lies ABOVE the water plane.
  float finalDepth = textureLod(sceneDepth, hitUv, 0.0).r;
  if (finalDepth <= 1e-6) return false;

  vec2 vpUv = (hitUv - vpMin) / vpSpan;
  vec2 hNdc = vpUv * 2.0 - 1.0;
  float zFinal = nearPlane / finalDepth;
  vec3 hRel = (env.camBasis0.xyz * hNdc.x + env.camBasis1.xyz * hNdc.y + env.camBasis2.xyz) * zFinal;
  if (hRel.y < originRel.y + 0.015) return false;

  vec2 edgeFade = smoothstep(vec2(0.0), vec2(0.12), vpUv) *
                  smoothstep(vec2(0.0), vec2(0.12), vec2(1.0) - vpUv);
  float distFade = 1.0 - smoothstep(4.5, 11.0, t);
  float dirFade = smoothstep(0.025, 0.16, dir.y);
  float yFade = smoothstep(originRel.y + 0.015, originRel.y + 0.16, hRel.y);
  float thickFade = 1.0 - smoothstep(hitThick * 0.45, hitThick, max(hitDiff, 0.0));
  hitAlpha = clamp(edgeFade.x * edgeFade.y * distFade * dirFade * yFade * thickFade, 0.0, 1.0);
  hitColor = textureLod(refractColor, hitUv, 0.0).rgb;
  return hitAlpha > 0.01;
}

// Lightweight downward SSR (12 steps + 2 binary refinements) for underwater Total Internal Reflection (TIR).
// Reflects submerged pool walls, floor tiles, and characters upside-down on the liquid ceiling without noise.
bool traceDownSSR(vec3 originRel, vec3 dir, float nearPlane, vec2 vpMin, vec2 vpMax,
                  out vec3 hitColor, out float hitAlpha) {
  hitColor = vec3(0.0);
  hitAlpha = 0.0;
  if (dir.y >= -0.025) return false;

  float stepLen = 0.14;
  float t = 0.14;
  float prevT = 0.02;
  bool found = false;
  vec2 hitUv = vec2(0.0);
  vec2 vpSpan = max(vpMax - vpMin, vec2(1e-5));
  float hitDiff = 0.0;
  float hitThick = 1.0;

  for (int i = 0; i < 12; ++i) {
    vec3 p = originRel + dir * t;
    vec4 clip = w.camVP * vec4(p, 1.0);
    if (clip.w <= 1e-4) break;
    vec2 vpUv = (clip.xy / clip.w) * 0.5 + 0.5;
    if (any(lessThan(vpUv, vec2(0.002))) || any(greaterThan(vpUv, vec2(0.998)))) break;
    vec2 sUv = mix(vpMin, vpMax, vpUv);
    float dHit = textureLod(sceneDepth, sUv, 0.0).r;
    if (dHit > 1e-6) {
      float zScene = nearPlane / dHit;
      float zRay = dot(p, env.camBasis2.xyz);
      float diff = zRay - zScene;
      float thickness = 0.14 + stepLen * 0.90;
      if (diff > 0.02 && diff < thickness) {
        hitUv = sUv;
        hitDiff = diff;
        hitThick = thickness;
        float lo = prevT;
        float hi = t;
        for (int b = 0; b < 2; ++b) {
          float mid = 0.5 * (lo + hi);
          vec3 mp = originRel + dir * mid;
          vec4 mc = w.camVP * vec4(mp, 1.0);
          if (mc.w <= 1e-4) break;
          vec2 mVp = (mc.xy / mc.w) * 0.5 + 0.5;
          if (any(lessThan(mVp, vec2(0.002))) || any(greaterThan(mVp, vec2(0.998)))) break;
          vec2 mUv = mix(vpMin, vpMax, mVp);
          float md = textureLod(sceneDepth, mUv, 0.0).r;
          float mz = (md > 1e-6) ? (nearPlane / md) : 1000.0;
          float mDiff = dot(mp, env.camBasis2.xyz) - mz;
          if (mDiff > 0.0) {
            hi = mid;
            hitUv = mUv;
            hitDiff = mDiff;
          } else {
            lo = mid;
          }
        }
        found = true;
        break;
      }
    }
    prevT = t;
    t += stepLen;
    stepLen *= 1.22;
  }
  if (!found) return false;
  float finalDepth = textureLod(sceneDepth, hitUv, 0.0).r;
  if (finalDepth <= 1e-6) return false;
  vec2 vpUv = (hitUv - vpMin) / vpSpan;
  vec2 hNdc = vpUv * 2.0 - 1.0;
  float zFinal = nearPlane / finalDepth;
  vec3 hRel = (env.camBasis0.xyz * hNdc.x + env.camBasis1.xyz * hNdc.y + env.camBasis2.xyz) * zFinal;
  if (hRel.y >= originRel.y - 0.02) return false;

  vec2 edgeFade = smoothstep(vec2(0.0), vec2(0.14), vpUv) *
                  smoothstep(vec2(0.0), vec2(0.14), vec2(1.0) - vpUv);
  float distFade = 1.0 - smoothstep(3.5, 9.0, t);
  float dirFade = smoothstep(-0.025, -0.15, dir.y);
  float thickFade = 1.0 - smoothstep(hitThick * 0.45, hitThick, max(hitDiff, 0.0));
  hitAlpha = clamp(edgeFade.x * edgeFade.y * distFade * dirFade * thickFade, 0.0, 1.0);
  hitColor = textureLod(refractColor, hitUv, 0.0).rgb;
  return hitAlpha > 0.01;
}

float ggxLobe(float ndv, float ndl, float ndh, float vdh, float rough, float f0) {
  ndv = clamp(ndv, 0.001, 1.0);
  ndl = clamp(ndl, 0.0, 1.0);
  ndh = clamp(ndh, 0.0, 1.0);
  vdh = clamp(vdh, 0.0, 1.0);
  float a = max(rough * rough, 0.00025);
  float a2 = a * a;
  float denom = ndh * ndh * (a2 - 1.0) + 1.0;
  float D = a2 / max(PI * denom * denom, 1e-7);
  float G = 0.5 / max(ndl * sqrt(ndv * ndv * (1.0 - a2) + a2) +
                      ndv * sqrt(ndl * ndl * (1.0 - a2) + a2), 1e-5);
  float F = f0 + (1.0 - f0) * pow(max(1.0 - vdh, 0.0), 5.0);
  return D * G * F * ndl;
}

// The grid stores premultiplied pigment at the surface. Approximate
// dilution with depth by an exponential profile (0.32 m scale height).
// Integrate four equal optical weights, clipping at the first solid hit.
vec3 dyeOpticalDepth(vec3 ray, float pathLength) {
  if (w.dyeBounds.w < 0.5 || pathLength <= 0.0) return vec3(0.0);
  float k = max(abs(ray.y), 0.1) / 0.32;
  float fraction = 1.0 - exp(-k * min(pathLength, 3.0));
  vec3 extinction = vec3(0.0);
  for (int i = 0; i < 4; ++i) {
    float t = -log(1.0 - fraction * (float(i) + 0.5) * 0.25) / k;
    vec2 uv = (inPosWS.xz - w.dyeBounds.xy + ray.xz * t) / max(w.dyeBounds.z, 1e-3) + 0.5;
    vec2 edge = smoothstep(vec2(0.005), vec2(0.04), min(uv, 1.0 - uv));
    vec4 d = textureLod(dyeMap, clamp(uv, 0.0, 1.0), 0.0);
    // Complementary absorption in inverse metres, linear in concentration.
    extinction += (5.4 * max(vec3(d.a) - d.rgb, vec3(0.0)) + 0.05 * d.a) * edge.x * edge.y;
  }
  return extinction * (0.25 * fraction / k);
}

void main() {
  vec2 texSize = vec2(textureSize(sceneDepth, 0));
  vec2 screenUv = gl_FragCoord.xy / max(texSize, vec2(1.0));
  vec2 vpMin = env.viewportUv.xy;
  vec2 vpMax = env.viewportUv.zw;
  if (any(lessThan(screenUv, vpMin)) || any(greaterThan(screenUv, vpMax))) discard;
  vec2 vpSpan = max(vpMax - vpMin, vec2(1e-5));

  float nearPlane = max(env.camBasis0.w, 1e-4);
  float zWater = max(dot(inPosWS, env.camBasis2.xyz), nearPlane);
  float dScene = texture(sceneDepth, screenUv).r;
  bool hitSky = (dScene <= 1e-6);
  float zScene = hitSky ? 120.0 : (nearPlane / dScene);
  float waterDepth = max(zScene - zWater, 0.0);
  if (waterDepth <= 0.0005 && !hitSky) discard;

  float time = w.originTime.w;
  float dist = length(inPosWS);
  float crest = inCrest;
  vec3 N = evalGerstnerNormal(inWaveXZ, time, crest);

  vec3 V = safeNormalize(-inPosWS, vec3(0.0, 1.0, 0.0));
  bool underwater = !gl_FrontFacing;
  if (underwater) N = -N;

  // 4-octave rotated scrolling capillary micro-normals for realistic faceted water optics.
  float microFade = 1.0 - smoothstep(14.0, 70.0, dist);
  vec2 capSlope = vec2(0.0);
  if (microFade > 0.01) {
    vec2 windDir = length(w.windRipple.xy) > 1e-5 ? normalize(w.windRipple.xy) : vec2(0.8, 0.6);
    capSlope = capillarySlope(inWaveXZ, time * max(0.35, abs(w.waveParams.z)), windDir) * microFade;
    // Slightly calm ripples right at paper-thin meniscus edge and extreme grazing angles.
    float depthCalm = hitSky ? 1.0 : smoothstep(0.0, 0.14, waterDepth);
    float vy = underwater ? abs(V.y) : max(V.y, 0.0);
    float grazeCalm = mix(0.52, 1.0, smoothstep(0.06, 0.36, vy));
    capSlope *= mix(0.35, 1.0, depthCalm) * grazeCalm;
    N = safeNormalize(N + vec3(-capSlope.x, 0.0, -capSlope.y) * 1.15, N);
  }

  // Interactive ripple heightfield normal perturbation (crisp concentric wakes).
  float rippleEdge = 0.0;
  if (w.windRipple.w > 0.5 && w.windRipple.z > 0.001 &&
      all(greaterThan(inRippleUv, vec2(0.015))) && all(lessThan(inRippleUv, vec2(0.985)))) {
    float invR = w.rippleBounds.w;
    vec2 edge = smoothstep(vec2(0.015), vec2(0.08), inRippleUv) *
                smoothstep(vec2(0.015), vec2(0.08), vec2(1.0) - inRippleUv);
    float fade = edge.x * edge.y;
    float hL = texture(rippleMap, inRippleUv + vec2(-invR, 0.0)).r;
    float hR = texture(rippleMap, inRippleUv + vec2( invR, 0.0)).r;
    float hD = texture(rippleMap, inRippleUv + vec2(0.0, -invR)).r;
    float hU = texture(rippleMap, inRippleUv + vec2(0.0,  invR)).r;
    float cell = max(w.rippleBounds.z * invR, 0.05);
    float strength = w.windRipple.z * fade * 0.78;
    N = safeNormalize(N + vec3((hL - hR) * strength / cell, 0.0, (hD - hU) * strength / cell), N);
    rippleEdge = clamp(length(vec2(hR - hL, hU - hD)) * w.windRipple.z * 1.2 * fade, 0.0, 0.25);
  }
  // Prevent micro-facet normals from folding past the view horizon (avoids flipped reflections).
  float rawNdv = dot(N, V);
  if (rawNdv < 0.03) {
    N = safeNormalize(N + V * (0.04 - rawNdv), N);
  }

  vec2 uvClampLo = vpMin + vec2(0.001);
  vec2 uvClampHi = vpMax - vec2(0.001);
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0.0, 1.0, 0.0));
  float cloudTrans = cloudSunTransmittance(inPosWS, L);
  vec3 sunCol = max(lights.sun.rgb, vec3(0.0)) * cloudTrans;
  float absorption = max(0.02, w.shallowColor.w);
  float ambMask = step(1e-4, dot(lights.sky.rgb + lights.ground.rgb, vec3(1.0)));
  vec3 ambBase = (mix(lights.ground.rgb, lights.sky.rgb, 0.65) +
                  env.cloudTint.rgb * (env.cloudOrigin.w * 0.65 * ambMask)) * env.balanceParams.z;
  float edgeAlpha = hitSky ? 1.0 : smoothstep(0.0, 0.025, waterDepth);

  // Underwater ceiling optics: real Snell's Window + Total Internal Reflection (TIR) +Beer-Lambert over actual surfDist!
  if (underwater) {
    float surfDist = length(inPosWS);
    const float nWater = 1.333;
    float cosI = clamp(dot(N, V), 0.0, 1.0);
    float sin2I = max(0.0, 1.0 - cosI * cosI);
    float sin2T = (nWater * nWater) * sin2I;

    // Exact water->air dielectric Fresnel (smoothly reaches 1.0 at critical angle ~48.6 deg).
    float fresnelUw = 1.0;
    vec3 refrDir = vec3(0.0);
    if (sin2T < 1.0) {
      float cosT = sqrt(max(0.0, 1.0 - sin2T));
      float rs = (nWater * cosI - cosT) / max(nWater * cosI + cosT, 1e-5);
      float rp = (cosI - nWater * cosT) / max(cosI + nWater * cosT, 1e-5);
      fresnelUw = clamp(0.5 * (rs * rs + rp * rp), 0.0, 1.0);
      refrDir = refract(-V, N, nWater);
    }

    // Gentle wave distortion & chromatic dispersion ramping up near Snell's Window rim.
    float rimDisp = smoothstep(0.95, 0.66, cosI);
    vec2 refrOff = N.xz * (0.016 * clamp(surfDist * 0.85, 0.25, 1.0));
    vec2 uG = clamp(screenUv + refrOff, uvClampLo, uvClampHi);
    float dG = texture(sceneDepth, uG).r;
    float zG = (dG <= 1e-6) ? 120.0 : (nearPlane / dG);
    if (zG < zWater - 0.01) {
      uG = screenUv;
      refrOff = vec2(0.0);
    }
    vec2 dispOff = refrOff * (0.34 * rimDisp + 0.03);
    vec2 uR = clamp(uG - dispOff, uvClampLo, uvClampHi);
    vec2 uB = clamp(uG + dispOff, uvClampLo, uvClampHi);
    if (texture(sceneDepth, uR).r > 1e-6 && (nearPlane / texture(sceneDepth, uR).r) < zWater - 0.01) uR = uG;
    if (texture(sceneDepth, uB).r > 1e-6 && (nearPlane / texture(sceneDepth, uB).r) < zWater - 0.01) uB = uG;

    // Inside Snell's Window: crystal-clear real sky, clouds, sun, and above-water objects!
    vec3 transCol = vec3(
        texture(refractColor, uR).r,
        texture(refractColor, uG).g,
        texture(refractColor, uB).b);
    if (sin2T < 1.0 && dot(refrDir, refrDir) > 1e-4) {
      float sunAlign = max(dot(normalize(refrDir), L), 0.0);
      float sunGlare = pow(sunAlign, 48.0) * 0.72 + pow(sunAlign, 8.0) * 0.09;
      transCol += sunCol * sunGlare;
    }

    // Outside Snell's Window (Total Internal Reflection): shimmering liquid silver-teal mirror.
    vec3 tirCol = vec3(0.0);
    if (fresnelUw > 0.01) {
      vec3 R = reflect(-V, N);
      float iblScale = max(env.iblParams.x, 0.20);
      vec3 skyBounce = textureLod(iblPrefilter, vec3(R.x, max(-R.y, 0.06), R.z), 2.2).rgb * iblScale;
      float facet = clamp(0.5 + 0.5 * dot(capSlope * 16.0, vec2(0.8, 0.6)), 0.0, 1.0);
      float ridge = pow(clamp(1.0 - abs(R.y), 0.0, 1.0), 1.6);
      vec3 poolDeep = mix(w.deepColor.rgb, w.shallowColor.rgb, 0.30 + 0.38 * facet);
      // Silvery mercury-aqua ceiling glow modulated by capillary waves & sky bounce.
      vec3 silverSheen = mix(vec3(0.32, 0.62, 0.76), vec3(0.82, 0.96, 1.0), ridge) *
                         (ambBase * 0.56 + sunCol * 0.08);
      tirCol = poolDeep * (ambBase * 0.44 + sunCol * 0.04) + skyBounce * vec3(0.20, 0.48, 0.62) +
               silverSheen * (0.24 + 0.58 * facet);
      // Smooth downward reflection of real submerged tiles / walls / characters.
      vec3 ssrDownCol;
      float ssrDownAlpha;
      if (traceDownSSR(inPosWS, R, nearPlane, vpMin, vpMax, ssrDownCol, ssrDownAlpha)) {
        tirCol = mix(tirCol, ssrDownCol * vec3(0.76, 0.94, 1.0), ssrDownAlpha * 0.56);
      }
      // Subtle sun glint ridges across ripples inside TIR.
      float sunFacet = pow(max(dot(normalize(vec3(N.x, -N.y, N.z)), L), 0.0), 20.0);
      tirCol += sunCol * sunFacet * 0.26;
    }

    vec3 surfCol = mix(transCol, tirCol, fresnelUw);

    // Wave-distorted bright silvery rim with delicate RGB prism fringing right along the critical angle (~45-51 deg).
    float rimCenter = 0.98;
    float rimR = exp(-pow((sin2T - (rimCenter - 0.040)) / 0.085, 2.0));
    float rimG = exp(-pow((sin2T -  rimCenter) / 0.085, 2.0));
    float rimB = exp(-pow((sin2T - (rimCenter + 0.040)) / 0.085, 2.0));
    vec3 rimCol = vec3(rimR, rimG, rimB) * (ambBase * 0.46 + sunCol * 0.11 + vec3(0.08, 0.16, 0.20));
    surfCol += rimCol * 0.58;

    // Physical Beer-Lambert absorption ONLY over actual water distance to surface (surfDist, NEVER 28 m!).
    // Matches post.frag sigma identically for a seamless waterline intersection.
    vec3 sigmaUw = vec3(0.55, 0.16, 0.08) * absorption;
    vec3 dyeTau = dyeOpticalDepth(V, surfDist);
    vec3 trUw = exp(-min(surfDist, 12.0) * sigmaUw);
    vec3 baseUwCol = mix(w.shallowColor.rgb, w.deepColor.rgb, clamp(surfDist * 0.20, 0.0, 0.85));
    vec3 scatterCol = baseUwCol *
                      (0.38 + 0.48 * clamp(env.sunColor.w / 4.5, 0.0, 1.4));
    vec3 uwResult = surfCol * trUw * exp(-dyeTau) +
                    scatterCol * (1.0 - trUw) * 0.55 * exp(-0.5 * dyeTau);
    if (any(isnan(uwResult)) || any(isinf(uwResult))) uwResult = w.deepColor.rgb * 0.25;
    pixel = vec4(max(uwResult, vec3(0.0)), clamp(edgeAlpha, 0.0, 1.0));
    return;
  }

  // Chromatic screen-space refraction with strict depth guard (zero above-water halo bleed).
  float refrScale = w.deepColor.w * clamp(waterDepth * 1.15, 0.0, 1.0);
  vec2 baseRefrOff = N.xz * refrScale;

  vec2 refrUvG = clamp(screenUv + baseRefrOff, uvClampLo, uvClampHi);
  float dRefrG = texture(sceneDepth, refrUvG).r;
  float zRefrG = (dRefrG <= 1e-6) ? 120.0 : (nearPlane / dRefrG);
  if (zRefrG < zWater - 0.01) {
    refrUvG = screenUv;
    dRefrG = dScene;
    zRefrG = zScene;
    baseRefrOff = vec2(0.0);
  }
  vec2 refrUvR = clamp(screenUv + baseRefrOff * 0.88, uvClampLo, uvClampHi);
  vec2 refrUvB = clamp(screenUv + baseRefrOff * 1.12, uvClampLo, uvClampHi);
  if (texture(sceneDepth, refrUvR).r > 1e-6 && (nearPlane / texture(sceneDepth, refrUvR).r) < zWater - 0.01)
    refrUvR = refrUvG;
  if (texture(sceneDepth, refrUvB).r > 1e-6 && (nearPlane / texture(sceneDepth, refrUvB).r) < zWater - 0.01)
    refrUvB = refrUvG;

  float opticalDepth = (hitSky && dRefrG <= 1e-6) ? 28.0 : max(zRefrG - zWater, 0.0);
  vec3 bedColor = vec3(
      texture(refractColor, refrUvR).r,
      texture(refractColor, refrUvG).g,
      texture(refractColor, refrUvB).b);

  // Depth-aware underwater optical diffusion: keeps shallow contact crisp while naturally
  // softening submerged shadows and tiles baked into refractColor (zero above-water bleed).
  if (!underwater && !hitSky && opticalDepth > 0.04) {
    float blurPx = mix(0.0, 4.5, smoothstep(0.04, 1.45, opticalDepth));
    vec2 blurStep = blurPx / max(texSize, vec2(1.0));
    float rot = waterIgn(gl_FragCoord.xy) * TWO_PI;
    const float golden = 2.39996323;
    vec3 acc = bedColor;
    float wSum = 1.0;
    for (int i = 0; i < 8; ++i) {
      float r = sqrt((float(i) + 0.5) / 8.0);
      float a = float(i) * golden + rot;
      vec2 tUv = clamp(refrUvG + vec2(cos(a), sin(a)) * r * blurStep, uvClampLo, uvClampHi);
      float tD = textureLod(sceneDepth, tUv, 0.0).r;
      float tZ = (tD <= 1e-6) ? 120.0 : (nearPlane / tD);
      if (tZ >= zWater - 0.01) {
        acc += textureLod(refractColor, tUv, 0.0).rgb;
        wSum += 1.0;
      }
    }
    bedColor = acc / wSum;
  }

  // CSM shadow receiving on surface AND underwater bed.
  float shadowVis = sunShadow(dist, vec3(0.0, 1.0, 0.0), inPosWS);

  // Crisp Voronoi cellular caustics projected onto the RECONSTRUCTED underwater world position!
  if (!hitSky && dRefrG > 1e-6 && opticalDepth < 6.0 && !underwater) {
    vec2 bedVpUv = (refrUvG - vpMin) / vpSpan;
    vec2 bedNdc = bedVpUv * 2.0 - 1.0;
    vec3 bedRel = (env.camBasis0.xyz * bedNdc.x + env.camBasis1.xyz * bedNdc.y + env.camBasis2.xyz) * zRefrG;
    vec3 bedLocal = bedRel - w.originTime.xyz;
    // Project along sun ray + distort gently by surface capillary slope so caustics shimmer realistically!
    float sunY = max(L.y, 0.25);
    vec2 projXZ = bedLocal.xz - (L.xz / sunY) * bedLocal.y + N.xz * min(opticalDepth, 1.5) * 0.42;
    // Slight wrapping for vertical pool walls so walls get dancing caustic ribbons too.
    vec2 wallXZ = projXZ + vec2(bedLocal.y * 0.18, -bedLocal.y * 0.12);
    float bedShadow = sunShadow(length(bedRel), vec3(0.0, 1.0, 0.0), bedRel);
    float cFade = exp(-opticalDepth * 0.36) * smoothstep(0.03, 0.20, opticalDepth);
    vec2 dispDir = length(N.xz) > 1e-4 ? normalize(N.xz) : vec2(1.0, 0.0);
    vec3 caus = chromaticCaustics(wallXZ, time, dispDir);
    // Modulate by bed albedo luminance so caustics look bright on light tiles and natural in shadow.
    float bedLuma = clamp(dot(bedColor, vec3(0.299, 0.587, 0.114)), 0.08, 1.6);
    bedColor += sunCol * caus * (0.25 * cFade * bedShadow * mix(0.45, 1.0, clamp(bedLuma, 0.0, 1.0)));
  }

  // Crystal-clear optical Beer-Lambert spectral absorption (red attenuates fast, green/blue stay glassy).
  vec3 sigma = vec3(1.12, 0.29, 0.14) * absorption;
  vec3 transmit = exp(-opticalDepth * sigma);
  float deepFactor = 1.0 - exp(-opticalDepth * absorption * 0.55);

  // Subtle physical in-scattering (NO milky opaque paint haze!).
  vec3 sunScatter = sunCol * mix(0.06, 0.14, shadowVis);
  vec3 waterTint = mix(w.shallowColor.rgb, w.deepColor.rgb, deepFactor);
  vec3 inScatter = waterTint * (ambBase * 0.38 + sunScatter * 0.22);
  vec3 ray = refract(-V, N, 1.0 / 1.333);
  float pathLength = opticalDepth / max(dot(ray, env.camBasis2.xyz), 0.1);
  vec3 dyeTau = dyeOpticalDepth(ray, pathLength);
  // Bed radiance crosses the whole layer. Water scatter originates
  // within it, approximated at half optical depth. Reflection stays clear.
  vec3 waterBody = bedColor * transmit * exp(-dyeTau) +
                   inScatter * (1.0 - transmit) * exp(-0.5 * dyeTau);

  // Fresnel (water IOR 1.333 -> F0 = 0.02) for crystal clear look-down & mirror-like grazing angles.
  float ndv = clamp(dot(N, V), 0.001, 1.0);
  float f0 = 0.02;
  float fresnel = f0 + (1.0 - f0) * pow(max(1.0 - ndv, 0.0), 5.0);
  // Subtle boost at grazing angles for crisp real-world glass reflection feel.
  fresnel = clamp(mix(fresnel, fresnel * 1.12, 1.0 - ndv) * w.foamParams.z, 0.02, 0.96);

  // IBL sky reflection fallback.
  vec3 rawR = reflect(-V, N);
  vec3 R = rawR;
  R.y = max(R.y, 0.015);
  float rough = clamp(w.foamParams.w, 0.015, 1.0);
  float iblScale = max(env.iblParams.x, 0.20);
  vec3 iblRefl = textureLod(iblPrefilter, R, rough * 3.5).rgb * iblScale;
  float horz = pow(1.0 - clamp(R.y, 0.0, 1.0), 3.2);
  vec3 skyFallback = mix(env.skyColor.rgb, env.horizonColor.rgb, horz) * (0.42 * env.balanceParams.z + 0.12);
  vec3 reflCol = max(iblRefl, skyFallback * 0.55);

  // Screen-Space Reflection (SSR) of nearby Altyshka, pool walls, steps & floating objects!
  if (!underwater) {
    vec3 ssrColor;
    float ssrAlpha;
    if (traceSSR(inPosWS, rawR, nearPlane, vpMin, vpMax, ssrColor, ssrAlpha)) {
      float roughFade = 1.0 - smoothstep(0.08, 0.38, rough);
      reflCol = mix(reflCol, ssrColor, ssrAlpha * 0.78 * roughFade);
    }
  }

  // Dual-lobe GGX sun specular: razor sparkle glints + soft broad wet sheen.
  float ndl = max(dot(N, L), 0.0);
  vec3 spec = vec3(0.0);
  if (ndl > 0.0 && shadowVis > 0.01 && !underwater) {
    vec3 H = safeNormalize(L + V, N);
    float ndh = clamp(dot(N, H), 0.0, 1.0);
    float vdh = clamp(dot(V, H), 0.0, 1.0);
    float rTight = clamp(rough * 0.40, 0.012, 0.038);
    float rBroad = clamp(rough * 2.6, 0.08, 0.25);
    float sTight = ggxLobe(ndv, ndl, ndh, vdh, rTight, f0);
    float sBroad = ggxLobe(ndv, ndl, ndh, vdh, rBroad, f0);
    spec = sunCol * ((sTight * 0.80 + sBroad * 0.20) * shadowVis * w.foamParams.z);
    if (any(isnan(spec)) || any(isinf(spec))) spec = vec3(0.0);
    spec = min(spec, vec3(18.0));
  }

  vec3 color = mix(waterBody, reflCol, fresnel) + spec;

  // Razor-crisp, broken shoreline meniscus / tiny bubble line (NO milky paint clouds!).
  float foamStr = clamp(w.foamParams.y, 0.0, 2.0);
  if (foamStr > 0.001) {
    // High-frequency lacy bubble breakup
    vec3 b1 = noiseGrad(inWaveXZ * 11.5 + vec2(time * 0.14, -time * 0.10));
    vec3 b2 = noiseGrad(inWaveXZ * 23.0 + vec2(-time * 0.18, time * 0.16));
    float lace = clamp(b1.x * 0.6 + b2.x * 0.4, 0.0, 1.0);
    float meniscusWidth = min(max(0.02, w.foamParams.x), 0.14);
    float shoreMeniscus = 0.0;
    if (!hitSky && waterDepth < meniscusWidth) {
      float edge = 1.0 - smoothstep(0.0, meniscusWidth, waterDepth);
      float crispRim = 1.0 - smoothstep(0.0, 0.028, waterDepth);
      shoreMeniscus = max(crispRim * smoothstep(0.32, 0.68, lace) * 0.68,
                          edge * edge * smoothstep(0.56, 0.84, lace) * 0.45);
    }
    // Ocean-scale whitecaps only appear on genuinely large waves (amp > 0.08 m).
    float waveFoamGate = smoothstep(0.08, 0.22, w.waveParams.x);
    float crestFoam = waveFoamGate * smoothstep(0.58, 0.94, crest) *
                      smoothstep(0.55, 0.86, lace) * 0.38;
    float foam = clamp((shoreMeniscus + crestFoam + rippleEdge * smoothstep(0.45, 0.85, lace)) * foamStr, 0.0, 0.78);
    vec3 foamLit = vec3(0.95, 0.98, 1.0) * (ambBase * 0.75 + sunCol * mix(0.20, 0.72, shadowVis) / PI + vec3(0.03));
    color = mix(color, foamLit, foam);
  }

  // Distance fog matching world.frag / EnvBlock.
  float fogDens = env.fogColor.w;
  if (fogDens > 1e-6) {
    float fogDist = fogPathLength(dist);
    float fogAmt = clamp(1.0 - exp(-fogDist * fogDens), 0.0, 1.0);
    color = mix(color, env.fogColor.rgb, fogAmt);
  }

  if (any(isnan(color)) || any(isinf(color))) color = w.deepColor.rgb;

  // Tight crystal-clear shoreline edge fade (2.5 cm so water hugs walls/legs crisply).
  pixel = vec4(max(color, vec3(0.0)), clamp(edgeAlpha, 0.0, 1.0));
}
