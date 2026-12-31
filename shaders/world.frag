#version 450
#include "cutout.glsl"
#ifdef OPAQUE_ONLY
layout(early_fragment_tests) in;
#endif
layout(location=0) in vec3 pos;
layout(location=1) in vec3 norm;
layout(location=2) in vec3 tint;
layout(location=3) in vec2 uv;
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
#include "env_block.glsl"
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
float sampleCascade(int c, vec3 pWS, vec3 geomN, bool highQuality){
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
 if(highQuality){
  // Per-pixel IGN-rotated 16-tap Vogel spiral breaks up structured sawtooth combs
  // on oblique/low-angle sunlight while hardware bilinear keeps edges silky soft.
  float ign=fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715))));
  float rot=ign*6.2831853;
  float radius=(c==0)?2.8:2.1;
  float total=0.0;
  const float golden=2.39996323;
  for(int i=0;i<16;i++){
   float fi=(float(i)+0.5)/16.0;
   float r=sqrt(fi)*radius;
   float a=float(i)*golden+rot;
   vec2 off=vec2(cos(a),sin(a))*r*stepSize;
   total+=texture(depthMap,vec4(p.xy+off,float(c),p.z+bias));
  }
  return total/16.0;
 }
 // 4-tap bilinear PCF for distant cascade 2 (fillrate-friendly on GTX 1050)
 const float o=1.0;
 float t=0.0;
 t+=texture(depthMap,vec4(p.xy+vec2(-o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2(-o, o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o, o)*stepSize,float(c),p.z+bias));
 return t*0.25;
}
float visibility(float dist, vec3 geomN){
 if(lights.sunDir.w==0.)return 1.0;
 float maxDist=lights.sunDir.w;
 if(dist>maxDist)return 1.0;
 int count=int(max(lights.cascadeSplits.w,1.0));
 int c=0;
 if(count>1&&dist>lights.cascadeSplits.x)c=1;
 if(count>2&&dist>lights.cascadeSplits.y)c=2;
 float vis=sampleCascade(c,pos,geomN,c<=1);
 // Smooth blend across the last 18% of each cascade transition zone
 if(c+1<count){
  float splitEnd=c==0?lights.cascadeSplits.x:lights.cascadeSplits.y;
  float band=max(splitEnd*0.18,0.8);
  float blend=smoothstep(splitEnd-band,splitEnd,dist);
  if(blend>0.001){
   float nextVis=sampleCascade(c+1,pos,geomN,(c+1)<=1);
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
vec3 brdf(vec3 n,vec3 v,vec3 l,vec3 base,float metal,float rough){
 float nl=max(dot(n,l),0);
 if(nl<=0)return vec3(0);
 vec3 h=safeNormalize(l+v,n);
 float nv=max(dot(n,v),.001),nh=max(dot(n,h),0),vh=clamp(dot(v,h),0,1);
 float a=rough*rough,a2=a*a;
 float d=nh*nh*(a2-1)+1;
 float D=a2/max(PI*d*d,1e-7);
 float G=.5/max(nl*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nl*nl*(1-a2)+a2),1e-6);
 vec3 f0=mix(vec3(.04),base,metal);
 vec3 F=f0+(1-f0)*pow(1-vh,5);
 return ((1-F)*(1-metal)*base/PI+D*G*F)*nl;
}
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness){
 return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}
void main(){
 vec2 tuv=uv*m.uvAlpha.xy+m.uvAlpha.zw;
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
 vec2 detailSlopes;
 float detailBroadX;
 vec3 n=normalWS(tuv,effNormalScale,hasDetail,dP0.x,detailWeight,detailSlopes,detailBroadX);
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
 vec2 mr=texture(metalRough,tuv).bg;
 float metal=clamp(mr.x*matMetal,0,1);
 float rough=clamp(mr.y*matRough,.05,1);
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
 float ao=mix(1,texture(occlusion,tuv).r,m.controls.y);
 float ambientScale=env.balanceParams.z;
 float iblAmt=env.iblParams.x;
 vec3 ambient;
 if(iblAmt>1e-4){
  float nv=clamp(dot(n,v),0.001,1.0);
  vec3 f0=mix(vec3(.04),base,metal);
  vec3 kS=fresnelSchlickRoughness(nv,f0,rough);
  vec3 kD=(vec3(1.0)-kS)*(1.0-metal);
  vec3 irradiance=max(texture(iblIrradiance,n).rgb,vec3(0.0));
  vec3 R=reflect(-v,n);
  vec3 prefiltered=max(textureLod(iblPrefilter,R,rough*4.0).rgb,vec3(0.0));
  vec2 envBRDF=texture(iblBrdfLut,vec2(nv,rough)).rg;
  vec3 spec=prefiltered*(kS*envBRDF.x+envBRDF.y);
  // Scale gently by artist sky/ground ambient luminance so dark rooms stay dark.
  float ambRef=max(dot(lights.sky.rgb+lights.ground.rgb,vec3(0.3333)),0.0)*2.0;
  ambient=(kD*irradiance*base+spec)*ambientScale*iblAmt*ao*clamp(ambRef,0.0,4.0);
 } else {
  ambient=mix(lights.ground.rgb,lights.sky.rgb,.5+.5*n.y)*ambientScale*base*ao*(1-.8*metal);
 }
 float sssAmt=float((m.detail.w>>8u)&255u)/255.0;
 vec3 geomN=safeNormalize(norm,vec3(0.,1.,0.));
 if(!gl_FrontFacing)geomN=-geomN;
 // Non-translucent back faces have zero direct BRDF.
 float sunVis=1.0;
 if(sssAmt>0.004 || dot(n,lights.sunDir.xyz)>0.)
  sunVis=visibility(dist,geomN);
 vec3 direct=lights.sun.rgb*sunVis*brdf(n,v,lights.sunDir.xyz,base,metal,rough);
 if(sssAmt>0.004 && metal<0.99){
  float ndlRaw=dot(n,lights.sunDir.xyz);
  float scatterBand=exp(-pow((ndlRaw+0.08)*3.0,2.0));
  float wrapSun=clamp((ndlRaw+0.35)/1.35,0.0,1.0)*max(0.0,1.0-max(ndlRaw,0.0)*1.3);
  float backLit=pow(clamp(dot(v,-lights.sunDir.xyz),0.0,1.0),3.5)*0.16;
  vec3 sssTint=vec3(1.0,0.62,0.46);
  float sssWeight=sssAmt*(1.0-metal)*ao;
  direct+=lights.sun.rgb*base*sssTint*(scatterBand*0.10*mix(0.35,1.0,sunVis)+wrapSun*0.07*sunVis+backLit*mix(0.25,1.0,sunVis))*sssWeight;
  // Subtle warm lift so shadowed skin isn't dead grey without looking sunburned.
  ambient+=ambient*vec3(0.05,0.02,0.01)*sssWeight;
 }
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
  direct+=lVis*brdf(n,v,lDir,base,metal,rough)*p.colorType.rgb*falloff*falloff/d2;
 }
 direct+=texture(emissive,tuv).rgb*matEmission*max(env.vignetteColor.w,0.);
 vec3 hdr=ambient+direct;
 float outAlpha=alpha;
 if(!isBlend){
  float ambL=dot(ambient,vec3(0.2126,0.7152,0.0722));
  float totL=dot(hdr,vec3(0.2126,0.7152,0.0722));
  outAlpha=totL>1e-5?clamp(ambL/totL,0.0,1.0):0.0;
 }
 // Aerial perspective & height fog (matches grid.frag horizon/ground haze)
 if(env.fogColor.w>0.){
  float d=max(dist-env.fogParams.x,0.);
  float worldY=env.gain.w+pos.y;
  float hScale=exp(-max(worldY,0.)/max(env.fogParams.y,1.));
  float fogFactor=clamp(1.-exp(-env.fogColor.w*d*mix(.22,1.,hScale)),0.,1.);
  float sunScatter=pow(max(dot(-v,lights.sunDir.xyz),0.),6.)*env.fogParams.w*.35;
  vec3 fogCol=env.fogColor.rgb+env.sunColor.rgb*sunScatter*min(1.5,env.sunColor.w/4.5);
  hdr=mix(hdr,fogCol,fogFactor);
  if(!isBlend)outAlpha*=(1.0-fogFactor);
 }
 // Output linear HDR; exposure, bloom, tone mapping, and grading run in post pass.
 pixel=vec4(max(hdr,vec3(0.)),outAlpha);
}
