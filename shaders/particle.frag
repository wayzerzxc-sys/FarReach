#version 450

struct GpuLight {
  vec4 posRange;
  vec4 colorType;
  vec4 spotDirInner;
  vec4 shadowOuter;
};
layout(set=0, binding=0) uniform Lighting {
  mat4 cascadeVP[3];
  vec4 cascadeSplits;
  vec4 sunDir, sun, sky, ground;
  GpuLight points[16];
  mat4 spotVP[4];
  mat4 pointShadowVP[12];
} lights;
#include "env_block.glsl"
#include "clouds.glsl"

layout(set=1, binding=0) uniform sampler2D sceneDepth;
layout(set=1, binding=1) uniform sampler2D refractColor;
layout(set=1, binding=2) uniform sampler2D particleTex;
layout(set=1, binding=4) uniform sampler2D fireNoiseTex;

layout(location=0) in vec2 inUv;
layout(location=1) in vec2 inQuadUv;
layout(location=2) flat in vec4 inColorAlpha;
layout(location=3) flat in vec4 inParams;
layout(location=4) flat in uvec4 inMeta;
layout(location=5) in vec3 inRelPos;
layout(location=6) in float inViewZ;

layout(location=7) in vec3 inRadial;

layout(location=0) out vec4 pixel;

// Photographic ACES-friendly blackbody fire ramp:
//   deep crimson -> saturated red-orange -> blazing orange -> amber -> pinpoint gold core
// Keeps R/G ratios rich so ACES/AgX/Filmic never desaturates flames into chalky neon yellow!
vec3 flameColor(float temp) {
  float t = clamp(temp, 0.0, 1.0);
  const vec3 c0 = vec3(0.24, 0.015, 0.002);
  const vec3 c1 = vec3(0.96, 0.088, 0.005);
  const vec3 c2 = vec3(1.32, 0.255, 0.012);
  const vec3 c3 = vec3(2.45, 0.65, 0.048);
  const vec3 c4 = vec3(4.8, 2.15, 0.44);
  if (t < 0.24)
    return mix(c0, c1, smoothstep(0.0, 0.24, t));
  if (t < 0.56)
    return mix(c1, c2, (t - 0.24) / 0.32);
  if (t < 0.84)
    return mix(c2, c3, (t - 0.56) / 0.28);
  return mix(c3, c4, smoothstep(0.84, 1.0, t));
}

float evalProcedural(uint proc, vec2 uv, float age, float seed, float time,
                     bool isAdditive, vec2 footprintUv, out float shade, out float heat,
                     out float soot, out bool hasHeat) {
  vec2 q = uv * 2.0 - 1.0;
  float r = length(q);
  shade = 1.0;
  heat = 0.0;
  soot = 0.0;
  hasHeat = false;

  if (proc == 0u) {
    // SoftCircle: smooth Gaussian glow
    return exp(-r * r * 3.6) * (1.0 - smoothstep(0.55, 1.0, r));
  }
  if (proc == 1u) {
    // Smoke: fast LUT-driven billowing cauliflower plume with organic age erosion
    vec2 drift = vec2(seed * 1.73 + time * 0.04, seed * 2.19 - time * 0.05);
    vec4 nW = texture(fireNoiseTex, q * 0.42 + drift);
    vec2 warp = vec2((nW.r - 0.5) * 0.52 + (nW.g - 0.5) * 0.20,
                     (nW.b - 0.5) * 0.52 + (nW.r - 0.5) * 0.20);
    vec4 nB = texture(fireNoiseTex, (q + warp) * 0.62 + drift * 0.6);
    vec4 nF = texture(fireNoiseTex, (q - warp * 0.4) * 1.48 - drift * 0.5);
    // Warp the silhouette as well as the interior. Convert optical thickness
    // to opacity so overlapping wisps retain their internal contrast.
    float density = dot(nB.rb, vec2(0.45, 0.38)) + nF.a * 0.17;
    float radius = length(q + warp * 0.72);
    float field = 0.78 - radius + (density - 0.5) * 0.82 - age * 0.24;
    float thickness = smoothstep(-0.15, 0.64, field) * (0.32 + 0.76 * density);
    shade = 0.54 + 0.75 * density;
    if (isAdditive) {
      // Break up the fireball interior and preserve dark pockets between lobes.
      float combustion = smoothstep(0.26 + age * 0.32, 0.83, density + 0.14 * nF.g);
      shade *= 0.05 + combustion * combustion * 0.63;
    }
    return (1.0 - exp(-2.45 * thickness)) * (1.0 - smoothstep(0.74, 1.0, r));
  }
  if (proc == 2u || proc == 7u) {
    if (proc == 7u || !isAdditive) {
      // Translucent rain streaks keep their cool tint without a hot core.
      float w = max(0.22, footprintUv.x * 0.45);
      return exp(-q.x * q.x / (w * w)) * (0.22 / w) *
             smoothstep(-1.0, 0.36, q.y) * (1.0 - smoothstep(0.52, 0.98, q.y));
    }
    // Energy-normalized filter keeps subpixel embers from blinking.
    float t = uv.y;
    float width = mix(0.032, 0.115, t);
    float footprint = min(footprintUv.x, 3.0);
    float w2 = width * width + 0.16 * footprint * footprint;
    float core = exp(-q.x * q.x / w2) * width * inversesqrt(w2);
    float head = exp(-32.0 * (t - 0.70) * (t - 0.70));
    float tail = smoothstep(0.02, 0.82, t) * (1.0 - smoothstep(0.72, 0.91, t));
    float glow = exp(-6.0 * q.x * q.x - 13.0 * (t - 0.67) * (t - 0.67));
    heat = clamp(0.36 + 0.62 * head + 0.14 * core - 0.32 * age, 0.0, 1.0);
    hasHeat = true;
    return core * tail * 1.35 + glow * 0.095 * (1.0 - smoothstep(0.8, 1.0, t));
  }
  if (proc == 3u) {
    float d = r - 0.78;
    float w = 0.034 + min(length(footprintUv), 0.15);
    float front = exp(-d * d / (w * w)) * (0.034 / w);
    float wake = exp(-45.0 * d * d) * (1.0 - smoothstep(-0.12, 0.04, d));
    return (front + 0.38 * wake) * (1.0 - smoothstep(0.88, 1.0, r));
  }
  if (proc == 4u) {
    // Flame: photorealistic multi-scale LUT fire with curl-warp forked tongues,
    // transparent interior cavities, age erosion, and dark charcoal soot tips!
    float yN = clamp(uv.y, 0.0, 1.0);
    float ox = seed * 3.713;
    float oy = seed * 7.193;
    float flip = fract(seed) > 0.5 ? -1.0 : 1.0;
    float qx = q.x * flip;
    float tScroll = time * 0.68 + seed * 4.17;

    // 1) Two-stage domain warp — breaks ALL symmetry into wild upward-whipping S-curve licks
    vec4 nFlowA = texture(fireNoiseTex, vec2(qx * 0.44 + ox, yN * 0.48 - tScroll * 0.52 + oy));
    vec4 nFlowB = texture(fireNoiseTex, vec2(qx * 0.86 - ox * 0.6 + 0.37,
                                             yN * 0.85 - tScroll * 0.96 - oy * 0.4));
    float whipAmp = 0.14 + 0.72 * smoothstep(0.04, 0.90, yN);
    float wx = ((nFlowA.r - 0.5) * 0.82 + (nFlowB.r - 0.5) * 0.48) * whipAmp;
    float wy = ((nFlowA.b - 0.5) * 0.46 + (nFlowB.g - 0.5) * 0.38) * (0.14 + 0.40 * yN);
    float lean = sin(seed * 19.3 + time * 2.1 + yN * 2.2) * 0.26 * yN * yN;

    vec2 wUv = vec2(qx * 0.62 + wx + lean + ox * 0.3,
                    yN * 0.58 + wy - tScroll * 0.88);
    vec4 nMid = texture(fireNoiseTex, wUv);
    vec4 nFine = texture(fireNoiseTex, vec2(wUv.x * 1.92 + 0.19 - wx * 0.50,
                                            wUv.y * 1.85 - tScroll * 0.58 + 0.41));

    // 2) Billow (R) + crisp ridged forks (G) + cellular cavities (B) + micro wisps (A)
    float billow = nMid.r;
    float ridges = max(nMid.g, nFine.g * 0.90);
    float holes = nMid.b * 0.52 + nFine.b * 0.48;
    float micro = nFine.a;
    float turb = billow * 0.38 + ridges * 0.54 + micro * 0.28 - (1.0 - holes) * 0.34;

    // Narrow hot roots feed twisting, progressively thinner flame sheets.
    float bend = sin(9.0 * yN - 3.6 * time + seed * 39.0);
    float xWarp = qx + wx * 1.42 + lean + (nMid.r - 0.5) * 0.30
                  + bend * yN * yN * 0.32;
    float width = (0.68 - 0.62 * yN) * (1.0 - 0.35 * age);
    float root = smoothstep(0.04, 0.31, yN - 0.18 * q.x * q.x + wy);
    float top = 1.0 - smoothstep(0.43, 0.99, yN + wy + 0.18 * age);
    float edge = 1.0 - smoothstep(0.77, 1.0, max(abs(q.x), abs(q.y)));
    float field = width - abs(xWarp) + (turb - 0.52) * 0.40 - 0.21 * age;
    float sheet = smoothstep(-0.13, 0.18, field);
    float mask = root * top * edge * sheet;
    heat = clamp(0.48 + field * 0.94 + 0.20 * ridges - 0.47 * yN - 0.64 * age, 0.0, 1.0);
    soot = smoothstep(0.64, 1.0, age) * (1.0 - heat) * (1.0 - holes);
    hasHeat = true;
    shade = 1.0;
    return mask;
  }
  if (proc == 5u) {
    // Drop: smooth rounded liquid droplet (teardrop bulge at head, smooth rounded tail)
    // Aligns cleanly for both Billboard and velocity-Stretched rain/splash droplets.
    vec2 p = q;
    float headT = uv.y; // +Y follows the direction of travel.
    float width = mix(0.24, 0.72, sin(pow(headT, 0.65) * 3.14159265 * 0.68));
    float dy = (p.y - 0.06) * 1.08;
    float d = length(vec2(p.x / max(width, 0.14), dy));
    float mask = 1.0 - smoothstep(0.70, 0.98, d);
    // Output rim thickness factor via shade
    float nz = sqrt(clamp(1.0 - d * d, 0.0, 1.0));
    shade = clamp(0.45 + 0.55 * nz, 0.0, 1.0);
    return mask;
  }
  float aa = clamp(max(footprintUv.x, footprintUv.y) * 0.55, 0.012, 0.45);
  if (proc == 8u) {
    // Six folding branches resolve to a soft flake at a distance.
    float a = atan(q.y, q.x + 1e-6);
    float branch = abs(sin(3.0 * a)) * r;
    float crystal = (1.0 - smoothstep(0.045, 0.08 + aa, branch)) *
                    (1.0 - smoothstep(0.48, 0.96, r));
    float soft = exp(-3.8 * r * r) * (1.0 - smoothstep(0.7, 1.0, r));
    return mix(max(crystal, soft), soft, smoothstep(0.045, 0.24, aa));
  }
  if (proc == 9u) {
    float flutter = 0.3 + 0.7 * abs(cos(age * 16.0 + seed * 35.0));
    float x = (q.x + 0.12 * (1.0 - q.y * q.y)) / flutter;
    float d = abs(x) + 0.6 * q.y * q.y - 0.49;
    shade = 0.72 + 0.28 * flutter + 0.23 * step(0.0, x) + 0.22 * exp(-80.0 * x * x);
    return 1.0 - smoothstep(-aa, aa, d);
  }
  if (proc == 10u) {
    float glint = exp(-72.0 * dot(q - vec2(-0.32, 0.53), q - vec2(-0.32, 0.53)));
    float rim = exp(-95.0 * (r - 0.78) * (r - 0.78));
    shade = 0.72 + 1.8 * glint + rim * 0.6;
    return (0.065 + rim * 0.58 + glint) * (1.0 - smoothstep(0.8, 0.99, r));
  }
  if (proc == 11u) {
    vec2 p = abs(q);
    float crossRay = min(p.x, p.y) * (1.0 + 5.0 * max(p.x, p.y));
    float pulse = 0.72 + 0.28 * sin(seed * 20.0 + age * 13.0);
    return pulse * (exp(-7.0 * r * r) + exp(-12.0 * crossRay)) *
           (1.0 - smoothstep(0.12, 0.95, r));
  }
  if (proc == 12u) {
    float tilt = abs(cos(23.0 * age + seed * 17.0));
    shade = 0.55 + tilt;
    return 1.0 - smoothstep(-aa, aa, max(abs(q.x) - (0.06 + 0.36 * tilt), abs(q.y) - 0.72));
  }
  // 6u: HeatNoise mask (soft radial Gaussian falloff — zero visible quad seams)
  return exp(-r * r * 4.2) * (1.0 - smoothstep(0.35, 1.0, r));
}

void main() {
  vec2 footprintUv = 2.0 * fwidth(inQuadUv);
  if (inViewZ <= env.camBasis0.w)
    discard;

  uint blendMode = inMeta.x & 0xFu;
  uint procTex = (inMeta.x >> 8u) & 0xFFu;
  uint texIdx = (inMeta.x >> 16u) & 0xFFFFu;
  float seed = uintBitsToFloat(inMeta.z);
  float age = inParams.x;
  float softness = inParams.y;
  float time = env.balanceParams.w;

  // Screen UV from fragment coordinate mapped against viewport rect
  vec2 vpSize = max(vec2(textureSize(sceneDepth, 0)), vec2(1.0));
  vec2 screenUv = clamp(gl_FragCoord.xy / vpSize, env.viewportUv.xy, env.viewportUv.zw);

  // Soft particle Reverse-Z depth fade
  float softFade = 1.0;
  if (softness > 0.001) {
    float rawDepth = textureLod(sceneDepth, screenUv, 0.0).r;
    float sceneZ = env.camBasis0.w / max(rawDepth, 1e-8);
    softFade = clamp((sceneZ - inViewZ) / softness, 0.0, 1.0);
    if (softFade <= 0.002)
      discard;
  }

  float mask = 1.0;
  float shade = 1.0;
  float heat = 0.0;
  float soot = 0.0;
  bool hasHeat = false;
  vec3 tint = inColorAlpha.rgb;
  if (texIdx > 0u) {
    vec4 tex = texture(particleTex, inUv);
    mask = tex.a;
    tint *= tex.rgb;
  } else {
    mask = evalProcedural(procTex, inQuadUv, age, seed, time,
                          blendMode == 1u, footprintUv, shade, heat, soot, hasHeat);
    if (procTex == 12u)
      tint *= 0.54 + 0.46 * cos(seed * 6.283185 + vec3(0.0, 2.094, 4.189));
    if (hasHeat) {
      float lum = max(max(tint.r, tint.g), max(tint.b, 0.001));
      // Soft headroom compression prevents high hdrIntensity from clipping flames to flat white
      float fireLum = (procTex == 4u) ? clamp(lum / (1.0 + lum * 0.22), 0.0, 2.8) : lum;
      vec3 bb = flameColor(heat);
      if (procTex == 2u) bb /= 1.0 + 0.48 * bb;
      bool warmTint = (tint.r >= tint.g * 0.95 && tint.g >= tint.b * 1.05);
      // Warm fires drive full blackbody ramp; colored/magic fires keep custom hue!
      tint = warmTint
                 ? bb * fireLum
                 : mix(tint * (0.22 + heat * 1.15), bb * fireLum, smoothstep(0.68, 1.0, heat) * 0.55);
      if (procTex == 4u && blendMode == 0u && soot > 0.001) {
        const vec3 sootCol = vec3(0.024, 0.011, 0.009);
        tint = mix(tint, sootCol, soot);
      }
    }
  }

  float alphaBoost = (procTex == 4u && blendMode == 0u) ? (1.0 + soot * 0.30) : 1.0;
  float finalAlpha = clamp(mask * alphaBoost, 0.0, 1.0) * inColorAlpha.w * softFade;
  if (finalAlpha <= 0.002)
    discard;

  // Distort mode: pure colorless screen-space heat haze & shockwave refraction!
  if (blendMode == 2u) {
    vec2 q = inQuadUv * 2.0 - 1.0;
    vec2 offsetDir = vec2(0.0);
    if (procTex == 3u) {
      // Project radial displacement into screen axes for tilted ground rings.
      vec2 radial = vec2(dot(inRadial, normalize(env.camBasis0.xyz)),
                         dot(inRadial, normalize(env.camBasis1.xyz)));
      offsetDir = radial / max(length(q), 1e-4);
    } else {
      vec2 p1 = vec2(inQuadUv.x * 0.85, inQuadUv.y * 0.52) + vec2(seed * 2.13, -time * 0.52);
      vec2 p2 = vec2(inQuadUv.x * 1.75, inQuadUv.y * 0.96) + vec2(-seed * 1.41 + time * 0.14, -time * 0.88);
      vec2 n1 = texture(fireNoiseTex, p1).rg;
      vec2 n2 = texture(fireNoiseTex, p2).rg;
      offsetDir = ((n1 - 0.5) * 1.6 + (n2 - 0.5) * 0.9);
    }
    float distAtten = 1.0 / (1.0 + max(inViewZ, 0.0) * 0.06);
    float strength = inParams.w * finalAlpha * distAtten;
    vec2 sampleUv = clamp(screenUv + offsetDir * strength,
                          env.viewportUv.xy + vec2(0.001),
                          env.viewportUv.zw - vec2(0.001));
    float sampleRawDepth = textureLod(sceneDepth, sampleUv, 0.0).r;
    float sampleZ = env.camBasis0.w / max(sampleRawDepth, 1e-8);
    if (sampleZ < inViewZ - 0.02)
      sampleUv = screenUv;
    vec3 refracted = textureLod(refractColor, sampleUv, 0.0).rgb;
    pixel = vec4(refracted, finalAlpha);
    return;
  }

  // Additive mode: deep fiery filament emission with soft shoulder so stacked cores never blow out!
  if (blendMode == 1u) {
    if (procTex == 4u && texIdx == 0u) {
      float addW = pow(mask, 1.85) * (0.05 + 0.24 * heat * heat) *
                   (1.0 - soot * 0.95) * inColorAlpha.w * softFade;
      vec3 colAdd = tint * addW;
      colAdd = colAdd / (1.0 + colAdd * 0.78);
      pixel = vec4(colAdd, addW);
      return;
    }
    pixel = vec4(tint * shade * finalAlpha, finalAlpha);
    return;
  }

  // Alpha mode: flames are self-emissive (skip scene lighting/shadows); smoke/dust/mist are lit
  if (procTex == 5u && texIdx == 0u && ((inMeta.x >> 4u) & 0xFu) == 1u) {
    // Glassy translucent liquid droplet (rain, splashes, spray):
    // spherical normal -> Schlick Fresnel rim + crisp specular glint + clear core!
    vec3 viewDir = normalize(-inRelPos);
    float nz = clamp((shade - 0.45) / 0.55, 0.0, 1.0);
    vec3 rim = inRadial - viewDir * dot(viewDir, inRadial);
    vec3 nWorld = normalize(rim * inversesqrt(max(dot(rim, rim), 1e-6)) *
                            sqrt(max(1.0 - nz * nz, 0.0)) + viewDir * max(nz, 0.05));
    vec3 toSun = normalize(lights.sunDir.xyz);
    float cloudTrans = cloudSunTransmittance(inRelPos, toSun);
    vec3 effSun = lights.sun.rgb * cloudTrans;
    float ambMask = step(1e-4, dot(lights.sky.rgb + lights.ground.rgb, vec3(1.0)));
    vec3 cloudAmb = env.cloudTint.rgb * (env.cloudOrigin.w * ambMask);
    vec3 halfVec = normalize(toSun + viewDir);
    float fres = 0.04 + 0.96 * pow(1.0 - clamp(dot(nWorld, viewDir), 0.0, 1.0), 3.6);
    float spec = pow(max(dot(nWorld, halfVec), 0.0), 48.0);
    vec3 skyRefl = mix(lights.ground.rgb, lights.sky.rgb, clamp(nWorld.y * 0.5 + 0.5, 0.0, 1.0)) + cloudAmb * 0.7;
    vec3 bodyCol = tint * (0.28 + 0.48 * max(lights.sky.rgb + cloudAmb * 0.6 + effSun * 0.35, vec3(0.08)));
    vec3 dropCol = mix(bodyCol, skyRefl * 1.15 + effSun * 0.25, clamp(fres * 0.82, 0.0, 1.0)) +
                   effSun * spec * 1.65;
    float dist = length(inRelPos);
    float fogDens = max(env.fogColor.w, 0.0);
    if (fogDens > 1e-6) {
      float fogFactor = 1.0 - exp(-fogPathLength(dist) * fogDens);
      dropCol = mix(dropCol, env.fogColor.rgb, clamp(fogFactor, 0.0, 1.0));
    }
    // Clear center, crisp reflective rim + specular sparkle
    float dropAlpha = finalAlpha * clamp(0.18 + fres * 0.95 + spec * 0.85, 0.0, 1.0);
    pixel = vec4(dropCol, dropAlpha);
    return;
  }

  float recvLight = (texIdx == 0u && procTex == 4u) ? 0.0 : clamp(inParams.w, 0.0, 1.0);
  vec3 outCol = tint * shade;
  if (recvLight > 0.001) {
    vec3 viewDir = normalize(-inRelPos);
    vec3 toSun = normalize(lights.sunDir.xyz);
    float cloudTrans = cloudSunTransmittance(inRelPos, toSun);
    vec3 effSun = lights.sun.rgb * cloudTrans;
    float ambMask = step(1e-4, dot(lights.sky.rgb + lights.ground.rgb, vec3(1.0)));
    vec3 cloudAmb = env.cloudTint.rgb * (env.cloudOrigin.w * ambMask);
    float upFactor = clamp(0.5 + 0.45 * inRadial.y, 0.0, 1.0);
    vec3 ambient = (mix(lights.ground.rgb, lights.sky.rgb, upFactor) + cloudAmb * upFactor) * 0.85;
    float wrapSun = 0.55 + 0.45 * upFactor;
    float silver = pow(max(dot(-viewDir, toSun), 0.0), 4.0) * 0.85;
    vec3 lightSum = ambient + effSun * (wrapSun * 0.75 + silver);
    if (procTex == 1u && texIdx == 0u) {
      // Camera-facing volume with a sunlit rim and extinction in the core.
      vec2 xy = inQuadUv * 2.0 - 1.0;
      float z = sqrt(max(0.0, 1.0 - dot(xy, xy)));
      vec3 n = normalize(inRadial + viewDir * z);
      float wrap = clamp(0.48 + 0.52 * dot(n, toSun), 0.0, 1.0);
      float transmission = exp(-2.6 * mask);
      lightSum = (mix(lights.ground.rgb, lights.sky.rgb, n.y * 0.42 + 0.5) + cloudAmb * (n.y * 0.42 + 0.5)) * 0.48 +
                 effSun * (wrap * 0.58 + silver) * transmission;
    }
    vec3 lit = tint * shade * max(lightSum, vec3(0.04));
    outCol = mix(outCol, lit, recvLight);
  }

  // Atmospheric distance fog matching world shaders
  float dist = length(inRelPos);
  float fogDens = max(env.fogColor.w, 0.0);
  if (fogDens > 1e-6) {
    float fogFactor = 1.0 - exp(-fogPathLength(dist) * fogDens);
    outCol = mix(outCol, env.fogColor.rgb, clamp(fogFactor, 0.0, 1.0));
  }

  pixel = vec4(outCol, finalAlpha);
}
