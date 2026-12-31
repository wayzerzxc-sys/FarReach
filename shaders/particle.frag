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

layout(location=0) out vec4 pixel;

// Photographic ACES-friendly blackbody fire ramp:
//   deep crimson -> saturated red-orange -> blazing orange -> amber -> pinpoint gold core
// Keeps R/G ratios rich so ACES/AgX/Filmic never desaturates flames into chalky neon yellow!
vec3 flameColor(float temp) {
  float t = clamp(temp, 0.0, 1.0);
  const vec3 c0 = vec3(0.24, 0.015, 0.002);
  const vec3 c1 = vec3(0.96, 0.088, 0.005);
  const vec3 c2 = vec3(1.32, 0.255, 0.012);
  const vec3 c3 = vec3(1.48, 0.540, 0.045);
  const vec3 c4 = vec3(1.58, 0.840, 0.200);
  if (t < 0.24)
    return mix(c0, c1, smoothstep(0.0, 0.24, t));
  if (t < 0.56)
    return mix(c1, c2, (t - 0.24) / 0.32);
  if (t < 0.84)
    return mix(c2, c3, (t - 0.56) / 0.28);
  return mix(c3, c4, smoothstep(0.84, 1.0, t));
}

float evalProcedural(uint proc, vec2 uv, float age, float seed, float time,
                     bool isAdditive, out float shade, out float heat,
                     out float soot, out bool hasHeat) {
  vec2 q = uv * 2.0 - 1.0;
  float r = length(q);
  shade = 1.0;
  heat = 0.0;
  soot = 0.0;
  hasHeat = false;

  if (proc == 0u) {
    // SoftCircle: smooth Gaussian glow
    return exp(-r * r * 3.6) * smoothstep(1.0, 0.55, r);
  }
  if (proc == 1u) {
    // Smoke: fast LUT-driven billowing cauliflower plume with organic age erosion
    vec2 drift = vec2(seed * 1.73 + time * 0.04, seed * 2.19 - time * 0.05);
    vec4 nW = texture(fireNoiseTex, q * 0.42 + drift);
    vec2 warp = vec2((nW.r - 0.5) * 0.52 + (nW.g - 0.5) * 0.20,
                     (nW.b - 0.5) * 0.52 + (nW.r - 0.5) * 0.20);
    vec4 nB = texture(fireNoiseTex, (q + warp) * 0.62 + drift * 0.6);
    vec4 nF = texture(fireNoiseTex, (q - warp * 0.4) * 1.48 - drift * 0.5);
    float density = nB.r * 0.36 + nB.b * 0.44 + nF.a * 0.30;
    float radial = smoothstep(1.0, 0.12, r);
    float erode = 0.24 + 0.38 * age;
    float mask = smoothstep(erode, erode + 0.30, radial * (0.46 + density * 1.18));
    shade = clamp(0.36 + 0.58 * (q.y * 0.5 + 0.5) + (density - 0.5) * 0.92, 0.18, 1.32);
    return mask;
  }
  if (proc == 2u) {
    // Spark: razor-sharp incandescent pinpoint/streak (zero bloated oval halos)
    float core = exp(-q.x * q.x * 260.0 - q.y * q.y * 6.5);
    float halo = exp(-q.x * q.x * 46.0 - q.y * q.y * 3.2) * 0.12;
    float tail = smoothstep(1.0, -0.05, q.y) * smoothstep(-1.0, -0.05, q.y);
    heat = clamp(0.50 + core * 0.50, 0.0, 1.0);
    hasHeat = true;
    return clamp((core * 1.35 + halo) * tail, 0.0, 1.0);
  }
  if (proc == 3u) {
    // Ring: crisp shockwave / ripple ring
    float ringPos = 0.76;
    float d = abs(r - ringPos);
    return smoothstep(0.22, 0.02, d) * smoothstep(1.0, 0.88, r);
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

    // 3) Organic irregular flame plume envelope (rounded soft base, tall tapering whips)
    float xWarp = qx + wx * 1.38 + lean * 1.30;
    float baseFlare = 0.68 + 0.16 * sin(yN * 3.14159265);
    float envW = baseFlare * (1.0 - 0.56 * pow(yN, 1.15)) + 0.24 * (nFlowA.r - 0.5);
    float xFall = 1.0 - smoothstep(0.10, max(envW, 0.22), abs(xWarp));
    float botFade = smoothstep(0.04, 0.28, yN + (nFlowB.r - 0.5) * 0.16 - 0.12 * q.x * q.x);
    float topFade = smoothstep(1.02, 0.14, yN + (nFlowA.r - 0.48) * 0.32 + (nMid.g - 0.5) * 0.20);
    float quadGuard = smoothstep(1.0, 0.80, max(abs(q.x), abs(q.y)));
    float envelope = xFall * botFade * topFade * quadGuard;

    // 4) Lifetime erosion + internal cavities (never a solid wax sticker!)
    float erode = 0.14 + 0.42 * yN + 0.32 * age;
    float field = envelope * (0.58 + turb * 1.62) - erode;
    float edgeHi = 0.28 + 0.12 * (1.0 - micro);
    float mask = smoothstep(0.015, edgeHi, field);
    float cavity = smoothstep(0.14, 0.54, holes * 0.62 + ridges * 0.56 - yN * 0.26 - age * 0.30);
    mask *= isAdditive ? (0.10 + 0.90 * cavity * cavity) : (0.28 + 0.72 * cavity);

    // 5) Blackbody heat concentrated in thin lower-center filaments (deep orange dominates!)
    float coreBias = pow(clamp(1.0 - abs(xWarp) / 0.52, 0.0, 1.0), 2.15) * smoothstep(0.68, 0.05, yN);
    float filament = pow(smoothstep(0.32, 0.92, ridges * 0.76 + micro * 0.34), 1.65);
    heat = clamp((field * 0.68 + coreBias * 0.26 + filament * 0.28) *
                 (1.0 - 0.50 * age) * (1.0 - 0.48 * yN), 0.0, 1.0);

    // 6) Dark charcoal soot curling off cooling upper tips & dying wisps
    float sootPattern = smoothstep(0.22, 0.72, (1.0 - billow) * 0.50 + (1.0 - holes) * 0.50);
    float sootZone = smoothstep(0.26, 0.86, yN + age * 0.48) * smoothstep(0.46, 0.08, heat);
    soot = clamp(sootZone * sootPattern * 1.15, 0.0, 0.92);

    hasHeat = true;
    shade = 1.0;
    return mask;
  }
  if (proc == 5u) {
    // Drop: smooth rounded liquid droplet (teardrop bulge at head, smooth rounded tail)
    // Aligns cleanly for both Billboard and velocity-Stretched rain/splash droplets.
    vec2 p = q;
    float headT = clamp(0.5 - 0.5 * p.y, 0.0, 1.0); // 0 = top tail, 1 = bottom round head
    float width = mix(0.24, 0.72, sin(pow(headT, 0.65) * 3.14159265 * 0.68));
    // Shift slightly so the bulb sits around p.y = -0.18 with smooth rounded caps
    float dy = p.y * 0.96 + 0.06;
    float d = length(vec2(p.x / max(width, 0.14), dy));
    float mask = smoothstep(0.98, 0.70, d);
    // Output rim thickness factor via shade
    float nz = sqrt(clamp(1.0 - d * d, 0.0, 1.0));
    shade = clamp(0.45 + 0.55 * nz, 0.0, 1.0);
    return mask;
  }
  // 6u: HeatNoise mask (soft radial Gaussian falloff — zero visible quad seams)
  return exp(-r * r * 4.2) * smoothstep(1.0, 0.35, r);
}

void main() {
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
                          blendMode == 1u, shade, heat, soot, hasHeat);
    if (hasHeat) {
      float lum = max(max(tint.r, tint.g), max(tint.b, 0.001));
      // Soft headroom compression prevents high hdrIntensity from clipping flames to flat white
      float fireLum = (procTex == 4u) ? clamp(lum / (1.0 + lum * 0.46), 0.14, 1.48) : lum;
      vec3 bb = flameColor(heat);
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
      float rl = max(length(q), 1e-4);
      offsetDir = q / rl;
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
    if (procTex == 4u) {
      float addW = pow(mask, 1.85) * (0.05 + 0.24 * heat * heat) *
                   (1.0 - soot * 0.95) * inColorAlpha.w * softFade;
      vec3 colAdd = tint * vec3(1.0, 0.54, 0.22) * addW;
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
    vec2 dq = inQuadUv * 2.0 - 1.0;
    float r2 = clamp(dot(dq * vec2(1.45, 1.0), dq * vec2(1.45, 1.0)), 0.0, 1.0);
    float nz = sqrt(max(1.0 - r2, 0.0));
    vec3 nView = normalize(vec3(dq.x * 1.45, dq.y, max(nz, 0.05)));
    vec3 viewDir = normalize(-inRelPos);
    vec3 right = env.camBasis0.xyz;
    vec3 up = env.camBasis1.xyz;
    vec3 fwd = env.camBasis2.xyz;
    vec3 nWorld = normalize(right * nView.x + up * nView.y - fwd * nView.z);
    vec3 toSun = normalize(lights.sunDir.xyz);
    vec3 halfVec = normalize(toSun + viewDir);
    float fres = 0.04 + 0.96 * pow(1.0 - clamp(dot(nWorld, viewDir), 0.0, 1.0), 3.6);
    float spec = pow(max(dot(nWorld, halfVec), 0.0), 48.0);
    vec3 skyRefl = mix(lights.ground.rgb, lights.sky.rgb, clamp(nWorld.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 bodyCol = tint * (0.28 + 0.48 * max(lights.sky.rgb + lights.sun.rgb * 0.35, vec3(0.08)));
    vec3 dropCol = mix(bodyCol, skyRefl * 1.15 + lights.sun.rgb * 0.25, clamp(fres * 0.82, 0.0, 1.0)) +
                   lights.sun.rgb * spec * 1.65;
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

  float recvLight = (procTex == 4u || procTex == 2u) ? 0.0 : clamp(inParams.w, 0.0, 1.0);
  vec3 outCol = tint * shade;
  if (recvLight > 0.001) {
    vec3 viewDir = normalize(-inRelPos);
    vec3 toSun = normalize(lights.sunDir.xyz);
    float upFactor = clamp(inQuadUv.y * 0.7 + 0.3, 0.0, 1.0);
    vec3 ambient = mix(lights.ground.rgb, lights.sky.rgb, upFactor) * 0.85;
    float wrapSun = clamp(0.45 + 0.55 * (inQuadUv.y * 0.6 + 0.4), 0.25, 1.0);
    float silver = pow(max(dot(-viewDir, toSun), 0.0), 4.0) * 0.85;
    vec3 lightSum = ambient + lights.sun.rgb * (wrapSun * 0.75 + silver);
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
