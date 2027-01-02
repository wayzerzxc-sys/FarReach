#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 pixel;
layout(set=0,binding=0) uniform sampler2D hdrTex;
layout(set=0,binding=1) uniform sampler2D bloomTex;
#include "env_block.glsl"
layout(set=0,binding=3) uniform sampler2D depthTex;
layout(set=0,binding=4) uniform sampler2D adaptTex;
layout(set=0,binding=5) uniform sampler2D aoTex;
layout(set=0,binding=6) uniform sampler2D shaftsTex;
vec3 sampleHdr(vec2 p){
 return max(texture(hdrTex, clamp(p, env.viewportUv.xy, env.viewportUv.zw)).rgb, vec3(0.));
}
float luma(vec3 c){ return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
// Perceptual bounded luma for HDR FXAA 3.11 edge detection (prevents bloom spikes from dominating).
float fxaaLuma(vec3 c){
 float l = max(dot(max(c, vec3(0.0)), vec3(0.299, 0.587, 0.114)), 0.0);
 return sqrt(l / (1.0 + l));
}
float linearViewZ(float d){
 float zn = max(env.camBasis0.w, 1e-4);
 if (env.camBasis1.w > 0.5)
  return zn + (1.0 - d) * max(env.camBasis2.w, 1.0);
 return (d > 1e-6) ? (zn / d) : 1e6;
}
vec3 applyFXAA(vec2 texUv, vec2 ts, vec3 rgbM){
 const float EDGE_THRESHOLD = 0.125;
 const float EDGE_THRESHOLD_MIN = 0.0312;
 const float SUBPIX_QUALITY = 0.75;
 const int ITERATIONS = 6;
 const float OFFSETS[6] = float[6](1.0, 1.5, 2.0, 2.0, 2.0, 4.0);

 float lumaM = fxaaLuma(rgbM);
 float lumaN = fxaaLuma(sampleHdr(texUv + vec2(0.0, -ts.y)));
 float lumaS = fxaaLuma(sampleHdr(texUv + vec2(0.0,  ts.y)));
 float lumaW = fxaaLuma(sampleHdr(texUv + vec2(-ts.x, 0.0)));
 float lumaE = fxaaLuma(sampleHdr(texUv + vec2( ts.x, 0.0)));

 float lumaMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
 float lumaMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
 float lumaRange = lumaMax - lumaMin;
 if (lumaRange < max(EDGE_THRESHOLD_MIN, lumaMax * EDGE_THRESHOLD))
  return rgbM;

 float lumaNW = fxaaLuma(sampleHdr(texUv + vec2(-ts.x, -ts.y)));
 float lumaNE = fxaaLuma(sampleHdr(texUv + vec2( ts.x, -ts.y)));
 float lumaSW = fxaaLuma(sampleHdr(texUv + vec2(-ts.x,  ts.y)));
 float lumaSE = fxaaLuma(sampleHdr(texUv + vec2( ts.x,  ts.y)));

 float lumaDownUp = lumaS + lumaN;
 float lumaLeftRight = lumaW + lumaE;
 float lumaLeftCorners = lumaSW + lumaNW;
 float lumaDownCorners = lumaSW + lumaSE;
 float lumaRightCorners = lumaSE + lumaNE;
 float lumaUpCorners = lumaNE + lumaNW;

 float edgeHorz = abs(-2.0 * lumaW + lumaLeftCorners) +
                  abs(-2.0 * lumaM + lumaDownUp) * 2.0 +
                  abs(-2.0 * lumaE + lumaRightCorners);
 float edgeVert = abs(-2.0 * lumaN + lumaUpCorners) +
                  abs(-2.0 * lumaM + lumaLeftRight) * 2.0 +
                  abs(-2.0 * lumaS + lumaDownCorners);
 bool isHorizontal = (edgeHorz >= edgeVert);

 float luma1 = isHorizontal ? lumaN : lumaW;
 float luma2 = isHorizontal ? lumaS : lumaE;
 float grad1 = luma1 - lumaM;
 float grad2 = luma2 - lumaM;
 bool is1Steepest = abs(grad1) >= abs(grad2);
 float gradScaled = 0.25 * max(abs(grad1), abs(grad2));

 float stepLen = isHorizontal ? -ts.y : -ts.x;
 float lumaLocalAvg = 0.0;
 if (is1Steepest) {
  lumaLocalAvg = 0.5 * (luma1 + lumaM);
 } else {
  stepLen = -stepLen;
  lumaLocalAvg = 0.5 * (luma2 + lumaM);
 }

 vec2 currentUv = texUv;
 if (isHorizontal)
  currentUv.y += stepLen * 0.5;
 else
  currentUv.x += stepLen * 0.5;

 vec2 edgeOffset = isHorizontal ? vec2(ts.x, 0.0) : vec2(0.0, ts.y);
 vec2 uv1 = currentUv - edgeOffset;
 vec2 uv2 = currentUv + edgeOffset;
 float lumaEnd1 = fxaaLuma(sampleHdr(uv1)) - lumaLocalAvg;
 float lumaEnd2 = fxaaLuma(sampleHdr(uv2)) - lumaLocalAvg;
 bool reached1 = abs(lumaEnd1) >= gradScaled;
 bool reached2 = abs(lumaEnd2) >= gradScaled;
 bool reachedBoth = reached1 && reached2;
 if (!reached1) uv1 -= edgeOffset;
 if (!reached2) uv2 += edgeOffset;

 if (!reachedBoth) {
  for (int i = 1; i < ITERATIONS; ++i) {
   if (!reached1) {
    lumaEnd1 = fxaaLuma(sampleHdr(uv1)) - lumaLocalAvg;
    reached1 = abs(lumaEnd1) >= gradScaled;
   }
   if (!reached2) {
    lumaEnd2 = fxaaLuma(sampleHdr(uv2)) - lumaLocalAvg;
    reached2 = abs(lumaEnd2) >= gradScaled;
   }
   reachedBoth = reached1 && reached2;
   if (!reached1) uv1 -= edgeOffset * OFFSETS[i];
   if (!reached2) uv2 += edgeOffset * OFFSETS[i];
   if (reachedBoth) break;
  }
 }

 float dist1 = isHorizontal ? (texUv.x - uv1.x) : (texUv.y - uv1.y);
 float dist2 = isHorizontal ? (uv2.x - texUv.x) : (uv2.y - texUv.y);
 bool isDir1 = dist1 < dist2;
 float distFinal = min(dist1, dist2);
 float edgeLen = max(dist1 + dist2, 1e-6);
 float pixelOffset = -distFinal / edgeLen + 0.5;
 bool isMLess = lumaM < lumaLocalAvg;
 bool correctVar = ((isDir1 ? lumaEnd1 : lumaEnd2) < 0.0) != isMLess;
 float finalOffset = correctVar ? pixelOffset : 0.0;

 float lumaAvg = (1.0 / 12.0) * (2.0 * (lumaDownUp + lumaLeftRight) + lumaLeftCorners + lumaRightCorners);
 float subpix1 = clamp(abs(lumaAvg - lumaM) / max(lumaRange, 1e-5), 0.0, 1.0);
 float subpix2 = (-2.0 * subpix1 + 3.0) * subpix1 * subpix1;
 float subpixOffset = subpix2 * subpix2 * SUBPIX_QUALITY;
 finalOffset = max(finalOffset, subpixOffset);

 vec2 finalUv = texUv;
 if (isHorizontal)
  finalUv.y += finalOffset * stepLen;
 else
  finalUv.x += finalOffset * stepLen;
 return sampleHdr(finalUv);
}
vec3 tonemapACES(vec3 x){
 return clamp(x*(2.51*x+.03)/(x*(2.43*x+.59)+.14), 0., 1.);
}
vec3 agxDefaultContrastApprox(vec3 x){
 vec3 x2 = x * x;
 vec3 x4 = x2 * x2;
 return + 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4
        - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 tonemapAgX(vec3 x){
 const mat3 AgXInset = mat3(
  0.842479062253094,  0.0423282422610123, 0.0423756549057051,
  0.0784335999999992, 0.878468636469772,  0.0784336,
  0.0792237451477643, 0.0791661274605434, 0.879142973793104);
 const mat3 AgXOutset = mat3(
  1.19687900512017,  -0.0528968517574562, -0.0529716355144438,
 -0.0980208811401368, 1.15190312990417,   -0.0980434501171241,
 -0.0990297440797205,-0.0989611768448433,  1.15107367264116);
 x = max(AgXInset * x, vec3(1e-10));
 x = clamp((log2(x) - (-12.47393)) / (4.026069 - (-12.47393)), 0., 1.);
 x = max(agxDefaultContrastApprox(x), vec3(0.));
 return clamp(AgXOutset * pow(x, vec3(2.2)), 0., 1.);
}
vec3 hableCurve(vec3 x){
 const float A=0.15, B=0.50, C=0.10, D=0.20, E=0.02, F=0.30;
 return ((x*(A*x+C*B)+D*E)/(x*(A*x+B)+D*F)) - E/F;
}
vec3 tonemapFilmic(vec3 x){
 return clamp(hableCurve(x * 2.0) / hableCurve(vec3(11.2)), 0., 1.);
}
float hash12(vec2 p){
 vec3 p3 = fract(vec3(p.xyx) * 0.1031);
 p3 += dot(p3, p3.yzx + 33.33);
 return fract((p3.x + p3.y) * p3.z);
}
float ign(vec2 p){
 return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}
vec3 ghostDisc(vec2 p, vec2 center, float radius, float soft, vec3 tint){
 float d = length(p - center);
 float ring = 1.0 - smoothstep(radius - soft, radius, d);
 float edge = smoothstep(radius * 0.55, radius * 0.92, d) * 0.55;
 return tint * ring * (0.45 + edge);
}
vec3 computeLensFlare(vec2 vpUv, vec2 vpMin, vec2 vpMax){
 float flare = env.lensParams.x;
 if (flare <= 1e-4 || env.sunScreen.z < 0.5) return vec3(0.);
 vec2 sunUv = env.sunScreen.xy;
 vec2 edge = min(sunUv, 1.0 - sunUv);
 float edgeFade = smoothstep(-0.12, 0.14, min(edge.x, edge.y));
 if (edgeFade <= 1e-4) return vec3(0.);
 vec2 sunTexUv = mix(vpMin, vpMax, clamp(sunUv, vec2(0.), vec2(1.)));
 vec2 stepUv = 0.008 * (vpMax - vpMin);
 float vis = 0.0;
 for (int y = -1; y <= 1; ++y)
  for (int x = -1; x <= 1; ++x)
   vis += (texture(depthTex, clamp(sunTexUv + vec2(x, y) * stepUv, vpMin, vpMax)).r <= 1e-5) ? 1.0 : 0.0;
 vis *= (1.0 / 9.0);
 // A cloud can conceal the sun without writing depth. Attenuate by the
 // physical cloud optical transmittance along the camera-to-sun ray and
 // suppress ghosts when the solar disc is missing from the linear HDR image.
 vis *= smoothstep(0.04, 0.38, env.cloudOrigin.z);
 if (all(greaterThanEqual(sunUv,vec2(0.))) && all(lessThanEqual(sunUv,vec2(1.)))) {
  float solarLum = luma(sampleHdr(sunTexUv));
  vis *= smoothstep(.65,4.5,solarLum);
 }
 if (vis <= 1e-3) return vec3(0.);
 float aspect = max(env.sunScreen.w, 0.2);
 vec2 p = (vpUv - 0.5) * vec2(aspect, 1.0);
 vec2 s = (sunUv - 0.5) * vec2(aspect, 1.0);
 vec2 diff = p - s;
 vec3 result = vec3(0.);
 float light = clamp(env.sunColor.w / 4.5, 0.0, 1.8);
 float dist = length(diff);
 float ang = atan(diff.y, diff.x);
 float rays = pow(abs(cos(ang * 3.0 + 0.3)), 10.0) * 0.45
            + pow(abs(cos(ang * 6.0 - 0.8)), 16.0) * 0.25;
 result += env.sunColor.rgb * (exp(-dist * 10.0) * 0.22 + exp(-dist * 5.0) * rays * 0.45);
 float streak = max(env.lensParams.z, 0.0);
 if (streak > 1e-4) {
  float sy = exp(-abs(diff.y) * 95.0), sx = exp(-abs(diff.x) * 2.2);
  float syW = exp(-abs(diff.y) * 26.0), sxW = exp(-abs(diff.x) * 3.4);
  vec3 streakCol = mix(vec3(0.45, 0.72, 1.0), env.sunColor.rgb, exp(-abs(diff.x) * 5.5));
  result += streakCol * (sx * sy * 0.85 + sxW * syW * 0.24) * streak;
 }
 float ghosts = max(env.lensParams.y, 0.0);
 if (ghosts > 1e-4) {
  vec2 axis = -s;
  vec3 g = ghostDisc(p, axis * 0.38, 0.065, 0.025, vec3(1.0, 0.76, 0.42)) * 0.22
         + ghostDisc(p, axis * 0.68, 0.115, 0.055, vec3(0.42, 0.88, 1.0)) * 0.14
         + ghostDisc(p, axis * 1.08, 0.048, 0.022, vec3(1.0, 0.48, 0.78)) * 0.24
         + ghostDisc(p, axis * 1.38, 0.145, 0.065, vec3(0.65, 1.0, 0.68)) * 0.11
         + ghostDisc(p, axis * 1.72, 0.085, 0.035, vec3(1.0, 0.84, 0.50)) * 0.16
         + ghostDisc(p, s * 0.42,    0.052, 0.024, vec3(0.55, 0.82, 1.0)) * 0.18;
  float hr = length(p - axis * 0.9);
  vec3 haloCol = vec3(exp(-pow((hr - 0.232) * 30.0, 2.0)),
                      exp(-pow((hr - 0.240) * 28.0, 2.0)),
                      exp(-pow((hr - 0.248) * 30.0, 2.0)));
  result += (g + haloCol * 0.11) * ghosts;
 }
 return result * env.sunColor.rgb * flare * vis * edgeFade * light;
}
// Four bilinear taps integrate the staggered ray samples before compositing.
vec3 filteredShafts(vec2 p) {
 if (env.skyDetail.w <= 1e-4 || env.sunScreen.z < 0.5) return vec3(0.);
 vec2 d = 0.75 / vec2(textureSize(shaftsTex, 0));
 return 0.25 * (texture(shaftsTex, p + d).rgb + texture(shaftsTex, p - d).rgb
              + texture(shaftsTex, p + vec2(d.x,-d.y)).rgb
              + texture(shaftsTex, p - vec2(d.x,-d.y)).rgb);
}
// Matches the 5-wave Gerstner height in water.vert for exact lens-meniscus split-view alignment.
float evalWaterWaveY(vec2 localXZ, float t) {
 float baseAmp = max(0.0, env.waterWave.x);
 if (baseAmp <= 1e-5) return 0.0;
 const float TWO_PI = 6.283185307;
 const float DIR_ANGLES[5]   = float[5](0.0, -0.58, 0.43, -1.12, 0.88);
 const float LEN_SCALES[5]   = float[5](1.00, 0.62, 0.37, 0.21, 0.13);
 const float AMP_WEIGHTS[5]  = float[5](0.46, 0.26, 0.15, 0.08, 0.05);
 const float SPEED_SCALES[5] = float[5](1.00, 1.18, 1.42, 1.75, 2.15);
 float baseLen = max(0.25, env.waterWave.y);
 float baseSpeed = env.waterWave.z;
 vec2 baseDir = env.waterWind.xy;
 float bLen = length(baseDir);
 baseDir = bLen > 1e-5 ? baseDir / bLen : vec2(0.8, 0.6);
 vec2 waveXZ = localXZ - env.waterWind.zw * t;
 float y = 0.0;
 for (int i = 0; i < 5; ++i) {
  float c = cos(DIR_ANGLES[i]);
  float s = sin(DIR_ANGLES[i]);
  vec2 d = vec2(baseDir.x * c - baseDir.y * s, baseDir.x * s + baseDir.y * c);
  float wl = max(0.15, baseLen * LEN_SCALES[i]);
  float k = TWO_PI / wl;
  float a = baseAmp * AMP_WEIGHTS[i];
  float omega = sqrt(9.81 * k) * baseSpeed * SPEED_SCALES[i];
  y += a * sin(k * dot(d, waveXZ) - omega * t);
 }
 return y;
}
void main(){
 vec2 vpMin = env.viewportUv.xy;
 vec2 vpMax = env.viewportUv.zw;
 vec2 vpSpan = vpMax - vpMin;
 vec2 vpUv = uv;
 // viewportUv stores texel centers. Rasterization already adds half a pixel.
 vec2 texUv = gl_FragCoord.xy / vec2(textureSize(hdrTex, 0));
 vec2 centered = vpUv - 0.5;
 vec2 ts = 1.0 / vec2(textureSize(hdrTex, 0));
 // Sample center depth once and reuse across motion blur, DoF, AO, and underwater optics.
 vec2 clampedTexUv = clamp(texUv, vpMin, vpMax);
 float mb = env.lensParams.w;
 float dof = env.gradeExtra.w;
 bool aoActive = env.iblParams.y > 0.5 && env.iblParams.z > 1e-4;
 bool uwNearby = env.waterPlane.w > 0.5 || env.aoParams.z > 0.0;
 bool needMb = mb > 1e-4 && env.camDelta.w > 0.5;
 float dC = (needMb || dof > 1e-4 || aoActive || uwNearby)
  ? texture(depthTex, clampedTexUv).r
  : 0.0;
 // Depth-reprojected camera motion blur
 vec2 blurVel = vec2(0.);
 if (needMb) {
  vec2 ndc = vpUv * 2.0 - 1.0;
  vec3 worldDir = env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz;
  float linZ = linearViewZ(dC);
  vec4 prevClip = (dC > 1e-6)
   ? env.prevVP * vec4((env.camBasis1.w > 0.5
        ? (env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz * linZ)
        : (worldDir * linZ)) + env.camDelta.xyz, 1.0)
   : env.prevVP * vec4(worldDir, 0.0);
  if (prevClip.w > 1e-4) {
   vec2 prevVpUv = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
   blurVel = (vpUv - prevVpUv) * (mb * 0.5);
   float maxR = max(env.adaptTiming.w, 0.005);
   float len = length(blurVel);
   if (len > maxR) blurVel *= maxR / len;
  }
 }
 // Gather HDR (with clean 6-tap motion blur + decoupled chromatic aberration)
 float ca = env.postParams.z * 0.0045;
 bool motionActive = dot(blurVel, blurVel) > 1e-9;
 vec3 hdr = vec3(0.);
 if (motionActive) {
  const int SAMPLES = 6;
  float jitter = ign(gl_FragCoord.xy) - 0.5;
  vec2 texVel = blurVel * vpSpan;
  vec2 caOff = (ca > 1e-5) ? (centered * length(centered) * 2.0 * ca) : vec2(0.0);
  for (int i = 0; i < SAMPLES; ++i) {
   vec2 sUv = texUv + texVel * (((float(i) + 0.5 + jitter) / float(SAMPLES)) - 0.5);
   if (ca > 1e-5) {
    // Keep R, G, and B all blurred along the same motion vector (prevents green ghosting).
    hdr.r += sampleHdr(sUv + caOff).r;
    hdr.g += sampleHdr(sUv).g;
    hdr.b += sampleHdr(sUv - caOff).b;
   } else {
    hdr += sampleHdr(sUv);
   }
  }
  hdr *= (1.0 / float(SAMPLES));
 } else if (ca > 1e-5) {
  vec2 dir = centered * length(centered) * 2.0;
  hdr = vec3(sampleHdr(texUv + dir * ca).r, sampleHdr(texUv).g, sampleHdr(texUv - dir * ca).b);
 } else {
  hdr = sampleHdr(texUv);
 }
 // Real luma edge-directed FXAA 3.11 (skip when motion blur is active so a blurred center
 // is never mixed with unblurred neighbors from hdrTex).
 float sharp = env.postParams.w;
 if (env.gradeExtra.x > 0.5 && !motionActive) {
  hdr = applyFXAA(texUv, ts, hdr);
 } else if (sharp > 1e-4 && !motionActive) {
  vec3 n = sampleHdr(texUv - vec2(0.,ts.y));
  vec3 s = sampleHdr(texUv + vec2(0.,ts.y));
  vec3 w = sampleHdr(texUv - vec2(ts.x,0.));
  vec3 e = sampleHdr(texUv + vec2(ts.x,0.));
  vec3 avg = (n+s+w+e)*0.25;
  float m = luma(hdr), ln = luma(n), ls = luma(s), lw = luma(w), le = luma(e);
  float lo = min(m,min(min(ln,ls),min(lw,le)));
  float hi = max(m,max(max(ln,ls),max(lw,le)));
  float contrast = (hi-lo)/max(hi,0.035);
  float amount = sharp * 1.4 * (1.0-smoothstep(0.08,0.35,contrast));
  hdr = max(hdr+(hdr-avg)*amount,vec3(0.));
 }
 // Optional bokeh Depth of Field (depth-driven radial gather)
 if (dof > 1e-4) {
  float distM = (dC > 1e-6) ? linearViewZ(dC) : 250.0;
  float coc = clamp(abs(distM - env.gradeExtra.z) / max(env.gradeExtra.z * 0.85, 2.0), 0., 1.) * dof;
  if (coc > 0.02) {
   vec3 dAcc = hdr;
   const float ANG = 2.3999632;
   for (int i = 1; i <= 8; ++i) {
    float r = sqrt(float(i) / 8.0) * coc * 0.008;
    float a = float(i) * ANG + ign(gl_FragCoord.xy) * 6.2831;
    dAcc += sampleHdr(texUv + vec2(cos(a), sin(a)) * r * vec2(1.0, max(env.sunScreen.w, 1.0)));
   }
   hdr = dAcc * (1.0 / 9.0);
  }
 }
 // Half-res GTAO contact darkening with depth-aware bilateral upsample
 // (prevents dark halos bleeding across thin ankles, limbs, or railings).
 if (aoActive) {
  vec2 aoSize = max(vec2(textureSize(aoTex, 0)), vec2(1.0));
  vec2 aoTexel = 1.0 / aoSize;
  float ao = 1.0;
  if (dC > 1e-6) {
   float zC = linearViewZ(dC);
   float zThresh = max(zC * 0.035, 0.025);
   vec2 aoCoord = vpUv * aoSize - 0.5;
   vec2 f = clamp(fract(aoCoord), vec2(0.0), vec2(1.0));
   vec2 baseUv = (floor(aoCoord) + 0.5) * aoTexel;
   float wSum = 0.0;
   float aSum = 0.0;
   for (int oy = 0; oy < 2; ++oy) {
    for (int ox = 0; ox < 2; ++ox) {
     vec2 aUv = clamp(baseUv + vec2(float(ox), float(oy)) * aoTexel, vec2(0.0), vec2(1.0));
     vec2 dUv = clamp(vpMin + aUv * vpSpan, vpMin, vpMax);
     float dS = texture(depthTex, dUv).r;
     if (dS <= 1e-6) continue;
     float zS = linearViewZ(dS);
     float bw = (ox == 0 ? (1.0 - f.x) : f.x) * (oy == 0 ? (1.0 - f.y) : f.y);
     float dz = abs(zS - zC) / zThresh;
     float w = bw * exp(-dz * dz * 4.0) + 1e-4;
     aSum += clamp(texture(aoTex, aUv).r, 0.0, 1.0) * w;
     wSum += w;
    }
   }
   ao = wSum > 1e-4 ? clamp(aSum / wSum, 0.0, 1.0) : 1.0;
  }
  float ambRatio = clamp(texture(hdrTex, clamp(texUv, vpMin, vpMax)).a, 0.0, 1.0);
  hdr *= mix(1.0, ao, ambRatio);
 }
 // Engine-level underwater & half-submerged split-view optics.
 // Zero cost when camera is away from water (env.waterPlane.w <= 0.5 && env.aoParams.z <= 0).
 if (env.waterPlane.w > 0.5 || env.aoParams.z > 0.0) {
  vec2 ndc = vpUv * 2.0 - 1.0;
  vec3 worldDir = env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz;
  float nearPlane = max(env.camBasis0.w, 1e-4);
  float wt = env.waterCenter.w;
  float tAnim = env.balanceParams.w;

  // Evaluate exact wave height where this pixel's ray crosses the near plane (matches water.frag clip!).
  vec3 nearRel = worldDir * nearPlane;
  float waveY = (env.waterPlane.w > 0.5) ? evalWaterWaveY(nearRel.xz - env.waterCenter.xz, wt) : 0.0;
  float surfYRel = (env.waterPlane.w > 0.5) ? (env.waterCenter.y + waveY) : env.aoParams.z;
  float signedH = (env.waterPlane.w > 0.5) ? (nearRel.y - surfYRel) : -env.aoParams.z;

  // Crisp per-pixel waterline mask: dry air above waveY, underwater below waveY!
  float uwMask = 1.0 - smoothstep(-0.0022, 0.0022, signedH);
  float meniscus = (env.waterPlane.w > 0.5) ? exp(-pow(signedH / 0.0028, 2.0)) : 0.0;

  if (uwMask > 1e-3 || meniscus > 0.01) {
   float rayLen = length(worldDir);
   float zScene = (dC > 1e-6) ? linearViewZ(dC) : 40.0;

   // Intersect ray with water plane so sky pixels behind Snell's Window NEVER get 40 m of fog/blur!
   bool lookingAtCeiling = false;
   float zWaterHit = 1e6;
   if (env.waterPlane.w > 0.5 && env.waterCenter.y > 0.0 && worldDir.y > 0.001) {
    zWaterHit = env.waterCenter.y / worldDir.y;
    lookingAtCeiling = (zScene > zWaterHit);
   }
   float waterDist = (lookingAtCeiling ? zWaterHit : zScene) * rayLen;
   // water.frag already applied exact Beer-Lambert over surfDist on ceiling pixels — skip double fog!
   float ceilWeight = lookingAtCeiling ? (1.0 - smoothstep(0.0, 0.10, zScene - zWaterHit)) : 1.0;

   // Gentle animated ripple wobble (very subtle on Snell's Window & near meniscus).
   float wobbleScale = mix(0.00045, 0.0013, ceilWeight) * uwMask;
   vec2 wobble = vec2(
    sin(vpUv.y * 13.0 + tAnim * 2.1) + 0.45 * sin(vpUv.x * 21.0 - tAnim * 1.6),
    cos(vpUv.x * 15.0 + tAnim * 1.8) + 0.45 * cos(vpUv.y * 19.0 + tAnim * 1.4)
   ) * wobbleScale;
   // Subtle refractive bend right across the curved dome-port meniscus band.
   vec2 meniscusOff = vec2(0.0, (signedH / 0.006) * meniscus * 0.0055);
   vec2 uwUv = clamp(texUv + (wobble + meniscusOff) * vpSpan, vpMin, vpMax);
   // Guard against pulling sky pixels down across the meniscus.
   if (env.waterPlane.w > 0.5 && meniscus < 0.05 && uwMask > 0.9) {
    float dTest = texture(depthTex, uwUv).r;
    if (dTest > 1e-6 && (nearPlane / dTest) < nearPlane * 1.01) uwUv = texUv;
   }

   // Realistic crystal-pool clarity: crisp up close (0.3-1.2 px), gently soft only at far distances (> 6 m).
   float blurPx = mix(0.35, 3.0, smoothstep(0.6, 10.0, waterDist)) * mix(0.20, 1.0, ceilWeight) * uwMask;
   vec3 uwHdr;
   if (blurPx > 0.45) {
    vec2 blurRad = blurPx * ts;
    vec2 disp = blurRad * 0.18;
    float rot = ign(gl_FragCoord.xy) * 6.2831853;
    vec3 acc = vec3(0.0);
    const float GOLDEN = 2.39996323;
    for (int i = 0; i < 8; ++i) {
     float r = sqrt((float(i) + 0.5) / 8.0);
     float a = float(i) * GOLDEN + rot;
     vec2 off = vec2(cos(a), sin(a)) * r * blurRad;
     acc.r += sampleHdr(uwUv + off + disp).r;
     acc.g += sampleHdr(uwUv + off).g;
     acc.b += sampleHdr(uwUv + off - disp).b;
    }
    uwHdr = acc * (1.0 / 8.0);
   } else {
    vec2 disp = vec2(0.35 * uwMask * ts.x, 0.0);
    uwHdr = vec3(sampleHdr(uwUv + disp).r, sampleHdr(uwUv).g, sampleHdr(uwUv - disp).b);
   }

   // Physical Beer-Lambert absorption & scatter matching water.frag sigma identically.
   float absK = max(env.aoParams.w, 0.05);
   vec3 sigma = vec3(0.55, 0.16, 0.08) * absK;
   vec3 ext = exp(-sigma * min(waterDist, 18.0));
   vec3 scatterCol = env.underwaterColor.rgb * (0.38 + 0.48 * clamp(env.sunColor.w / 4.5, 0.0, 1.4));
   vec3 absorbed = uwHdr * ext + scatterCol * (1.0 - ext) * 0.55;
   uwHdr = mix(uwHdr, absorbed, ceilWeight);

   // Very subtle dancing caustic shimmer in submerged volume.
   float caust = 0.5 + 0.5 * sin(vpUv.x * 24.0 + tAnim * 1.8 + sin(vpUv.y * 17.0 - tAnim * 1.2));
   uwHdr *= 1.0 + caust * 0.035 * ceilWeight * uwMask;

   hdr = mix(hdr, uwHdr, uwMask);

   // GoPro split-dome glassy meniscus rim: crisp dark teal underside + thin sunlit upper highlight.
   if (meniscus > 0.01) {
    float upper = smoothstep(-0.0018, 0.0022, signedH);
    vec3 rimDark = mix(env.underwaterColor.rgb * 0.18, vec3(0.01, 0.09, 0.14), 0.62);
    vec3 rimBright = mix(env.skyColor.rgb, vec3(0.86, 0.96, 1.0), 0.70) * (0.55 + 0.35 * clamp(env.sunColor.w / 4.5, 0.0, 1.4));
    vec3 menCol = mix(rimDark, rimBright, upper);
    hdr = mix(hdr, menCol, meniscus * 0.52);
   }
  }
 }
 // HDR bloom + subtle warm photographic halation around bright backlit edges (reuses bloomTex)
 if (env.bloomParams.x > 0.5 && env.bloomParams.z > 0.) {
  vec3 bloomCol = max(texture(bloomTex, clamp(texUv, vpMin, vpMax)).rgb, vec3(0.));
  vec3 halation = max(bloomCol - vec3(0.18), vec3(0.)) * vec3(1.0, 0.28, 0.08) * 0.26;
  hdr += (bloomCol + halation) * env.bloomParams.z;
 }
 // Volumetric God Rays + optical Lens Flare
 hdr += filteredShafts(vpUv);
 hdr += computeLensFlare(vpUv, vpMin, vpMax);
 // Exposure + GPU eye adaptation
 float ev = env.lift.w;
 if (env.adaptParams.x > 0.5)
  ev *= texelFetch(adaptTex, ivec2(0, 0), 0).r;
 vec3 x = hdr * ev;
 // White balance
 float temp = env.balanceParams.x, tint = env.balanceParams.y;
 if (abs(temp) > 1e-4 || abs(tint) > 1e-4) {
  vec3 wb = vec3(1.0 + temp * 0.28 + tint * 0.10, 1.0 - tint * 0.22, 1.0 - temp * 0.28 + tint * 0.10);
  x = max(x * max(wb, vec3(0.2)), vec3(0.));
 }
 // Tone mapping
 int mode = int(env.gradeParams.x + 0.5);
 vec3 col = (mode == 1) ? tonemapAgX(x)
          : (mode == 2) ? tonemapFilmic(x)
          : (mode == 3) ? x / (1.0 + x)
          : (mode == 4) ? clamp(x, 0., 1.)
                        : tonemapACES(x);
 // Split-tone (Hollywood shadows/highlights color grading)
 float lumC = clamp(luma(col) + env.shadowTint.w * 0.5, 0., 1.);
 vec3 splitMul = mix(env.shadowTint.rgb, env.highlightTint.rgb, smoothstep(0.15, 0.85, lumC));
 col = max(col * splitMul * env.gain.rgb + env.lift.rgb, vec3(0.));
 // Contrast, saturation, gamma
 float contrast = env.gradeParams.y;
 if (abs(contrast - 1.0) > 1e-4) {
  col = pow(max(col, vec3(0.)), vec3(1.0 / 2.2));
  col = clamp((col - 0.5) * contrast + 0.5, 0., 1.);
  col = pow(col, vec3(2.2));
 }
 float sat = env.gradeParams.z;
 if (abs(sat - 1.0) > 1e-4) {
  float lum = luma(col);
  col = max(mix(vec3(lum), col, sat), vec3(0.));
 }
 float gammaVal = max(env.gradeParams.w, 0.2);
 if (abs(gammaVal - 1.0) > 1e-4)
  col = pow(max(col, vec3(0.)), vec3(1.0 / gammaVal));
 // Tinted viewport-centered vignette
 float vig = env.postParams.x;
 if (vig > 1e-4) {
  float soft = max(env.highlightTint.w, 0.2);
  float d = pow(clamp(dot(centered, centered) * 2.4, 0., 1.5), soft);
  col = mix(col, env.vignetteColor.rgb, clamp(vig * d, 0., 1.));
 }
 // Optional retro scanlines (0 = off)
 float scan = env.gradeExtra.y;
 if (scan > 1e-4)
  col *= 1.0 - scan * 0.28 * (.5 + .5 * sin(gl_FragCoord.y * 3.14159));
 // Animated film grain
 float grain = env.postParams.y;
 if (grain > 1e-4) {
  float n = hash12(gl_FragCoord.xy + fract(env.balanceParams.w * 7.31) * 512.0) - 0.5;
  vec3 s = pow(clamp(col, 0., 1.), vec3(1.0 / 2.2));
  col = pow(clamp(s + n * grain, 0., 1.), vec3(2.2));
 }
 pixel = vec4(clamp(col, 0., 1.), 1.);
}
