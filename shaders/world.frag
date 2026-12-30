#version 450
layout(location=0) in vec3 pos;
layout(location=1) in vec3 norm;
layout(location=2) in vec3 tint;
layout(location=3) in vec2 uv;
layout(location=4) in vec4 tanWS;
layout(location=0) out vec4 pixel;
struct Point {vec4 position; vec4 intensity;};
layout(set=0,binding=0) uniform Lighting{
 mat4 lightVP;
 vec4 sunDir,sun,sky,ground;
 Point points[16];
} lights;
layout(set=0,binding=1) uniform sampler2DShadow depthMap;
layout(set=0,binding=2) uniform EnvBlock{
 vec4 skyColor;       // w = cloudCoverage
 vec4 zenithColor;    // w = cloudSpeed
 vec4 horizonColor;   // w = cloudScale
 vec4 groundColor;    // w = mountains
 vec4 fogColor;       // w = fogDensity
 vec4 fogParams;      // x = fogStart, y = fogHeight, z = sunSize, w = sunGlow
 vec4 gradeParams;    // x = toneMap, y = contrast, z = saturation, w = gamma
 vec4 balanceParams;  // x = temperature, y = tint, z = skyAmbient, w = time
 vec4 postParams;     // x = vignette, y = grain, z = chromaticAberration, w = sharpen
 vec4 bloomParams;    // x = bloomEnabled, y = threshold, z = intensity, w = scatter
 vec4 lift;           // w = exposure
 vec4 gain;           // w = cameraY
 vec4 viewportUv;     // xy = min uv, zw = max uv
 vec4 sunColor;       // w = strength
 vec4 lensParams;
 vec4 sunScreen;
 vec4 adaptParams;
 vec4 adaptTiming;
 vec4 camBasis0;
 vec4 camBasis1;
 vec4 camBasis2;
 vec4 camDelta;
 mat4 prevVP;
 vec4 groundParams;
 vec4 skyExtra;
 vec4 nebulaColorA;
 vec4 nebulaColorB;
 vec4 auroraColorA;
 vec4 auroraColorB;
 vec4 body2Dir;
 vec4 body2Color;
 vec4 cloudTint;
 vec4 skyOptics;
 vec4 skyFX;
 vec4 skyDetail;
 vec4 mtnColor;
 vec4 gradeExtra;
 vec4 shadowTint;
 vec4 highlightTint;
 vec4 vignetteColor;  // w = emissiveBoost
} env;
layout(set=1,binding=0) uniform sampler2D albedo;
layout(set=1,binding=1) uniform sampler2D metalRough;
layout(set=1,binding=2) uniform sampler2D normalMap;
layout(set=1,binding=3) uniform sampler2D occlusion;
layout(set=1,binding=4) uniform sampler2D emissive;
layout(push_constant) uniform Material{
 layout(offset=64) vec4 baseMetal;
 vec4 emissionRough;
 vec4 controls;
} m;
const float PI=3.14159265;
vec3 normalWS(){
 vec3 n=normalize(norm);
 if(m.controls.x==0)return n;
 vec3 t=tanWS.xyz;
 float signB=tanWS.w;
 if(abs(signB)<.5){
  vec3 dx=dFdx(pos),dy=dFdy(pos);
  vec2 a=dFdx(uv),b=dFdy(uv);
  float det=a.x*b.y-a.y*b.x;
  if(abs(det)<1e-12)return n;
  t=(dx*b.y-dy*a.y)/det;
  signB=sign(dot(cross(n,t),(dy*a.x-dx*b.x)/det));
 }
 t=normalize(t-n*dot(n,t));
 vec3 map=texture(normalMap,uv).xyz*2-1;
 map.xy*=m.controls.x;
 return normalize(mat3(t,cross(n,t)*signB,n)*map);
}
float visibility(){
 if(lights.sunDir.w==0)return 1;
 vec3 p=(lights.lightVP*vec4(pos,1)).xyz;
 p.xy=p.xy*.5+.5;
 if(any(lessThan(p,vec3(0)))||any(greaterThan(p,vec3(1))))return 1;
 vec2 stepSize=1./textureSize(depthMap,0);
 float total=0;
 for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)
  total+=texture(depthMap,vec3(p.xy+vec2(x,y)*stepSize,p.z+.00025));
 return total/9;
}
vec3 brdf(vec3 n,vec3 v,vec3 l,vec3 base,float metal,float rough){
 float nl=max(dot(n,l),0);
 if(nl<=0)return vec3(0);
 vec3 h=normalize(l+v);
 float nv=max(dot(n,v),.001),nh=max(dot(n,h),0),vh=clamp(dot(v,h),0,1);
 float a=rough*rough,a2=a*a;
 float d=nh*nh*(a2-1)+1;
 float D=a2/(PI*d*d);
 float G=.5/(nl*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nl*nl*(1-a2)+a2));
 vec3 f0=mix(vec3(.04),base,metal);
 vec3 F=f0+(1-f0)*pow(1-vh,5);
 return ((1-F)*(1-metal)*base/PI+D*G*F)*nl;
}
void main(){
 vec3 n=normalWS();
 float dist=length(pos);
 vec3 v=normalize(-pos);
 vec3 base=texture(albedo,uv).rgb*m.baseMetal.rgb*tint;
 vec2 mr=texture(metalRough,uv).bg;
 float metal=clamp(mr.x*m.baseMetal.w,0,1);
 float rough=clamp(mr.y*m.emissionRough.w,.05,1);
 float ao=mix(1,texture(occlusion,uv).r,m.controls.y);
 float ambientScale=env.balanceParams.z;
 vec3 light=mix(lights.ground.rgb,lights.sky.rgb,.5+.5*n.y)*ambientScale*base*ao*(1-.8*metal);
 light+=lights.sun.rgb*visibility()*brdf(n,v,lights.sunDir.xyz,base,metal,rough);
 for(int i=0;i<int(lights.sky.w);i++){
  Point p=lights.points[i];
  vec3 delta=p.position.xyz-pos;
  float d2=max(dot(delta,delta),.0001);
  float q=d2/(p.position.w*p.position.w);
  float falloff=max(1-q*q,0);
  light+=brdf(n,v,delta*inversesqrt(d2),base,metal,rough)*p.intensity.rgb*falloff*falloff/d2;
 }
 vec3 hdr=light+texture(emissive,uv).rgb*m.emissionRough.rgb*max(env.vignetteColor.w,0.);
 // Aerial perspective & height fog (matches grid.frag horizon/ground haze)
 if(env.fogColor.w>0.){
  float d=max(dist-env.fogParams.x,0.);
  float worldY=env.gain.w+pos.y;
  float hScale=exp(-max(worldY,0.)/max(env.fogParams.y,1.));
  float fogFactor=clamp(1.-exp(-env.fogColor.w*d*mix(.22,1.,hScale)),0.,1.);
  float sunScatter=pow(max(dot(-v,lights.sunDir.xyz),0.),6.)*env.fogParams.w*.35;
  vec3 fogCol=env.fogColor.rgb+env.sunColor.rgb*sunScatter*min(1.5,env.sunColor.w/4.5);
  hdr=mix(hdr,fogCol,fogFactor);
 }
 // Output linear HDR; exposure, bloom, tone mapping, and grading run in post pass.
 pixel=vec4(max(hdr,vec3(0.)),1);
}
