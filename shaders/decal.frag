#version 450
layout(location=0) out vec4 pixel;
struct GpuLight {
 vec4 posRange;
 vec4 colorType;
 vec4 spotDirInner;
 vec4 shadowOuter;
};
layout(set=0,binding=0) uniform Lighting {
 mat4 cascadeVP[3];
 vec4 cascadeSplits;
 vec4 sunDir, sun, sky, ground;
 GpuLight points[16];
 mat4 spotVP[4];
 mat4 pointShadowVP[12];
} lights;
#include "env_block.glsl"
#include "clouds.glsl"
layout(set=1,binding=0) uniform sampler2D decalAlbedo;
layout(set=1,binding=1) uniform sampler2D decalNormal;
layout(set=1,binding=2) uniform sampler2D sceneDepth;
layout(push_constant) uniform DecalPush {
 mat4 mvp;
 mat4 invModel;
 vec4 colorOp; // rgb = tint, w = opacity
 vec4 params;  // x = roughness, y = normalStrength, z = fadeDistance, w = nearPlane
} pc;
void main(){
 vec2 screenUv = gl_FragCoord.xy / vec2(textureSize(sceneDepth, 0));
 vec2 vpMin = env.viewportUv.xy;
 vec2 vpMax = env.viewportUv.zw;
 if(any(lessThan(screenUv, vpMin)) || any(greaterThan(screenUv, vpMax))) discard;
 float d = texture(sceneDepth, screenUv).r;
 if(d <= 1e-6) discard; // Sky pixel
 vec2 vpSpan = max(vpMax - vpMin, vec2(1e-5));
 vec2 vpUv = (screenUv - vpMin) / vpSpan;
 vec2 ndc = vpUv * 2.0 - 1.0;
 // Camera-relative world position reconstructed from Reverse-Z depth (persp or ortho)
 vec3 posWS;
 if(env.camBasis1.w > 0.5){
  float z = pc.params.w + (1.0 - d) * max(env.camBasis2.w, 1.0);
  posWS = env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz * z;
 }else{
  float z = pc.params.w / d;
  posWS = (env.camBasis0.xyz * ndc.x + env.camBasis1.xyz * ndc.y + env.camBasis2.xyz) * z;
 }
 vec3 local = (pc.invModel * vec4(posWS, 1.0)).xyz;
 if(any(greaterThan(abs(local), vec3(0.5)))) discard;

 vec2 duv = local.xy + 0.5;
 vec4 tex = texture(decalAlbedo, duv);
 float alpha = tex.a * pc.colorOp.w;
 if(alpha <= 0.004) discard;

 // Soft box Z-edge fade so decals do not slice sharply on curved surfaces.
 float zFade = 1.0 - smoothstep(0.35, 0.5, abs(local.z));
 float dist = length(posWS);
 float dFade = pc.params.z > 0.0 ? (1.0 - smoothstep(pc.params.z * 0.75, pc.params.z, dist)) : 1.0;
 alpha *= zFade * dFade;
 if(alpha <= 0.004) discard;

 // Estimate surface normal from world-space derivatives for forward-lit decal shading.
 vec3 dx = dFdx(posWS);
 vec3 dy = dFdy(posWS);
 vec3 n = cross(dx, dy);
 float nLen2 = dot(n, n);
 n = nLen2 > 1e-10 ? n * inversesqrt(nLen2) : vec3(0.0, 1.0, 0.0);
 if(dot(n, -posWS) < 0.0) n = -n;

 if(pc.params.y > 0.001){
  vec2 nxy = texture(decalNormal, duv).rg * 2.0 - 1.0;
  float nz = sqrt(max(1.0 - dot(nxy, nxy), 0.0));
  vec3 nm = vec3(nxy * pc.params.y, nz);
  vec3 up = abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
  vec3 t = normalize(cross(up, n));
  vec3 b = cross(n, t);
  n = normalize(t * nm.x + b * nm.y + n * max(nm.z, 0.1));
 }

 vec3 base = tex.rgb * pc.colorOp.rgb;
 float ambScale = env.balanceParams.z;
 float ambMask = step(1e-4, dot(lights.sky.rgb + lights.ground.rgb, vec3(1.0)));
 vec3 ambLight = mix(lights.ground.rgb, lights.sky.rgb, 0.5 + 0.5 * n.y)
               + env.cloudTint.rgb * (env.cloudOrigin.w * (0.55 + 0.45 * n.y) * ambMask);
 vec3 lit = ambLight * ambScale * base;
 vec3 sunDir = normalize(lights.sunDir.xyz);
 float cloudTrans = cloudSunTransmittance(posWS, sunDir);
 float nl = max(dot(n, sunDir), 0.0);
 lit += lights.sun.rgb * cloudTrans * base * (nl / 3.14159265);
 pixel = vec4(max(lit, vec3(0.0)), clamp(alpha, 0.0, 1.0));
}
