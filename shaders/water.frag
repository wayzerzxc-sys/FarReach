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
} w;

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
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float vnoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + vec2(1.0, 0.0));
  float c = hash21(i + vec2(0.0, 1.0));
  float d = hash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p) {
  float s = 0.0;
  float a = 0.5;
  mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
  for (int i = 0; i < 3; ++i) {
    s += a * vnoise(p);
    p = rot * p * 2.07 + vec2(11.3, 7.1);
    a *= 0.5;
  }
  return s;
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
  float bias = 0.00025 + 0.00018 * float(c) + (1.0 - ndl) * 0.00035;
  const float o = 1.1;
  float t = 0.0;
  t += texture(depthMap, vec4(p.xy + vec2(-o, -o) * stepSize, float(c), p.z + bias));
  t += texture(depthMap, vec4(p.xy + vec2( o, -o) * stepSize, float(c), p.z + bias));
  t += texture(depthMap, vec4(p.xy + vec2(-o,  o) * stepSize, float(c), p.z + bias));
  t += texture(depthMap, vec4(p.xy + vec2( o,  o) * stepSize, float(c), p.z + bias));
  return t * 0.25;
}

float sunShadow(float dist, vec3 geomN) {
  if (lights.sunDir.w == 0.0) return 1.0;
  float maxDist = lights.sunDir.w;
  if (dist > maxDist) return 1.0;
  int count = int(max(lights.cascadeSplits.w, 1.0));
  int c = 0;
  if (count > 1 && dist > lights.cascadeSplits.x) c = 1;
  if (count > 2 && dist > lights.cascadeSplits.y) c = 2;
  float vis = sampleCascade(c, inPosWS, geomN);
  if (c + 1 < count) {
    float splitEnd = c == 0 ? lights.cascadeSplits.x : lights.cascadeSplits.y;
    float band = max(splitEnd * 0.18, 0.8);
    float blend = smoothstep(splitEnd - band, splitEnd, dist);
    if (blend > 0.001) vis = mix(vis, sampleCascade(c + 1, inPosWS, geomN), blend);
  }
  return mix(vis, 1.0, smoothstep(maxDist * 0.82, maxDist, dist));
}

float causticPattern(vec2 p, float t) {
  vec2 uv1 = p * 0.55 + vec2(t * 0.18, t * 0.12);
  vec2 uv2 = p * 0.71 - vec2(t * 0.14, -t * 0.21);
  float n1 = vnoise(uv1 * 2.5 + vec2(sin(t * 0.8 + uv1.y), cos(t * 0.7 + uv1.x)) * 0.45);
  float n2 = vnoise(uv2 * 2.8 + vec2(cos(t * 0.9 - uv2.y), sin(t * 0.6 + uv2.x)) * 0.45);
  float c = 1.0 - abs(n1 - n2);
  return pow(clamp(c, 0.0, 1.0), 5.0);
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

void main() {
  vec2 texSize = vec2(textureSize(sceneDepth, 0));
  vec2 screenUv = gl_FragCoord.xy / max(texSize, vec2(1.0));
  vec2 vpMin = env.viewportUv.xy;
  vec2 vpMax = env.viewportUv.zw;
  if (any(lessThan(screenUv, vpMin)) || any(greaterThan(screenUv, vpMax))) discard;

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

  // Flip normal smoothly if viewed from underwater.
  vec3 V = safeNormalize(-inPosWS, vec3(0.0, 1.0, 0.0));
  bool underwater = !gl_FrontFacing;
  if (underwater) N = -N;

  // Subtle dual-octave animated micro-ripples so close water sparkles between vertices.
  float microFade = 1.0 - smoothstep(18.0, 85.0, dist);
  if (microFade > 0.01) {
    vec2 m1 = inWaveXZ * 0.95 + vec2(time * 0.27, -time * 0.19);
    vec2 m2 = inWaveXZ * 2.15 + vec2(-time * 0.34, time * 0.29);
    float h0 = vnoise(m1) + 0.5 * vnoise(m2);
    float hx = vnoise(m1 + vec2(0.08, 0.0)) + 0.5 * vnoise(m2 + vec2(0.08, 0.0));
    float hz = vnoise(m1 + vec2(0.0, 0.08)) + 0.5 * vnoise(m2 + vec2(0.0, 0.08));
    vec3 microN = vec3((h0 - hx) * 1.4, 1.0, (h0 - hz) * 1.4);
    N = safeNormalize(N + vec3(microN.x, 0.0, microN.z) * (0.28 * microFade), N);
  }

  // Interactive ripple heightfield normal perturbation.
  float rippleFoam = 0.0;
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
    float strength = w.windRipple.z * fade * 0.65;
    N = safeNormalize(N + vec3((hL - hR) * strength / cell, 0.0, (hD - hU) * strength / cell), N);
    float grad = length(vec2(hR - hL, hU - hD));
    rippleFoam = clamp(grad * w.windRipple.z * 1.65 * fade, 0.0, 0.45);
  }

  // Refraction with depth guard so above-water geometry never bleeds into water.
  float refrStr = w.deepColor.w * clamp(waterDepth * 0.85, 0.0, 1.0);
  vec2 refrOffset = N.xz * refrStr * (underwater ? -0.6 : 1.0);
  vec2 refrUv = clamp(screenUv + refrOffset, vpMin + 0.001, vpMax - 0.001);
  float dRefr = texture(sceneDepth, refrUv).r;
  float zRefr = (dRefr <= 1e-6) ? 120.0 : (nearPlane / dRefr);
  if (zRefr < zWater - 0.01) {
    refrUv = screenUv;
    zRefr = zScene;
  }
  float opticalDepth = hitSky && (dRefr <= 1e-6) ? 28.0 : max(zRefr - zWater, 0.0);
  vec3 bedColor = texture(refractColor, refrUv).rgb;

  // CSM shadow receiving on the water surface & underwater bed.
  float shadowVis = sunShadow(dist, vec3(0.0, 1.0, 0.0));

  // Subtle animated caustics on shallow illuminated bed.
  if (!hitSky && opticalDepth < 6.5 && !underwater) {
    float cFade = exp(-opticalDepth * 0.55) * smoothstep(0.02, 0.25, opticalDepth);
    vec2 bedXZ = inWaveXZ + (inPosWS.xz - inWaveXZ) * 0.0 + N.xz * opticalDepth * 0.35;
    float caus = causticPattern(bedXZ, time);
    vec3 sunCol = max(lights.sun.rgb, vec3(0.0));
    bedColor += sunCol * caus * (0.28 * cFade * mix(0.25, 1.0, shadowVis));
  }

  // Beer-Lambert spectral absorption (red attenuates faster than green/blue).
  float absorption = max(0.02, w.shallowColor.w);
  vec3 sigma = vec3(1.25, 0.78, 0.56) * absorption;
  vec3 transmit = exp(-opticalDepth * sigma);
  float deepFactor = 1.0 - exp(-opticalDepth * absorption * 0.72);

  vec3 ambBase = mix(lights.ground.rgb, lights.sky.rgb, 0.65) * env.balanceParams.z;
  vec3 sunScatter = max(lights.sun.rgb, vec3(0.0)) * mix(0.14, 0.42, shadowVis);
  vec3 scatterCol = mix(w.shallowColor.rgb, w.deepColor.rgb, deepFactor) *
                    (ambBase * 0.85 + sunScatter * 0.36 + vec3(0.02, 0.04, 0.06));
  vec3 waterBody = mix(scatterCol, bedColor, transmit);

  // Fresnel + IBL sky reflection.
  float ndv = max(dot(N, V), 0.001);
  float f0 = 0.02;
  float fresnel = f0 + (1.0 - f0) * pow(1.0 - ndv, 5.0);
  fresnel = clamp(fresnel * w.foamParams.z, 0.0, 0.96);

  vec3 R = reflect(-V, N);
  R.y = max(R.y, 0.02);
  float rough = clamp(w.foamParams.w, 0.02, 1.0);
  float iblScale = max(env.iblParams.x, 0.15);
  vec3 reflCol = textureLod(iblPrefilter, R, rough * 4.0).rgb * iblScale;
  // Soft horizon tint blend so reflection always reads vividly even at low IBL intensity.
  float horz = pow(1.0 - clamp(R.y, 0.0, 1.0), 3.0);
  vec3 skyFallback = mix(env.skyColor.rgb, env.horizonColor.rgb, horz) * (0.45 * env.balanceParams.z + 0.15);
  reflCol = max(reflCol, skyFallback * 0.65);

  // GGX Sun specular highlight (attenuated by CSM shadow).
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0.0, 1.0, 0.0));
  float ndl = max(dot(N, L), 0.0);
  vec3 spec = vec3(0.0);
  if (ndl > 0.0 && shadowVis > 0.01 && !underwater) {
    vec3 H = safeNormalize(L + V, N);
    float ndh = max(dot(N, H), 0.0);
    float vdh = max(dot(V, H), 0.0);
    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denom * denom, 1e-6);
    float G = 0.5 / max(ndl * sqrt(ndv * ndv * (1.0 - a2) + a2) +
                        ndv * sqrt(ndl * ndl * (1.0 - a2) + a2), 1e-5);
    float F = f0 + (1.0 - f0) * pow(1.0 - vdh, 5.0);
    spec = max(lights.sun.rgb, vec3(0.0)) * (D * G * F * ndl * shadowVis * w.foamParams.z);
    spec = min(spec, vec3(12.0));
  }

  vec3 color = mix(waterBody, reflCol, fresnel) + spec;

  // Shoreline foam + lapping bands + soft lacy wave crests + ripple edge foam.
  float foamDist = max(0.01, w.foamParams.x);
  float foamStr = clamp(w.foamParams.y, 0.0, 2.0);
  if (foamStr > 0.001) {
    float nFoam = fbm(inWaveXZ * 1.65 + vec2(time * 0.16, -time * 0.11));
    float nFine = vnoise(inWaveXZ * 4.8 + vec2(-time * 0.22, time * 0.18));
    float shoreMask = 0.0;
    if (!hitSky && waterDepth < foamDist * 1.5) {
      float edgeBand = 1.0 - smoothstep(0.0, foamDist, waterDepth);
      float lap = 0.5 + 0.5 * sin(waterDepth * 14.0 - time * 2.8 + nFoam * 5.0);
      float innerShore = 1.0 - smoothstep(0.0, foamDist * 0.26, waterDepth);
      shoreMask = max(innerShore * (0.58 + 0.42 * nFine),
                      edgeBand * lap * smoothstep(0.30, 0.80, nFoam * 0.7 + nFine * 0.3));
    }
    float crestMask = smoothstep(0.48, 0.92, crest) *
                      smoothstep(0.32, 0.84, nFoam * 0.65 + nFine * 0.35) * 0.48;
    float foam = clamp((shoreMask + crestMask + rippleFoam) * foamStr, 0.0, 0.92);
    vec3 foamLit = vec3(0.90, 0.95, 1.0) * (ambBase * 0.95 + max(lights.sun.rgb, vec3(0.0)) * mix(0.20, 0.78, shadowVis) / PI + vec3(0.05));
    color = mix(color, foamLit, foam);
  }

  // Distance fog matching world.frag / EnvBlock.
  float fogDens = env.fogColor.w;
  if (fogDens > 1e-6) {
    float fogDist = max(dist - env.fogParams.x, 0.0);
    float fogAmt = clamp(1.0 - exp(-fogDist * fogDens), 0.0, 1.0);
    color = mix(color, env.fogColor.rgb, fogAmt);
  }

  // Guard against NaN/Inf.
  if (any(isnan(color)) || any(isinf(color))) color = w.deepColor.rgb;

  // Soft shoreline alpha fade so water never leaves a harsh clip edge.
  float edgeAlpha = hitSky ? 1.0 : smoothstep(0.0, 0.08, waterDepth);
  pixel = vec4(max(color, vec3(0.0)), clamp(edgeAlpha, 0.0, 1.0));
}
