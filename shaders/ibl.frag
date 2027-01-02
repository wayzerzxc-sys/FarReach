#version 450
#include "atmosphere.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 pixel;
layout(set=0,binding=0) uniform samplerCube srcCube;
layout(push_constant) uniform IblPush {
 vec4 params;    // x = mode (0=env, 1=irradiance, 2=prefilter, 3=brdfLut), y = face (0..5), z = roughness, w = sunPower
 vec4 sky;       // rgb = skyColor, w = cloudCoverage
 vec4 zenith;    // rgb = zenithColor, w = cloudThickness
 vec4 horizon;   // rgb = horizonColor, w = cloudScale
 vec4 ground;    // rgb = groundColor, w = cloudAltitude
 vec4 sunColor;  // rgb = sunColor, w = 0
 vec4 sunDir;    // xyz = normalized toSun, w = 0
 vec4 cloudTint; // rgb = cloudColor, w = cloudGlow
} pc;
const float PI = 3.14159265;
vec3 cubeDir(int face, vec2 t){
 vec2 p = t * 2.0 - 1.0;
 if(face == 0) return normalize(vec3( 1.0, -p.y, -p.x));
 if(face == 1) return normalize(vec3(-1.0, -p.y,  p.x));
 if(face == 2) return normalize(vec3( p.x,  1.0,  p.y));
 if(face == 3) return normalize(vec3( p.x, -1.0, -p.y));
 if(face == 4) return normalize(vec3( p.x, -p.y,  1.0));
 return normalize(vec3(-p.x, -p.y, -1.0));
}
vec3 evalSky(vec3 dir){
 vec3 sd = normalize(pc.sunDir.xyz);
 float h = dir.y;
 float mu = max(h, 0.0);
 float lowSun = (1.0-smoothstep(0.04, 0.56, sd.y)) * smoothstep(-0.24, -0.02, sd.y);
 float sunDot = max(dot(dir, sd), 0.0);
 vec3 warmSolar = mix(pc.sunColor.rgb, pc.sunColor.rgb * vec3(1.12, 0.78, 0.52), lowSun * 0.55);
 float light = clamp(pc.params.w / 4.5, 0.0, 1.8);
 float mieBroad = exp(-3.2 * length(dir - sd));
 vec3 horizon = mix(pc.horizon.rgb,
                    pc.horizon.rgb * 0.48 + warmSolar * (0.58 + 0.28 * lowSun),
                    clamp(light * mieBroad * 0.92, 0.0, 1.0));
 float midT = 1.0 - exp(-5.8 * pow(max(mu, 1e-5), 0.90));
 vec3 upper = mix(horizon, pc.sky.rgb, midT);
 upper = mix(upper, pc.zenith.rgb, smoothstep(0.18, 0.96, mu));
 float haze = exp(-abs(h) * 6.5);
 upper = mix(upper, horizon, haze * 0.45);
 float antiDot = max(dot(vec3(dir.x, 0.0, dir.z), -vec3(sd.x, 0.0, sd.z)), 0.0);
 float baseLum = dot(pc.sky.rgb, vec3(0.2126, 0.7152, 0.0722)) + dot(pc.horizon.rgb, vec3(0.2126, 0.7152, 0.0722)) * 0.6;
 float atmoMask = smoothstep(0.08, 0.52, light) * smoothstep(0.018, 0.13, baseLum);
 if (antiDot > 0.0 && lowSun > 0.001 && atmoMask > 0.001) {
  float shadowBand = exp(-mu * 16.0);
  vec3 earthShadow = mix(vec3(0.14, 0.19, 0.36), pc.zenith.rgb * 1.1 + vec3(0.06, 0.08, 0.18), 0.45);
  upper = mix(upper, earthShadow * (0.45 + 0.45 * light), antiDot * lowSun * atmoMask * shadowBand * 0.40);
 }
 upper = airLight(upper,dir,sd,pc.sunColor.rgb,light);
 float coverage = clamp(pc.sky.w, 0.0, 1.0);
 float sunDiscAtten = 1.0 - smoothstep(0.25, 0.92, coverage);
 float sunGlow = pow(sunDot, 10.0) * 0.28 + pow(sunDot, 96.0) * 2.8;
 upper += warmSolar * sunGlow * min(pc.params.w, 6.0) * 0.35 * sunDiscAtten;
 vec3 lower = mix(pc.horizon.rgb * 0.35, pc.ground.rgb, clamp(-h * 3.0, 0.0, 1.0));
 if (coverage > 0.001) {
  // Energy-conserving CIE overcast sky dome: blocked direct sunlight is
  // multiple-scattered through the cloud deck into broad diffuse sky light.
  // Strictly zero solar contribution at night (sd.y <= 0).
  float thickness = clamp(pc.zenith.w, 0.2, 2.5);
  float dayGate = smoothstep(0.0, 0.18, sd.y);
  float deckTransmit = 1.0 / (1.0 + 0.32 * max(thickness - 0.6, 0.0));
  float solarFlux = min(pc.params.w, 12.0) * max(sd.y, 0.0);
  vec3 solarCol = mix(pc.sunColor.rgb, warmSolar, lowSun * 0.6);
  float cieProfile = (1.0 + 1.8 * pow(mu, 0.75)) / 2.2;
  float cloudSunScatter = 0.85 + 0.28 * pow(sunDot, 2.0) * (1.0 - 0.55 * smoothstep(0.65, 1.0, coverage));
  vec3 baseSkyMix = mix(pc.horizon.rgb, pc.sky.rgb, 0.35);
  float baseSkyLum = dot(baseSkyMix, vec3(0.2126, 0.7152, 0.0722));
  vec3 cloudBase = mix(baseSkyMix, vec3(baseSkyLum), 0.55) * pc.cloudTint.rgb;
  vec3 diffuseSolar = solarCol * pc.cloudTint.rgb * (solarFlux * 0.24 * deckTransmit);
  float nightDim = 0.25 * (0.2 + 0.8 * smoothstep(-0.20, 0.0, sd.y));
  vec3 overcastSky = (cloudBase * (0.45 + 0.35 * mu) + diffuseSolar * cieProfile * cloudSunScatter) * dayGate
                   + cloudBase * (nightDim * (1.0 - dayGate))
                   + pc.cloudTint.rgb * max(pc.cloudTint.w, 0.0) * 0.15;
  float cloudCover = smoothstep(0.30, 0.95, coverage);
  float domeMask = smoothstep(0.0, 0.12, mu);
  upper = mix(upper, overcastSky, cloudCover * mix(0.65, 1.0, domeMask));
  vec3 overcastGround = pc.ground.rgb * (1.0 + solarFlux * 0.22 * deckTransmit * dayGate * cloudCover);
  lower = mix(mix(pc.horizon.rgb * 0.35, overcastSky * 0.45, cloudCover * 0.65),
              overcastGround, clamp(-h * 3.0, 0.0, 1.0));
 }
 return max(h >= 0.0 ? upper : mix(upper, lower, clamp(-h * 6.0, 0.0, 1.0)), vec3(0.0));
}
float radicalInverseVdC(uint bits){
 bits = (bits << 16u) | (bits >> 16u);
 bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
 bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
 bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
 bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
 return float(bits) * 2.3283064365386963e-10;
}
vec2 hammersley(uint i, uint N){
 return vec2(float(i) / float(N), radicalInverseVdC(i));
}
vec3 importanceSampleGGX(vec2 xi, vec3 N, float roughness){
 float a = roughness * roughness;
 float phi = 2.0 * PI * xi.x;
 float cosTheta = sqrt(max((1.0 - xi.y) / max(1.0 + (a * a - 1.0) * xi.y, 1e-6), 0.0));
 float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
 vec3 H = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
 vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
 vec3 T = normalize(cross(up, N));
 vec3 B = cross(N, T);
 return normalize(T * H.x + B * H.y + N * H.z);
}
float geomSchlickGGX(float nv, float roughness){
 float k = (roughness * roughness) * 0.5;
 return nv / max(nv * (1.0 - k) + k, 1e-6);
}
float geomSmith(float nv, float nl, float roughness){
 return geomSchlickGGX(nv, roughness) * geomSchlickGGX(nl, roughness);
}
vec2 integrateBRDF(float nv, float roughness){
 vec3 V = vec3(sqrt(max(1.0 - nv * nv, 0.0)), 0.0, nv);
 float A = 0.0, B = 0.0;
 vec3 N = vec3(0.0, 0.0, 1.0);
 const uint SAMPLES = 64u;
 for(uint i = 0u; i < SAMPLES; ++i){
  vec2 xi = hammersley(i, SAMPLES);
  vec3 H = importanceSampleGGX(xi, N, roughness);
  vec3 L = normalize(2.0 * dot(V, H) * H - V);
  float nl = max(L.z, 0.0);
  float nh = max(H.z, 0.0);
  float vh = max(dot(V, H), 0.0);
  if(nl > 0.0){
   float G = geomSmith(nv, nl, roughness);
   float Gvis = (G * vh) / max(nh * nv, 1e-5);
   float Fc = pow(1.0 - vh, 5.0);
   A += (1.0 - Fc) * Gvis;
   B += Fc * Gvis;
  }
 }
 return vec2(A, B) / float(SAMPLES);
}
void main(){
 int mode = int(pc.params.x + 0.5);
 int face = int(pc.params.y + 0.5);
 if(mode == 3){
  vec2 brdf = integrateBRDF(clamp(uv.x, 0.001, 1.0), clamp(uv.y, 0.02, 1.0));
  pixel = vec4(brdf, 0.0, 1.0);
  return;
 }
 vec3 N = cubeDir(face, uv);
 if(mode == 0){
  pixel = vec4(evalSky(N), 1.0);
  return;
 }
 if(mode == 1){
  // Diffuse irradiance convolution (compact stratified sampling)
  vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
  vec3 R = normalize(cross(up, N));
  vec3 U = cross(N, R);
  vec3 irr = vec3(0.0);
  float total = 0.0;
  const float delta = 0.25;
  for(float phi = 0.0; phi < 2.0 * PI; phi += delta){
   for(float theta = 0.0; theta < 0.5 * PI; theta += delta){
    vec3 ts = vec3(sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta));
    vec3 sv = ts.x * R + ts.y * U + ts.z * N;
    irr += texture(srcCube, sv).rgb * cos(theta) * sin(theta);
    total += 1.0;
   }
  }
  pixel = vec4(PI * irr / max(total, 1.0), 1.0);
  return;
 }
 // mode == 2: GGX prefiltered specular mip
 float rough = clamp(pc.params.z, 0.0, 1.0);
 if(rough < 0.01){
  pixel = vec4(texture(srcCube, N).rgb, 1.0);
  return;
 }
 vec3 col = vec3(0.0);
 float weight = 0.0;
 const uint SAMPLES = 32u;
 for(uint i = 0u; i < SAMPLES; ++i){
  vec2 xi = hammersley(i, SAMPLES);
  vec3 H = importanceSampleGGX(xi, N, rough);
  vec3 L = normalize(2.0 * dot(N, H) * H - N);
  float nl = max(dot(N, L), 0.0);
  if(nl > 0.0){
   col += texture(srcCube, L).rgb * nl;
   weight += nl;
  }
 }
 pixel = vec4(col / max(weight, 1e-4), 1.0);
}
