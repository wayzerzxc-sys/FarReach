#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 outLum;
layout(set=0,binding=0) uniform sampler2D srcTex;
layout(set=0,binding=1) uniform sampler2D prevAdaptTex;
layout(push_constant) uniform AdaptPush{
 vec4 params; // x = mode (0=grid, 1=adapt), y = initialized, z = dt, w = keyValue
 vec4 bounds; // xy = vpMin, zw = vpMax
 vec4 limits; // x = minEV, y = maxEV, z = speedUp, w = speedDown
} p;
float luma(vec3 c){ return dot(max(c, vec3(0.)), vec3(0.2126, 0.7152, 0.0722)); }
void main(){
 int mode = int(p.params.x + 0.5);
 if (mode == 0) {
  // 16x16 log-luminance downsample over active viewport
  vec2 cellSize = vec2(1.0 / 16.0);
  vec2 baseUv = uv - cellSize * 0.5;
  float sum = 0.0;
  float wsum = 0.0;
  vec2 d = uv - 0.5;
  float centerWeight = max(0.35, 1.0 - dot(d, d) * 1.4);
  for (int y = 0; y < 4; ++y) {
   for (int x = 0; x < 4; ++x) {
    vec2 cellUv = baseUv + vec2(float(x) + 0.5, float(y) + 0.5) * (cellSize * 0.25);
    vec2 texUv = mix(p.bounds.xy, p.bounds.zw, clamp(cellUv, vec2(0.), vec2(1.)));
    float l = luma(texture(srcTex, texUv).rgb);
    float logL = clamp(log2(max(l, 1e-4)), -6.0, 5.5);
    sum += logL * centerWeight;
    wsum += centerWeight;
   }
  }
  outLum = vec4(sum / max(wsum, 1e-4), 0., 0., 1.);
  return;
 }
 // mode == 1: 1x1 geometric-mean luminance + exponential eye adaptation
 float sum = 0.0;
 for (int y = 0; y < 16; ++y)
  for (int x = 0; x < 16; ++x)
   sum += texelFetch(srcTex, ivec2(x, y), 0).r;
 float avgLum = exp2(sum * (1.0 / 256.0));
 float targetEV = clamp(p.params.w / max(avgLum, 1e-4), p.limits.x, p.limits.y);
 float rawPrev = texelFetch(prevAdaptTex, ivec2(0, 0), 0).r;
 if (p.params.y < 0.5 || isnan(rawPrev) || isinf(rawPrev) || rawPrev <= 0.0) {
  outLum = vec4(targetEV, avgLum, 0., 1.);
  return;
 }
 float prevEV = clamp(rawPrev, p.limits.x, p.limits.y);
 float speed = (targetEV < prevEV) ? p.limits.z : p.limits.w;
 float ev = mix(prevEV, targetEV, 1.0 - exp(-max(speed, 0.05) * clamp(p.params.z, 0.0, 0.25)));
 outLum = vec4(ev, avgLum, 0., 1.);
}
