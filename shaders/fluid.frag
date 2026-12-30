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

#include "fluid_light.glsl"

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

  pixel = shadeFilm(screenUv);
}
