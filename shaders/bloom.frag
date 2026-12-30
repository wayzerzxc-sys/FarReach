#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform sampler2D srcTex;
layout(push_constant) uniform BloomPush{
 vec4 params;  // x = texelX, y = texelY, z = threshold/scatter, w = mode (0=prefilter, 1=down, 2=up)
 vec4 uvClamp; // xy = minUV, zw = maxUV
} b;
vec3 sampleClamped(vec2 p){
 return max(texture(srcTex, clamp(p, b.uvClamp.xy, b.uvClamp.zw)).rgb, vec3(0.));
}
float luma(vec3 c){ return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float karisWeight(vec3 c){ return 1.0 / (1.0 + luma(c)); }
vec3 prefilter(vec3 c, float threshold){
 float brightness = max(c.r, max(c.g, c.b));
 float knee = threshold * 0.5 + 1e-4;
 float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
 soft = soft * soft / (4.0 * knee);
 float contrib = max(soft, brightness - threshold) / max(brightness, 1e-4);
 return c * max(contrib, 0.0);
}
void main(){
 vec2 d = b.params.xy;
 int mode = int(b.params.w + 0.5);
 if (mode == 2) {
  // 9-tap tent upsample (additive blended into destination mip)
  vec3 sum = sampleClamped(uv + vec2(-d.x, -d.y)) * 1.0
           + sampleClamped(uv + vec2( 0.0, -d.y)) * 2.0
           + sampleClamped(uv + vec2( d.x, -d.y)) * 1.0
           + sampleClamped(uv + vec2(-d.x,  0.0)) * 2.0
           + sampleClamped(uv)                    * 4.0
           + sampleClamped(uv + vec2( d.x,  0.0)) * 2.0
           + sampleClamped(uv + vec2(-d.x,  d.y)) * 1.0
           + sampleClamped(uv + vec2( 0.0,  d.y)) * 2.0
           + sampleClamped(uv + vec2( d.x,  d.y)) * 1.0;
  color = vec4(sum * (1.0 / 16.0) * b.params.z, 1.0);
  return;
 }
 // 13-tap box downsample (CoD:AW style)
 vec3 a = sampleClamped(uv + vec2(-2*d.x,  2*d.y));
 vec3 e = sampleClamped(uv + vec2( 0.0,    2*d.y));
 vec3 c = sampleClamped(uv + vec2( 2*d.x,  2*d.y));
 vec3 f = sampleClamped(uv + vec2(-2*d.x,  0.0));
 vec3 g = sampleClamped(uv);
 vec3 h = sampleClamped(uv + vec2( 2*d.x,  0.0));
 vec3 i = sampleClamped(uv + vec2(-2*d.x, -2*d.y));
 vec3 j = sampleClamped(uv + vec2( 0.0,   -2*d.y));
 vec3 k = sampleClamped(uv + vec2( 2*d.x, -2*d.y));
 vec3 l = sampleClamped(uv + vec2(-d.x,  d.y));
 vec3 m = sampleClamped(uv + vec2( d.x,  d.y));
 vec3 n = sampleClamped(uv + vec2(-d.x, -d.y));
 vec3 o = sampleClamped(uv + vec2( d.x, -d.y));
 if (mode == 0) {
  vec3 g0 = (a + e + f + g) * 0.25;
  vec3 g1 = (e + c + g + h) * 0.25;
  vec3 g2 = (f + g + i + j) * 0.25;
  vec3 g3 = (g + h + j + k) * 0.25;
  vec3 g4 = (l + m + n + o) * 0.25;
  float w0 = karisWeight(g0), w1 = karisWeight(g1), w2 = karisWeight(g2),
        w3 = karisWeight(g3), w4 = karisWeight(g4);
  vec3 result = (g0*w0 + g1*w1 + g2*w2 + g3*w3 + g4*w4) / (w0 + w1 + w2 + w3 + w4);
  color = vec4(prefilter(result, b.params.z), 1.0);
 } else {
  vec3 result = g * 0.125
              + (a + c + i + k) * 0.03125
              + (e + f + h + j) * 0.0625
              + (l + m + n + o) * 0.125;
  color = vec4(result, 1.0);
 }
}
