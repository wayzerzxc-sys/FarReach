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
  for (int y = 0; y < 4; ++y) {
   for (int x = 0; x < 4; ++x) {
    vec2 cellUv = baseUv + vec2(float(x) + 0.5, float(y) + 0.5) * (cellSize * 0.25);
    vec2 texUv = mix(p.bounds.xy, p.bounds.zw, clamp(cellUv, vec2(0.), vec2(1.)));
    float l = luma(texture(srcTex, texUv).rgb);
    float logL = clamp(log2(max(l, 1e-4)), -6.0, 5.5);
    sum += logL;
   }
  }
  outLum = vec4(sum / 16.0, 0., 0., 1.);
  return;
 }
 // Meter the central field more strongly, while retaining peripheral light.
 // Weight cells here: normalizing each cell separately cancels the weight.
 float sum = 0.0, weights = 0.0;
 for (int y = 0; y < 16; ++y) {
  for (int x = 0; x < 16; ++x) {
   vec2 d = (vec2(x, y) + 0.5) / 16.0 - 0.5;
   float w = 0.2 + 0.8 * exp2(-15.0 * dot(d, d));
   sum += w * texelFetch(srcTex, ivec2(x, y), 0).r;
   weights += w;
  }
 }
 float logLum = sum / weights;
 float lo = max(p.limits.x, 1e-4);
 float hi = max(p.limits.y, lo);
 float target = clamp(log2(max(p.params.w, 1e-4)) - logLum, log2(lo), log2(hi));
 float prev = texelFetch(prevAdaptTex, ivec2(0, 0), 0).r;
 float stops = target;
 if (p.params.y >= 0.5 && !isnan(prev) && !isinf(prev) && prev > 0.0) {
  // Limit large changes in stops/second, then settle exponentially over
  // the final stop. Integrate the crossing within this frame as well.
  float delta = target - log2(clamp(prev, lo, hi));
  float rate = max(delta < 0.0 ? p.limits.z : p.limits.w, 0.05);
  float travel = rate * clamp(p.params.z, 0.0, 0.25);
  float linear = min(max(abs(delta) - 1.0, 0.0), travel);
  float remaining = (abs(delta) - linear) * exp(-(travel - linear));
  stops -= sign(delta) * remaining;
 }
 // post.frag consumes a linear multiplier.
 outLum = vec4(exp2(stops), 0., 0., 1.);
}
