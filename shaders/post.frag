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
void main(){
 vec2 vpMin = env.viewportUv.xy;
 vec2 vpMax = env.viewportUv.zw;
 vec2 vpSpan = vpMax - vpMin;
 vec2 vpUv = uv;
 // viewportUv stores texel centers. Rasterization already adds half a pixel.
 vec2 texUv = gl_FragCoord.xy / vec2(textureSize(hdrTex, 0));
 vec2 centered = vpUv - 0.5;
 vec2 ts = 1.0 / vec2(textureSize(hdrTex, 0));
 // Depth-reprojected camera motion blur
 vec2 blurVel = vec2(0.);
 float mb = env.lensParams.w;
 if (mb > 1e-4 && env.camDelta.w > 0.5) {
  float d = texture(depthTex, clamp(texUv, vpMin, vpMax)).r;
  vec2 ndc = vpUv * 2.0 - 1.0;
  vec3 worldDir = env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz;
  vec4 prevClip = (d > 1e-6)
   ? env.prevVP * vec4(worldDir * (env.camBasis0.w / d) + env.camDelta.xyz, 1.0)
   : env.prevVP * vec4(worldDir, 0.0);
  if (prevClip.w > 1e-4) {
   vec2 prevVpUv = (prevClip.xy / prevClip.w) * 0.5 + 0.5;
   blurVel = (vpUv - prevVpUv) * (mb * 0.5);
   float maxR = max(env.adaptTiming.w, 0.005);
   float len = length(blurVel);
   if (len > maxR) blurVel *= maxR / len;
  }
 }
 // Gather HDR (with optional FXAA edge smoothing + motion blur + chromatic aberration)
 float ca = env.postParams.z * 0.0045;
 vec3 hdr = vec3(0.);
 if (dot(blurVel, blurVel) > 1e-9) {
  const int SAMPLES = 12;
  float jitter = ign(gl_FragCoord.xy) - 0.5;
  vec2 texVel = blurVel * vpSpan;
  for (int i = 0; i < SAMPLES; ++i) {
   vec2 sUv = texUv + texVel * (((float(i) + 0.5 + jitter) / float(SAMPLES)) - 0.5);
   if (ca > 1e-5) {
    vec2 dir = centered * length(centered) * 2.0;
    hdr.r += sampleHdr(sUv + dir * ca).r;
    hdr.g += sampleHdr(sUv).g;
    hdr.b += sampleHdr(sUv - dir * ca).b;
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
 // Filter across a staircase along the local edge. Keep sharpening
 // away from silhouettes so it cannot undo AA or create black halos.
 float sharp = env.postParams.w;
 if (env.gradeExtra.x > 0.5 || sharp > 1e-4) {
  vec3 n = sampleHdr(texUv - vec2(0.,ts.y));
  vec3 s = sampleHdr(texUv + vec2(0.,ts.y));
  vec3 w = sampleHdr(texUv - vec2(ts.x,0.));
  vec3 e = sampleHdr(texUv + vec2(ts.x,0.));
  vec3 avg = (n+s+w+e)*0.25;
  float m = luma(hdr), ln = luma(n), ls = luma(s), lw = luma(w), le = luma(e);
  float lo = min(m,min(min(ln,ls),min(lw,le)));
  float hi = max(m,max(max(ln,ls),max(lw,le)));
  float contrast = (hi-lo)/max(hi,0.035);
  if (env.gradeExtra.x > 0.5 && contrast > 0.1) {
   vec2 dir = vec2(ls-ln,lw-le);
   float gradient = max(abs(dir.x),abs(dir.y));
   float subpixel = abs(m-luma(avg))/max(hi-lo,1e-5);
   if (gradient > (hi-lo)*0.1) {
    dir *= ts/gradient;
    vec3 inner = 0.5*(sampleHdr(texUv-dir*0.5)+sampleHdr(texUv+dir*0.5));
    vec3 outer = 0.5*(sampleHdr(texUv-dir*1.5)+sampleHdr(texUv+dir*1.5));
    vec3 edge = mix(inner,outer,0.5);
    float l = luma(edge);
    hdr = mix(hdr, (l < lo || l > hi) ? inner : edge, 0.75);
   }
   hdr = mix(hdr,avg,0.75*smoothstep(0.2,1.0,subpixel));
  } else if (sharp > 1e-4) {
   float amount = sharp * 1.4 * (1.0-smoothstep(0.08,0.35,contrast));
   hdr = max(hdr+(hdr-avg)*amount,vec3(0.));
  }
 }
 // Optional bokeh Depth of Field (depth-driven radial gather)
 float dof = env.gradeExtra.w;
 if (dof > 1e-4) {
  float d = texture(depthTex, clamp(texUv, vpMin, vpMax)).r;
  float distM = (d > 1e-6) ? (env.camBasis0.w / d) : 250.0;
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
 // Half-res GTAO contact darkening (applied ONLY to ambient/IBL ratio stored in hdrTex.a)
 if (env.iblParams.y > 0.5 && env.iblParams.z > 1e-4) {
  float ao = clamp(texture(aoTex, clamp(vpUv, vec2(0.), vec2(1.))).r, 0., 1.);
  float ambRatio = clamp(texture(hdrTex, clamp(texUv, vpMin, vpMax)).a, 0., 1.);
  hdr *= mix(1.0, ao, ambRatio);
 }
 // Engine-level underwater optics: wavy refraction, depth-aware blur, chromatic dispersion, and Beer-Lambert tint.
 // Zero cost when camera is above water (env.aoParams.z <= 0).
 float uwDepth = env.aoParams.z;
 float uwAmt = (uwDepth > 0.0) ? smoothstep(0.0, 0.14, uwDepth) : 0.0;
 if (uwAmt > 1e-4) {
  float t = env.balanceParams.w;
  vec2 wobble = vec2(
   sin(vpUv.y * 14.0 + t * 2.3) + 0.5 * sin(vpUv.x * 23.0 - t * 1.7),
   cos(vpUv.x * 16.0 + t * 2.0) + 0.5 * cos(vpUv.y * 21.0 + t * 1.5)
  ) * (0.0028 * uwAmt);
  vec2 uwUv = clamp(texUv + wobble * vpSpan, vpMin, vpMax);
  float rawD = texture(depthTex, uwUv).r;
  float distM = (rawD > 1e-6) ? (env.camBasis0.w / rawD) : 40.0;
  // Soft focus blur: slightly clearer very close to lens, smoothly blurred further away.
  float blurPx = mix(5.5, 13.5, clamp(distM / 6.0, 0.0, 1.0)) * uwAmt;
  vec2 blurRad = blurPx * ts;
  vec2 disp = blurRad * 0.22;
  float rot = ign(gl_FragCoord.xy) * 6.2831853;
  vec3 acc = vec3(0.0);
  const float GOLDEN = 2.39996323;
  for (int i = 0; i < 12; ++i) {
   float r = sqrt((float(i) + 0.5) / 12.0);
   float a = float(i) * GOLDEN + rot;
   vec2 off = vec2(cos(a), sin(a)) * r * blurRad;
   acc.r += sampleHdr(uwUv + off + disp).r;
   acc.g += sampleHdr(uwUv + off).g;
   acc.b += sampleHdr(uwUv + off - disp).b;
  }
  vec3 uwHdr = acc * (1.0 / 12.0);
  // Beer-Lambert absorption & scatter toward water color
  float absK = max(env.aoParams.w, 0.05);
  vec3 ext = exp(-vec3(1.15, 0.34, 0.16) * absK * min(distM, 14.0) * 0.24 * uwAmt);
  vec3 waterFog = env.underwaterColor.rgb * (0.45 + 0.55 * clamp(env.sunColor.w / 4.5, 0.0, 1.4));
  float fogMix = clamp((1.0 - exp(-absK * min(distM, 18.0) * 0.16)) * 0.72 + 0.10, 0.0, 0.86) * uwAmt;
  uwHdr = mix(uwHdr * ext, waterFog, fogMix);
  // Subtle caustic shimmer near lens
  float caust = 0.5 + 0.5 * sin(vpUv.x * 26.0 + t * 1.9 + sin(vpUv.y * 18.0 - t * 1.3));
  uwHdr *= 1.0 + caust * 0.06 * uwAmt;
  hdr = mix(hdr, uwHdr, uwAmt);
 }
 // HDR bloom
 if (env.bloomParams.x > 0.5 && env.bloomParams.z > 0.)
  hdr += max(texture(bloomTex, clamp(texUv, vpMin, vpMax)).rgb, vec3(0.)) * env.bloomParams.z;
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
