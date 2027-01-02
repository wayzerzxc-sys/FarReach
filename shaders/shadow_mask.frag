#version 450
#include "cutout.glsl"
layout(location=3) in vec4 uv;
layout(set=1,binding=0) uniform sampler2D albedo;
layout(push_constant) uniform Material{
 layout(offset=64) uvec4 pbr;
 uvec4 detail;
 vec4 controls; // z = alphaCutoff (>=0 discard), w = opacity
 vec4 uvAlpha;  // xy = uvScale, zw = uvOffset
} m;
void main(){
 if(m.controls.z>=0.0){
  vec2 uv0=uv.xy*m.uvAlpha.xy+m.uvAlpha.zw;
 vec2 uv1=uv.zw*m.uvAlpha.xy+m.uvAlpha.zw;
 vec2 tuv=(m.detail.w & 2u)!=0u ? uv1 : uv0;
  float alpha=sampleCutout(albedo,tuv).a*m.controls.w;
  if(alpha<m.controls.z)discard;
 }
}
