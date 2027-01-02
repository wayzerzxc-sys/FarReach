#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 pixel;
layout(set=0,binding=0) uniform sampler2D hdrTex;
layout(set=0,binding=3) uniform sampler2D depthTex;
#include "env_block.glsl"

void main() {
 pixel = vec4(0.);
 vec2 sun = env.sunScreen.xy;
 vec2 edge = min(sun, 1.0 - sun);
 float amount = env.skyDetail.w * smoothstep(-0.35, 0.15, min(edge.x,edge.y));
 // Preserve crepuscular rays in broken clouds, but dim them under solid overcast.
 float overcast = smoothstep(0.72, 0.95, clamp(env.skyColor.w, 0.0, 1.0));
 amount *= mix(1.0, smoothstep(0.02, 0.22, env.cloudOrigin.z), overcast);
 if (amount <= 1e-4 || env.sunScreen.z < 0.5) return;

 // Interleave 16 evenly spaced phases across neighboring quarter-res pixels.
 // 24 taps with the 2x2 bilinear filter in post.frag preserves smooth rays at ~2.7x lower cost.
 const int count = 24;
 ivec2 p = ivec2(gl_FragCoord.xy);
 float phase = (float((p.x * 5 + p.y * 12) & 15) + 0.5) / 16.;
 float decay = pow(clamp(env.mtnColor.w, 0.80, 0.99), 16. / float(count));
 float weight = pow(decay, phase);
 vec3 sum = vec3(0.);
 for (int i=0; i<count; ++i) {
  float t = (float(i) + phase) * (0.92 / float(count));
  vec2 q = mix(uv, sun, t);
  if (any(lessThan(q, vec2(0.))) || any(greaterThan(q, vec2(1.)))) break;
  vec2 st = mix(env.viewportUv.xy, env.viewportUv.zw, q);
  if (textureLod(depthTex, st, 0.).r <= 1e-5) {
   vec3 sky = max(textureLod(hdrTex, st, 0.).rgb, vec3(0.));
   float lum = dot(sky, vec3(.2126,.7152,.0722));
   // Limit isolated HDR highlights so a second sun cannot stamp bright discs.
   sum += sky * (smoothstep(.55, 1.8, lum) * weight / (1. + lum * .35));
  }
  weight *= decay;
 }
 pixel = vec4(sum * (amount * .72 / float(count)), 1.);
}
