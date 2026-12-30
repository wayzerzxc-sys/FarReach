#version 450
#include "cutout.glsl"
layout(location=3) in vec2 uv;
layout(set=1,binding=0) uniform sampler2D albedo;
layout(push_constant) uniform Material{
 layout(offset=64) vec4 baseMetal;
 vec4 emissionRough;
 vec4 controls; // z = alphaCutoff (>=0 discard), w = opacity
 vec4 uvAlpha;  // xy = uvScale, zw = uvOffset
} m;
void main(){
 if(m.controls.z>=0.0){
  vec2 tuv=uv*m.uvAlpha.xy+m.uvAlpha.zw;
  float alpha=sampleCutout(albedo,tuv).a*m.controls.w;
  if(alpha<m.controls.z)discard;
 }
}
