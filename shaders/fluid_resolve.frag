#version 450
#include "fluid_light.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 pixel;
layout(set=1,binding=3) uniform sampler2D front;
layout(set=1,binding=4) uniform sampler2D massMap;

void main() {
  ivec2 p = ivec2(gl_FragCoord.xy);
  float depth = texelFetch(front, p, 0).r;
  if (depth <= 0.0) discard;
  vec4 mass = texelFetch(massMap, p, 0);
  if (mass.a < 1e-5) discard;
  vec2 size = vec2(textureSize(front, 0));
  vec2 lo = env.viewportUv.xy;
  vec2 hi = env.viewportUv.zw;
  // EnvBlock stores inclusive texel centers, including in editor subviews.
  vec2 span = (hi - lo) * size + 1.0;
  vec3 bx = env.camBasis0.xyz, by = env.camBasis1.xyz;
  vec3 ray = env.camBasis2.xyz + bx * (2.0 * uv.x - 1.0) + by * (2.0 * uv.y - 1.0);
  float nearZ = env.camBasis0.w;
  float z = nearZ / depth;
  float footprint = max(2.0 * z * length(by) / span.y, 0.00001);
  float sigma = clamp(4.0 * footprint, 0.008, 0.085);

  // Local weighted plane fit in image space. Bilateral range weights
  // separate overlapping surfaces, even when their silhouettes intersect.
  vec3 sum = vec3(0);
  vec3 cov = vec3(0);
  vec2 crossZ = vec2(0);
  float weight = 0.0;
  ivec2 minP = ivec2(floor(lo * size));
  ivec2 maxP = ivec2(floor(hi * size));
  for (int j=-3; j<=3; ++j) {
    for (int i=-3; i<=3; ++i) {
      vec2 d = vec2(i,j);
      if (dot(d,d) > 10.0) continue;
      float sampleDepth = texelFetch(front, clamp(p + ivec2(i,j), minP, maxP), 0).r;
      if (sampleDepth <= 0.0) continue;
      float dz = nearZ / sampleDepth - z;
      float w = exp2(-0.2 * dot(d,d) - 0.9 * dz * dz / (sigma*sigma));
      sum += w * vec3(d,dz);
      cov += w * vec3(d.x*d.x, d.y*d.y, d.x*d.y);
      crossZ += w * d * dz;
      weight += w;
    }
  }
  vec3 mean = sum / max(weight, 0.001);
  cov -= sum.xyx * mean.xyy;
  crossZ -= sum.xy * mean.z;
  cov.xy += vec2(0.005);
  vec2 slope = (cov.yx * crossZ - cov.z * crossZ.yx) /
               max(cov.x * cov.y - cov.z * cov.z, 1e-6);
  float smoothZ = max(nearZ, z + mean.z - dot(slope, mean.xy));
  vec3 dx = bx * (2.0 * smoothZ / span.x) + ray * slope.x;
  vec3 dy = by * (2.0 * smoothZ / span.y) + ray * slope.y;
  vec3 V = -normalize(ray);
  vec3 N = normalize(cross(dx,dy));
  if (dot(N,V) < 0.0) N = -N;
  vec3 pos = ray * smoothZ;
  gl_FragDepth = depth;

  vec3 pigment = clamp(mass.rgb / mass.a, 0.0, 1.0);
  float optical = 0.17 * (1.0 - exp(-mass.a * 6.0));
  vec2 screen = gl_FragCoord.xy / size;
  vec2 bend = vec2(dot(N,normalize(bx)),dot(N,normalize(by)));
  vec2 offset = -bend * (0.25 * optical / smoothZ) / vec2(length(bx),length(by));
  vec2 refrUv = clamp(screen + offset * (hi-lo), lo, hi);
  if (textureLod(sceneDepth,refrUv,0).r > depth) refrUv = screen;
  vec3 background = textureLod(opaqueColor,refrUv,0).rgb;
  vec3 L = safeNormalize(lights.sunDir.xyz, vec3(0,1,0));
  vec3 H = safeNormalize(L + V, N);
  float vis = visibility(pos);
  float nv = clamp(dot(N,V), 0.001, 1.0);
  float nl = max(dot(N,L),0.0);
  // Account for both interfaces on a thin curved sheet.
  float interfaceF = 0.021 + 0.979 * pow(1.0 - nv, 5.0);
  float f = 2.0 * interfaceF / (1.0 + interfaceF);
  vec3 R = reflect(-V,N);
  vec3 sky = mix(env.horizonColor.rgb,env.skyColor.rgb,clamp(R.y,0.0,1.0));
  vec3 reflection = max(textureLod(iblPrefilter,R,0.3).rgb * env.iblParams.x,
                        mix(env.groundColor.rgb,sky,smoothstep(-0.12,0.12,R.y)) * 0.65);
  reflection = filmReflection(pos,R,reflection);
  float spec = ggxLobe(nv,nl,max(dot(N,H),0.0),max(dot(V,H),0.0),0.155,0.021);
  // Use the dye chroma as an absorption coefficient, so a clear
  // near-white liquid remains transmissive even in a thick column.
  vec3 sigmaRGB = 1.2 + (1.0 - pigment) * 34.0;
  vec3 trans = exp(-sigmaRGB * optical);
  // Scattered light follows the pigment hue. Scaling each channel by
  // its absorption instead would suppress red in a saturated amber jet.
  float back = pow(max(dot(-V,L),0.0),3.0);
  vec3 scatter = pow(pigment,vec3(1.35)) * (lights.sky.rgb * 0.54 +
                 lights.sun.rgb * vis * (0.065 + 0.10 * nl + 0.12 * back));
  float chroma = max(pigment.r, max(pigment.g, pigment.b)) -
                 min(pigment.r, min(pigment.g, pigment.b));
  vec3 body = scatter * (1.0 - exp(-(1.2 + 19.0 * chroma) * optical)) + background * trans;
  float sheen = ggxLobe(nv,nl,max(dot(N,H),0.0),max(dot(V,H),0.0),0.32,0.021);
  vec3 color = mix(body,reflection,f) + lights.sun.rgb * vis * min(spec + 0.42 * sheen,5.0);
  float fog = 1.0 - exp(-max(length(pos) - env.fogParams.x,0.0) * max(env.fogColor.w,0.0));
  float coverage = smoothstep(0.0,clamp(footprint * 0.55,0.0007,0.009),mass.a);
  pixel = vec4(mix(color,env.fogColor.rgb,fog),coverage);
}
