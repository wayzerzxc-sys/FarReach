#version 450
#include "cutout.glsl"
#ifdef OPAQUE_ONLY
layout(early_fragment_tests) in;
#endif
layout(location=0) in vec3 pos;
layout(location=1) in vec3 norm;
layout(location=2) in vec3 tint;
layout(location=3) in vec4 uv;
layout(location=4) in vec4 tanWS;
layout(location=0) out vec4 pixel;
struct GpuLight {
 vec4 posRange;     // xyz = camera-relative pos, w = range
 vec4 colorType;    // rgb = intensity, w = type (0 = Point, 1 = Spot)
 vec4 spotDirInner; // xyz = normalized world dir, w = innerConeCos
 vec4 shadowOuter;  // x = shadowIdx (-1 none), y = outerConeCos, z = castShadows, w = 0
};
layout(set=0,binding=0) uniform Lighting{
 mat4 cascadeVP[3];
 vec4 cascadeSplits; // xyz = split distances (m), w = cascadeCount
 vec4 sunDir,sun,sky,ground;
 GpuLight points[16];
 mat4 spotVP[4];
 mat4 pointShadowVP[12];
} lights;
layout(set=0,binding=1) uniform sampler2DArrayShadow depthMap;
layout(set=0,binding=4) uniform sampler2DArrayShadow spotShadowMap;
layout(set=0,binding=5) uniform sampler2DArrayShadow pointShadowMap;
layout(set=0,binding=6) uniform samplerCube iblIrradiance;
layout(set=0,binding=7) uniform samplerCube iblPrefilter;
layout(set=0,binding=8) uniform sampler2D iblBrdfLut;
layout(set=0,binding=10) uniform sampler3D probeVolumeTex;
layout(set=0,binding=11) uniform sampler2D probeDepthTex;
#include "env_block.glsl"
#include "clouds.glsl"
layout(set=1,binding=0) uniform sampler2D albedo;
layout(set=1,binding=1) uniform sampler2D metalRough;
layout(set=1,binding=2) uniform sampler2D normalMap;
layout(set=1,binding=3) uniform sampler2D occlusion;
layout(set=1,binding=4) uniform sampler2D emissive;
layout(set=1,binding=5) uniform sampler2D detailNormal;
layout(push_constant) uniform Material{
 layout(offset=64) uvec4 pbr; // x=half2(base.rg), y=half2(base.b,metal), z=half2(emis.rg), w=half2(emis.b,rough)
 uvec4 detail;  // x=half2(tiling,strength), y=half2(fadeDist,baseAtten), z=half2(microRough,microAlbedo), w=flags (bit0=hasDetailNormal)
 vec4 controls; // x = normalScale, y = occlusionStrength, z = alphaCutoff (<0 no discard), w = opacity
 vec4 uvAlpha;  // xy = uvScale, zw = uvOffset
} m;
const float PI=3.14159265;
vec3 safeNormalize(vec3 v, vec3 fallback){
 float len2=dot(v,v);
 return len2>1e-12 ? v*inversesqrt(len2) : fallback;
}
vec3 normalWS(vec2 tuv, float effNormalScale, bool hasDetail, float detailTiling,
              float detailWeight, out vec2 outSlopes, out float outBroadX){
 outSlopes=vec2(0.0);
 outBroadX=0.0;
 vec3 n=safeNormalize(norm,vec3(0.,1.,0.));
 if(!gl_FrontFacing)n=-n;
 bool hasBase=(effNormalScale!=0.0);
 if(!hasBase && !hasDetail)return n;
 vec3 t=tanWS.xyz;
 float signB=tanWS.w;
 if(abs(signB)<.5){
  vec3 dx=dFdx(pos),dy=dFdy(pos);
  vec2 a=dFdx(tuv),b=dFdy(tuv);
  float det=a.x*b.y-a.y*b.x;
  if(abs(det)<1e-12)return n;
  t=(dx*b.y-dy*a.y)/det;
  signB=sign(dot(cross(n,t),(dy*a.x-dx*b.x)/det));
 }
 t=safeNormalize(t-n*dot(n,t),vec3(1.,0.,0.));
 vec3 map=vec3(0.,0.,1.);
 if(hasBase){
  vec2 nxy=texture(normalMap,tuv).rg*2.0-1.0;
  float nz=sqrt(max(1.0-dot(nxy,nxy),0.0));
  map=vec3(nxy*effNormalScale,nz);
  map=safeNormalize(map,vec3(0.,0.,1.));
 }
 if(hasDetail && detailWeight>0.001){
  vec2 duv=tuv*detailTiling;
  // Second rotated octave breaks up repeating micro-tiling up close.
  vec2 fine=texture(detailNormal,duv).rg*2.0-1.0;
  vec2 broadUV=vec2(-duv.y,duv.x)*0.367+vec2(0.37,0.19);
  vec2 broad=texture(detailNormal,broadUV).rg*2.0-1.0;
  vec2 slopes=fine+vec2(broad.y,-broad.x)*0.32;
  outSlopes=slopes;
  outBroadX=broad.x;
  vec3 dN=safeNormalize(vec3(slopes*detailWeight,1.0),vec3(0.,0.,1.));
  // Reoriented Normal Mapping (RNM) with NaN / zero-vector guard
  vec3 rnmT=map+vec3(0.,0.,1.);
  vec3 rnmU=dN*vec3(-1.,-1.,1.);
  float denom=max(rnmT.z,1e-4);
  map=safeNormalize(rnmT*(dot(rnmT,rnmU)/denom)-rnmU,map);
 }
 return safeNormalize(mat3(t,cross(n,t)*signB,n)*map,n);
}
float sampleCascade(int c, vec3 pWS, vec3 geomN, bool highQuality, float pcfSpread){
 float ndl=max(dot(geomN,lights.sunDir.xyz),0.0);
 vec2 stepSize=1.0/vec2(textureSize(depthMap,0).xy);
 // Slight normal-offset bias reduces grazing acne without detaching contact shadows.
 float cascadeScale=(c==0)?0.008:((c==1)?0.020:0.050);
 vec3 biasedPos=pWS+geomN*(cascadeScale*(1.0-ndl*0.8));
 vec4 clip=lights.cascadeVP[c]*vec4(biasedPos,1.0);
 vec3 p=clip.xyz/max(clip.w,1e-6);
 p.xy=p.xy*.5+.5;
 if(any(lessThan(p,vec3(0.)))||any(greaterThan(p,vec3(1.))))return 1.0;
 float slopeBias=(1.0-ndl)*0.00040;
 float bias=0.00020+0.00016*float(c)+slopeBias;
 bias*=cascadeBiasScale(lights.cascadeVP[c],lights.sunDir);
 if(highQuality){
  // Per-pixel IGN-rotated 16-tap Vogel spiral breaks up structured sawtooth combs
  // on oblique/low-angle sunlight while hardware bilinear keeps edges silky soft.
  float ign=fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715))));
  float rot=ign*6.2831853;
  float radius=((c==0)?2.8:2.1)*pcfSpread;
  // Rotate the unit Vogel disk once. Probe the center and outer ring
  // first, then complete the original 16 taps on any hint of shadow.
  const vec2 disk[16]=vec2[](
   vec2( 0.17677670, 0.00000000), vec2( 0.68464216, 0.25003022),
   vec2(-0.71225609, 0.29400896), vec2( 0.34335450,-0.73372862),
   vec2( 0.25373024, 0.80893199), vec2(-0.76474589,-0.44318588),
   vec2( 0.89713398,-0.19723239), vec2(-0.54750691, 0.77877223),
   vec2(-0.12648677,-0.97608970), vec2(-0.22577219, 0.20682582),
   vec2( 0.03455805,-0.39377118), vec2( 0.28457122, 0.37117276),
   vec2(-0.52222319,-0.09237393), vec2( 0.49469539,-0.31468471),
   vec2(-0.16546593, 0.61552500), vec2(-0.31556147,-0.60759440));
  vec2 axis=vec2(cos(rot),sin(rot))*radius;
  mat2 basis=mat2(axis,vec2(-axis.y,axis.x));
  // Constant indices avoid spilling the disk to local memory on Pascal.
  #define PCF(i) texture(depthMap,vec4(p.xy+(basis*disk[i])*stepSize,float(c),p.z+bias))
  float total=PCF(0)+PCF(1)+PCF(2)+PCF(3)+PCF(4)+PCF(5)+PCF(6)+PCF(7)+PCF(8);
  if(total==9.0)return 1.0;
  total+=PCF(9)+PCF(10)+PCF(11)+PCF(12)+PCF(13)+PCF(14)+PCF(15);
  #undef PCF
  return total/16.0;
 }
 // 4-tap bilinear PCF for distant cascade 2 (fillrate-friendly on GTX 1050)
 float o=1.0*pcfSpread;
 float t=0.0;
 t+=texture(depthMap,vec4(p.xy+vec2(-o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2(-o, o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o, o)*stepSize,float(c),p.z+bias));
 return t*0.25;
}
float visibility(float dist, vec3 geomN, float pcfSpread){
 if(lights.sunDir.w==0.)return 1.0;
 float maxDist=lights.sunDir.w;
 if(dist>maxDist)return 1.0;
 int count=int(max(lights.cascadeSplits.w,1.0));
 int c=0;
 if(count>1&&dist>lights.cascadeSplits.x)c=1;
 if(count>2&&dist>lights.cascadeSplits.y)c=2;
 float vis=sampleCascade(c,pos,geomN,c<=1,pcfSpread);
 // Smooth blend across the last 18% of each cascade transition zone
 if(c+1<count){
  float splitEnd=c==0?lights.cascadeSplits.x:lights.cascadeSplits.y;
  float band=max(splitEnd*0.18,0.8);
  float blend=smoothstep(splitEnd-band,splitEnd,dist);
  if(blend>0.001){
   float nextVis=sampleCascade(c+1,pos,geomN,(c+1)<=1,pcfSpread);
   vis=mix(vis,nextVis,blend);
  }
 }
 float fade=smoothstep(maxDist*0.82,maxDist,dist);
 return mix(vis,1.0,fade);
}
float sampleSpotShadow(int idx, vec3 pWS){
 if(idx<0||idx>=4)return 1.0;
 vec4 clip=lights.spotVP[idx]*vec4(pWS,1.0);
 if(clip.w<=1e-5)return 1.0;
 vec3 p=clip.xyz/clip.w;
 p.xy=p.xy*.5+.5;
 if(any(lessThan(p,vec3(0.)))||any(greaterThan(p,vec3(1.))))return 1.0;
 vec2 stepSize=1.0/vec2(textureSize(spotShadowMap,0).xy);
 float bias=0.0005;
 const float o=0.85;
 float t=0.0;
 t+=texture(spotShadowMap,vec4(p.xy+vec2(-o,-o)*stepSize,float(idx),p.z+bias));
 t+=texture(spotShadowMap,vec4(p.xy+vec2( o,-o)*stepSize,float(idx),p.z+bias));
 t+=texture(spotShadowMap,vec4(p.xy+vec2(-o, o)*stepSize,float(idx),p.z+bias));
 t+=texture(spotShadowMap,vec4(p.xy+vec2( o, o)*stepSize,float(idx),p.z+bias));
 return t*0.25;
}
float samplePointShadow(int slot, vec3 fromLight){
 if(slot<0||slot>=2)return 1.0;
 vec3 a=abs(fromLight);
 int face=0;
 if(a.x>=a.y&&a.x>=a.z)face=fromLight.x>=0.0?0:1;
 else if(a.y>=a.z)face=fromLight.y>=0.0?2:3;
 else face=fromLight.z>=0.0?4:5;
 int layer=slot*6+face;
 vec4 clip=lights.pointShadowVP[layer]*vec4(pos,1.0);
 if(clip.w<=1e-5)return 1.0;
 vec3 p=clip.xyz/clip.w;
 p.xy=p.xy*.5+.5;
 if(any(lessThan(p,vec3(0.)))||any(greaterThan(p,vec3(1.))))return 1.0;
 return texture(pointShadowMap,vec4(p.xy,float(layer),p.z+0.0012));
}
#ifndef NO_SKIN
float skinHash(vec2 p){
 vec3 q=fract(p.xyx*vec3(.1031,.1030,.0973));
 q+=dot(q,q.yzx+33.33);
 return fract((q.x+q.y)*q.z);
}
float skinNoise(vec2 p){
 vec2 i=floor(p),f=fract(p);
 f=f*f*(3.-2.*f);
 return mix(mix(skinHash(i),skinHash(i+vec2(1.,0.)),f.x),
            mix(skinHash(i+vec2(0.,1.)),skinHash(i+vec2(1.,1.)),f.x),f.y);
}
float skinFbm(vec2 p){
 float v=0.55*skinNoise(p);
 v+=0.30*skinNoise(p*2.13+vec2(11.7,5.3));
 v+=0.15*skinNoise(p*4.41+vec2(-3.1,8.9));
 return v;
}
#endif
float ggxD(float nh, float rough){
 float a=rough*rough,a2=a*a;
 float d=nh*nh*(a2-1.0)+1.0;
 return a2/max(PI*d*d,1e-7);
}
float ggxG(float nl, float nv, float rough){
 float a=rough*rough,a2=a*a;
 return 0.5/max(nl*sqrt(nv*nv*(1.0-a2)+a2)+nv*sqrt(nl*nl*(1.0-a2)+a2),1e-6);
}
vec3 brdf(vec3 n,vec3 v,vec3 l,vec3 base,float metal,float rough){
 float nl=max(dot(n,l),0);
 if(nl<=0)return vec3(0);
 vec3 h=safeNormalize(l+v,n);
 float nv=max(dot(n,v),.001),nh=max(dot(n,h),0),vh=clamp(dot(v,h),0,1);
 float D=ggxD(nh,rough);
 float G=ggxG(nl,nv,rough);
 vec3 f0=mix(vec3(.04),base,metal);
 vec3 F=f0+(1-f0)*pow(1-vh,5);
 return ((1-F)*(1-metal)*base/PI+D*G*F)*nl;
}
#ifndef NO_SKIN
// Physically grounded epidermal skin BRDF with smooth warm terminator roll-off.
vec3 brdfSkin(vec3 n,vec3 geomN,vec3 v,vec3 l,vec3 base,float rough,float sssAmt,float sunVis){
 vec3 sssN=safeNormalize(mix(n,geomN,0.68),geomN);
 float nl=max(dot(n,l),0.0);
 float ndlS=dot(sssN,l);
 float sss=clamp(sssAmt,0.0,1.0);
 // Smooth Lambertian base blended with gentle RGB-separated dermal wrap strictly
 // around the terminator (no artificial purple shift or glowing cast-shadow ring).
 float diffLit=max(ndlS,0.0);
 vec3 wrap=vec3(0.20,0.085,0.032)*sss;
 vec3 diffWrap=clamp((ndlS+wrap)/(1.0+wrap),0.0,1.0);
 float termBand=exp(-pow((ndlS-0.04)/0.26,2.0));
 vec3 dermal=mix(vec3(diffLit),diffWrap,0.45)
            +termBand*vec3(0.11,0.032,0.012)*sss*smoothstep(-0.35,0.15,ndlS);
 // Subtle per-channel shadow-edge transmission (red bleeds slightly further than blue
 // across real penumbra edges without adding energy in deep shadow or lit areas).
 float visC=clamp(sunVis,0.0,1.0);
 vec3 visRGB=visC>1e-5 ? pow(vec3(visC),mix(vec3(1.0),vec3(0.84,1.0,1.14),sss*0.65)) : vec3(0.0);
 vec3 diffTerm=dermal*visRGB;
 // Skin epidermis IOR ~1.39 => F0 ~0.028 (avoids plastic grey sheen of 0.04).
 const vec3 f0=vec3(0.028);
 vec3 spec=vec3(0.0);
 if(nl>0.0){
  vec3 h=safeNormalize(l+v,n);
  float nv=max(dot(n,v),0.001),nh=max(dot(n,h),0.0),vh=clamp(dot(v,h),0.0,1.0);
  vec3 F=f0+(1.0-f0)*pow(1.0-vh,5.0);
  float rBroad=clamp(rough*1.16,0.34,1.0);
  float rOil=clamp(rough*0.72,0.32,0.72);
  float specLobe=0.90*ggxD(nh,rBroad)*ggxG(nl,nv,rBroad)
                +0.10*ggxD(nh,rOil)*ggxG(nl,nv,rOil);
  spec=specLobe*F*nl*sunVis;
 }
 // Energy conservation: attenuate diffuse softly by grazing specular reflection.
 float nvDiff=max(dot(n,v),0.001);
 vec3 Fenv=f0+(1.0-f0)*pow(1.0-nvDiff,5.0);
 return (1.0-Fenv)*base/PI*diffTerm+spec;
}
#endif
vec2 octEncode(vec3 d){
 float s=abs(d.x)+abs(d.y)+abs(d.z);
 vec2 p=(s>1e-6)?(d.xy/s):vec2(0.0);
 if(d.z<0.0){
  vec2 sp=vec2(p.x>=0.0?1.0:-1.0,p.y>=0.0?1.0:-1.0);
  p=(1.0-abs(p.yx))*sp;
 }
 return p*0.5+0.5;
}
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness){
 return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}
void main(){
 vec2 uv0=uv.xy*m.uvAlpha.xy+m.uvAlpha.zw;
 vec2 uv1=uv.zw*m.uvAlpha.xy+m.uvAlpha.zw;
 vec2 tuv=(m.detail.w & 2u)!=0u ? uv1 : uv0;
#ifdef OPAQUE_ONLY
 vec4 alb=texture(albedo,tuv);
 const float alpha=1.;
 const bool isBlend=false;
#else
 vec4 alb=m.controls.z>=0.0 ? sampleCutout(albedo,tuv) : texture(albedo,tuv);
 float alpha=clamp(alb.a*m.controls.w,0.,1.);
 bool isBlend=(m.controls.z<-1.5);
 // Preserve HDR alpha for ambient occlusion. Use sample coverage, not
 // alpha blending, for depth-tested strand and foliage edges.
 gl_SampleMask[0] = -1;
#endif
 float dist=length(pos);
 vec2 dP0=unpackHalf2x16(m.detail.x); // x = detailTiling, y = detailStrength
 vec2 dP1=unpackHalf2x16(m.detail.y); // x = detailFadeDistance, y = detailNormalAttenuation
 vec2 dP2=unpackHalf2x16(m.detail.z); // x = detailRoughness, y = detailAlbedo
 bool hasDetailTex=(m.detail.w&1u)!=0u;
 bool hasDetail=hasDetailTex&&(dP0.y>0.001);
 float detailClose=1.0;
 if(hasDetail&&dP1.x>0.0){
  float fadeStart=dP1.x*(0.35/2.1);
  detailClose=1.0-smoothstep(fadeStart,dP1.x,dist);
 }
 float effNormalScale=m.controls.x;
 if(hasDetail&&dP1.y>0.001){
  effNormalScale*=mix(1.0,0.44,clamp(dP1.y,0.0,1.0)*(1.0-detailClose));
 }
 float detailWeight=hasDetail?dP0.y*detailClose:0.0;
#ifndef NO_SKIN
 float sssAmt=float((m.detail.w>>8u)&255u)/255.0;
 float skinMask=smoothstep(0.02,0.22,sssAmt);
 // Break up uniform procedural pore/bump noise on skin with low-frequency organic variation.
 float skinMacro=0.5;
 if(skinMask>0.01){
  skinMacro=skinFbm(tuv*6.5+vec2(1.7,3.1));
  float microMod=mix(0.55,1.18,skinMacro);
  detailWeight*=mix(1.0,microMod,skinMask);
 }
#endif
 vec2 detailSlopes;
 float detailBroadX;
 vec3 n=normalWS((m.detail.w & 8u)!=0u ? uv1 : uv0,effNormalScale,hasDetail,dP0.x,detailWeight,detailSlopes,detailBroadX);
 vec3 nx=dFdx(n), ny=dFdy(n);
#ifndef OPAQUE_ONLY
 if(m.controls.z>=0.0){
  float cutoff=m.controls.z;
  if(env.aoParams.y>0.5 && cutoff>0.0 && cutoff<1.0){
   float width=min(fwidth(alpha),2.0*min(cutoff,1.0-cutoff));
   float coverage=width>0.001 ? clamp((alpha-cutoff)/width+0.5,0.,1.)
                             : step(cutoff,alpha);
   int count=int(coverage*4.0+0.5);
   if(count==0)discard;
   // Opposite corners for half coverage with standard Vulkan 4x locations.
   const int masks[5]=int[](0,1,9,11,15);
   gl_SampleMask[0]=masks[count];
  }else if(alpha<cutoff)discard;
 }
#endif
 vec2 p0=unpackHalf2x16(m.pbr.x);
 vec2 p1=unpackHalf2x16(m.pbr.y);
 vec2 p2=unpackHalf2x16(m.pbr.z);
 vec2 p3=unpackHalf2x16(m.pbr.w);
 vec3 baseColor=vec3(p0,p1.x);
 float matMetal=p1.y;
 vec3 matEmission=vec3(p2,p3.x);
 float matRough=p3.y;
 vec3 v=safeNormalize(-pos,vec3(0.,0.,1.));
 vec3 base=alb.rgb*baseColor*tint;
 vec2 mr=(m.detail.w & (1u<<16u))!=0u
  ? texture(metalRough,(m.detail.w & 4u)!=0u ? uv1 : uv0).bg
  : vec2(1.0);
 float metal=clamp(mr.x*matMetal,0,1);
 float rough=clamp(mr.y*matRough,.05,1);
#ifndef NO_SKIN
 skinMask=smoothstep(0.02,0.22,sssAmt)*(1.0-metal);
 if(skinMask>0.01){
  // Subtle mottled pigmentation (warm/cool capillary variation) & natural sheen breakup.
  float tintNoise=skinFbm(tuv*11.5+vec2(7.3,-2.9))-0.5;
  vec3 skinToneVar=mix(vec3(1.0),vec3(1.0+tintNoise*0.055,1.0+tintNoise*0.015,1.0-tintNoise*0.032),skinMask);
  base=max(base*skinToneVar,vec3(0.));
  rough=clamp(rough+(skinMacro-0.5)*0.07*skinMask,0.26,1.0);
 }
#endif
 if(hasDetail&&detailWeight>0.001){
  if(dP2.x>0.001){
   float roughDelta=detailClose*dP2.x*min(0.05,dot(detailSlopes,detailSlopes)*0.27);
   rough=clamp(rough+roughDelta,.05,1.);
  }
  if(dP2.y>0.001){
   base*=max(vec3(0.),vec3(1.)+(detailClose*dP2.y)*detailBroadX*vec3(0.018,0.032,0.037));
  }
 }
 // Widen subpixel specular lobes on rapidly changing normals.
 float variance=min(0.12,0.08*(dot(nx,nx)+dot(ny,ny)));
 rough=sqrt(sqrt(min(1.,rough*rough*rough*rough+variance)));
 float ao=(m.detail.w & (1u<<17u))!=0u
  ? mix(1,texture(occlusion,(m.detail.w & 16u)!=0u ? uv1 : uv0).r,m.controls.y)
  : 1.0;
 vec3 geomN=safeNormalize(norm,vec3(0.,1.,0.));
 if(!gl_FrontFacing)geomN=-geomN;
 float skyVis=1.0;
 vec3 giBounce=vec3(0.0);
 if(env.probeCenter.w>0.5){
  vec3 minCorner=env.probeCenter.xyz;
  vec3 cellSize=env.probeCellSize.xyz;
  float minCellStep=min(cellSize.x,min(cellSize.y,cellSize.z));
  // Small physical surface bias avoids jumping across thin walls or out of doorways.
  vec3 samplePos=pos+geomN*min(0.12,minCellStep*0.08)+v*0.04;
  vec3 puv=(samplePos-minCorner)*env.probeInvSize.xyz;
  vec3 fadeMargin=clamp(cellSize*env.probeInvSize.xyz*0.5,vec3(1e-4),vec3(0.49));
  vec3 edgeLo=smoothstep(vec3(0.0),fadeMargin,puv);
  vec3 edgeHi=smoothstep(vec3(0.0),fadeMargin,vec3(1.0)-puv);
  float insideWeight=edgeLo.x*edgeLo.y*edgeLo.z*edgeHi.x*edgeHi.y*edgeHi.z;
  if(insideWeight>0.001){
   ivec3 dims=max(ivec3(env.probeDims.xyz+vec3(0.5)),ivec3(1));
   bool hasDepth=env.probeDims.w>0.5;
   int octRes=max(int(env.probeCellSize.w+0.5),1);
   vec3 gridF=clamp(puv*vec3(dims)-0.5,vec3(0.0),max(vec3(dims-1),vec3(0.0)));
   ivec3 baseIdx=ivec3(floor(gridF));
   vec3 alpha=gridF-vec3(baseIdx);

   vec4 sumVal=vec4(0.0);
   float sumW=0.0;
   float chebSumW=0.0;

   for(int i=0;i<8;++i){
    ivec3 offset=ivec3(i&1,(i>>1)&1,(i>>2)&1);
    ivec3 pIdx=min(baseIdx+offset,dims-1);
    vec3 probePosW=minCorner+(vec3(pIdx)+0.5)*cellSize;
    vec3 toProbe=probePosW-samplePos;
    float distToProbe=length(toProbe);
    vec3 dirToProbe=distToProbe>1e-5?(toProbe/distToProbe):geomN;

    float chebW=1.0;
    if(hasDepth){
     vec2 octUv=octEncode(-dirToProbe);
     // Hardware bilinear filtering across the 1-px octahedral gutter border (Majercik 2019).
     int tilePitch=octRes+2;
     vec2 tileLocal=vec2(1.0)+clamp(octUv,0.0,1.0)*float(octRes);
     vec2 atlasCoord=vec2(float(pIdx.x*tilePitch),
                          float((pIdx.y+pIdx.z*dims.y)*tilePitch))+tileLocal;
     vec2 atlasUv=atlasCoord/vec2(textureSize(probeDepthTex,0));
     vec2 moments=textureLod(probeDepthTex,atlasUv,0.0).rg;
     if(moments.x<0.0){
      continue; // Invalid probe embedded inside solid geometry.
     }
     if(distToProbe>moments.x){
      // Cap variance so bilinear filtering between a wall texel and an open-sky
      // texel (Jensen's inequality: mix(d^2) >> mix(d)^2) cannot blind Chebyshev.
      float variance=clamp(moments.y-moments.x*moments.x,0.02,0.08);
      float md=distToProbe-moments.x;
      float p=variance/(variance+md*md);
      chebW=clamp(p*p*p,0.0,1.0);
      const float crush=0.2;
      if(chebW<crush)
       chebW*=(chebW*chebW)/(crush*crush);
      // Zero out solidly-occluded probes so sumVal/sumW cannot renormalize
      // a 1e-4 exterior leak up to full daylight inside tight wall/ceiling corners.
      chebW*=smoothstep(0.02,0.12,chebW);
     }
    }

    if(chebW<=0.0)
     continue;
    vec4 pData=texelFetch(probeVolumeTex,pIdx,0);
    vec3 tri=mix(vec3(1.0)-alpha,alpha,vec3(offset));
    float wTri=tri.x*tri.y*tri.z;
    // Track visibility-only trilinear weight so open-air points just above a
    // probe never darken, while cells occluded from all 8 corners fade to 0.
    chebSumW+=wTri*chebW;
    // Smooth backface / normal wrap weight (Majercik 2019).
    float wrapN=(dot(dirToProbe,geomN)+1.0)*0.5;
    float wNorm=wrapN*wrapN+0.001;
    float w=wTri*wNorm*chebW;
    if(w>1e-5){
     sumVal+=pData*w;
     sumW+=w;
    }
   }

   // Never fall back to occluded exterior probes: fade smoothly to dark based
   // strictly on Chebyshev visibility (chebSumW -> 0).
   float visGate=smoothstep(0.0,0.06,chebSumW);
   vec4 pSample=(sumW>1e-5)?(sumVal/sumW)*visGate:vec4(0.0);
   skyVis=mix(1.0,clamp(pSample.a,0.0,1.0),insideWeight);
   giBounce=max(pSample.rgb,vec3(0.0))*insideWeight*env.probeInvSize.w;
  }
 }
 float ambientScale=env.balanceParams.z;
 float iblAmt=env.iblParams.x;
 vec3 ambient;
#ifdef NO_SKIN
 vec3 baseF0=mix(vec3(.04),base,metal);
#else
 vec3 baseF0=mix(mix(vec3(.04),base,metal),vec3(0.028),skinMask);
#endif
 if(iblAmt>1e-4){
  float nv=clamp(dot(n,v),0.001,1.0);
  vec3 kS=fresnelSchlickRoughness(nv,baseF0,rough);
  vec3 kD=(vec3(1.0)-kS)*(1.0-metal);
  vec3 irradiance=max(texture(iblIrradiance,n).rgb,vec3(0.0))*skyVis;
  vec3 R=reflect(-v,n);
  vec3 prefiltered=max(textureLod(iblPrefilter,R,rough*4.0).rgb,vec3(0.0));
  vec2 envBRDF=texture(iblBrdfLut,vec2(nv,rough)).rg;
  // Physical specular occlusion (Lagarde) prevents glowing crevices/underarms/groin.
  float specOcc=clamp(pow(nv+ao,exp2(-16.0*rough-1.0))-1.0+ao,0.0,1.0)*skyVis;
  vec3 spec=prefiltered*(kS*envBRDF.x+envBRDF.y)*specOcc;
  // Scale gently by artist sky/ground ambient luminance so dark rooms stay dark.
  float ambRef=max(dot(lights.sky.rgb+lights.ground.rgb,vec3(0.3333)),0.0)*2.0;
  ambient=(kD*irradiance*base+spec)*ambientScale*iblAmt*ao*clamp(ambRef,0.0,4.0);
  ambient+=kD*giBounce*base*ao;
 } else {
  float ambMask=step(1e-4,dot(lights.sky.rgb+lights.ground.rgb,vec3(1.0)));
  vec3 hemiAmb=mix(lights.ground.rgb,lights.sky.rgb,.5+.5*n.y)
              +env.cloudTint.rgb*(env.cloudOrigin.w*(0.55+0.45*n.y)*ambMask);
  ambient=hemiAmb*ambientScale*skyVis*base*ao*(1-.8*metal);
  ambient+=giBounce*base*ao*(1-.8*metal);
 }
 // World-space cloud shadow transmittance & haze penumbra softening.
 float cloudTrans=cloudSunTransmittance(pos,lights.sunDir.xyz);
 float pcfSpread=mix(1.0,1.75,max(smoothstep(0.35,0.85,clamp(env.skyColor.w,0.0,1.0))*0.75,1.0-cloudTrans));
 vec3 sunLight=lights.sun.rgb*cloudTrans;
 // Non-translucent back faces have zero direct BRDF.
 float sunVis=0.0;
#ifdef NO_SKIN
 if(cloudTrans>0.001 && dot(n,lights.sunDir.xyz)>0.)
  sunVis=visibility(dist,geomN,pcfSpread);
 vec3 direct=sunLight*sunVis*brdf(n,v,lights.sunDir.xyz,base,metal,rough);
#else
 if(cloudTrans>0.001 && (sssAmt>0.004 || dot(n,lights.sunDir.xyz)>0.))
  sunVis=visibility(dist,geomN,pcfSpread);
 vec3 direct;
 if(skinMask>0.01){
  vec3 sBrdf=brdfSkin(n,geomN,v,lights.sunDir.xyz,base,rough,sssAmt,sunVis);
  vec3 pBrdf=sunVis*brdf(n,v,lights.sunDir.xyz,base,metal,rough);
  direct=sunLight*mix(pBrdf,sBrdf,skinMask);
  // Forward translucency restricted to thin backlit silhouettes (ears, fingers, edge contours),
  // plus subtle vellus hair (peach fuzz) grazing sheen.
  float nvG=clamp(dot(geomN,v),0.0,1.0);
  float ndlG=dot(geomN,lights.sunDir.xyz);
  float thinEdge=pow(1.0-nvG,3.0);
  float backFace=smoothstep(0.25,-0.35,ndlG);
  float backLit=pow(clamp(dot(v,-lights.sunDir.xyz),0.0,1.0),4.0);
  float fuzz=pow(1.0-nvG,4.2);
  float sunBack=0.22+0.78*pow(clamp(dot(v,-lights.sunDir.xyz)*0.5+0.5,0.0,1.0),2.2);
  float sunSide=smoothstep(-0.42,0.52,ndlG+0.38);
  vec3 sunNorm=lights.sun.rgb/max(length(lights.sun.rgb),1e-4);
  vec3 fuzzTint=mix(vec3(0.96,0.90,0.84),sunNorm*1.25,0.38);
  direct+=sunLight*base*vec3(1.0,0.32,0.16)*(backLit*backFace*thinEdge*0.22*sunVis)*sssAmt*ao*skinMask;
  direct+=sunLight*fuzzTint*fuzz*sunBack*sunSide*0.055*sunVis*ao*skinMask;
  // Tiny soft sky scatter on grazing peach fuzz so silhouettes don't look like sharp cutouts.
  ambient+=mix(lights.sky.rgb,lights.ground.rgb,0.35)*vec3(1.0,0.96,0.92)*fuzz*0.045*ao*skinMask*ambientScale*skyVis;
  // Gentle warm shadow tint without waxy uniform lift.
  ambient+=ambient*vec3(0.025,0.008,0.003)*sssAmt*skinMask;
 } else {
  direct=sunLight*sunVis*brdf(n,v,lights.sunDir.xyz,base,metal,rough);
 }
#endif
 for(int i=0;i<int(lights.sky.w);i++){
  GpuLight p=lights.points[i];
  vec3 delta=p.posRange.xyz-pos;
  float d2=max(dot(delta,delta),.0001);
  float q=d2/max(p.posRange.w*p.posRange.w,1e-4);
  float falloff=max(1.-q*q,0.);
  if(falloff<=0.)continue;
  vec3 lDir=delta*inversesqrt(d2);
  float lVis=1.0;
  int lType=int(p.colorType.w+0.5);
  int shIdx=int(p.shadowOuter.x+0.1);
  if(lType==1){
   float cosTheta=dot(-lDir,p.spotDirInner.xyz);
   float spot=clamp((cosTheta-p.shadowOuter.y)/max(p.spotDirInner.w-p.shadowOuter.y,1e-4),0.0,1.0);
   if(spot<=0.)continue;
   falloff*=spot;
   if(shIdx>=0)lVis=sampleSpotShadow(shIdx,pos);
  } else if(shIdx>=0){
   lVis=samplePointShadow(shIdx,-delta);
  }
#ifdef NO_SKIN
  direct+=lVis*brdf(n,v,lDir,base,metal,rough)*p.colorType.rgb*falloff*falloff/d2;
#else
  if(skinMask>0.01){
   vec3 pSkin=brdfSkin(n,geomN,v,lDir,base,rough,sssAmt,lVis);
   vec3 pStd=lVis*brdf(n,v,lDir,base,metal,rough);
   direct+=mix(pStd,pSkin,skinMask)*p.colorType.rgb*falloff*falloff/d2;
  } else {
   direct+=lVis*brdf(n,v,lDir,base,metal,rough)*p.colorType.rgb*falloff*falloff/d2;
  }
#endif
 }
 if(any(greaterThan(matEmission,vec3(0.0)))){
  vec3 emisTex=(m.detail.w & (1u<<18u))!=0u
   ? texture(emissive,(m.detail.w & 32u)!=0u ? uv1 : uv0).rgb
   : vec3(1.0);
  direct+=emisTex*matEmission*max(env.vignetteColor.w,0.);
 }
 vec3 hdr=ambient+direct;
 float outAlpha=alpha;
 if(!isBlend){
  float ambL=dot(ambient,vec3(0.2126,0.7152,0.0722));
  float totL=dot(hdr,vec3(0.2126,0.7152,0.0722));
  outAlpha=totL>1e-5?clamp(ambL/totL,0.0,1.0):0.0;
 }
 // Aerial perspective & height fog (matches grid.frag horizon/ground haze)
 if(env.fogColor.w>0.){
  float d=fogPathLength(dist);
  float worldY=env.gain.w+pos.y;
  float hScale=exp(-max(worldY,0.)/max(env.fogParams.y,1.));
  float fogFactor=clamp(1.-exp(-env.fogColor.w*d*mix(.22,1.,hScale)),0.,1.);
  // Attenuate outdoor fog inside enclosed rooms using geometric sky visibility.
  fogFactor*=mix(0.15,1.0,skyVis);
  float sunScatter=pow(max(dot(-v,lights.sunDir.xyz),0.),6.)*env.fogParams.w*.35*env.cloudOrigin.z;
  vec3 fogCol=env.fogColor.rgb+env.sunColor.rgb*sunScatter*min(1.5,env.sunColor.w/4.5);
  fogCol*=mix(0.25,1.0,skyVis);
  hdr=mix(hdr,fogCol,fogFactor);
  if(!isBlend)outAlpha*=(1.0-fogFactor);
 }
 // Output linear HDR; exposure, bloom, tone mapping, and grading run in post pass.
 pixel=vec4(max(hdr,vec3(0.)),outAlpha);
}
