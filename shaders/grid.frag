#version 450
layout(location=0) in vec3 ray;
layout(location=1) flat in vec4 origin;
layout(location=2) flat in vec3 sunVector;
layout(location=0) out vec4 color;
struct GpuLight {
 vec4 posRange;
 vec4 colorType;
 vec4 spotDirInner;
 vec4 shadowOuter;
};
layout(set=0,binding=0) uniform Lighting{
 mat4 cascadeVP[3];
 vec4 cascadeSplits;
 vec4 sunDir,sun,sky,ground;
 GpuLight points[16];
 mat4 spotVP[4];
 mat4 pointShadowVP[12];
} lights;
layout(set=0,binding=1) uniform sampler2DArrayShadow depthMap;
#include "env_block.glsl"
const float PI = 3.14159265;
float sampleFloorCascade(int c, vec3 pWS, bool highQuality){
 vec4 clip=lights.cascadeVP[c]*vec4(pWS,1.0);
 vec3 p=clip.xyz/max(clip.w,1e-6);
 p.xy=p.xy*.5+.5;
 if(any(lessThan(p,vec3(0.)))||any(greaterThan(p,vec3(1.))))return 1.0;
 vec2 stepSize=1.0/vec2(textureSize(depthMap,0).xy);
 float bias=0.00022+0.00018*float(c);
 if(highQuality){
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
 const float o=1.0;
 float t=0.0;
 t+=texture(depthMap,vec4(p.xy+vec2(-o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o,-o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2(-o, o)*stepSize,float(c),p.z+bias));
 t+=texture(depthMap,vec4(p.xy+vec2( o, o)*stepSize,float(c),p.z+bias));
 return t*0.25;
}
float floorShadow(vec3 hitPos, float dist){
 float maxDist=lights.sunDir.w;
 if(maxDist<=0.||dist>maxDist)return 1.0;
 int count=int(max(lights.cascadeSplits.w,1.0));
 int c=0;
 if(count>1&&dist>lights.cascadeSplits.x)c=1;
 if(count>2&&dist>lights.cascadeSplits.y)c=2;
 float vis=sampleFloorCascade(c,hitPos,c<=1);
 if(c+1<count){
  float splitEnd=c==0?lights.cascadeSplits.x:lights.cascadeSplits.y;
  float band=max(splitEnd*0.18,0.8);
  float blend=smoothstep(splitEnd-band,splitEnd,dist);
  if(blend>0.001)
   vis=mix(vis,sampleFloorCascade(c+1,hitPos,(c+1)<=1),blend);
 }
 return mix(vis,1.0,smoothstep(maxDist*0.80,maxDist,dist));
}
float gridLine(vec2 coord, float thickness){
 vec2 width = max(fwidth(coord), vec2(1e-5));
 vec2 d = abs(fract(coord - .5) - .5) / width;
 float line = 1. - smoothstep(thickness - .15, thickness + .85, min(d.x, d.y));
 float fade = 1. - smoothstep(.18, .48, max(width.x, width.y));
 return line * fade;
}
float hash(vec2 p) {
 vec3 q = fract(p.xyx * vec3(.1031, .1030, .0973));
 q += dot(q, q.yzx + 33.33);
 return fract((q.x + q.y) * q.z);
}
vec3 hash33(vec3 p3) {
 p3 = fract(p3 * vec3(.1031, .1030, .0973));
 p3 += dot(p3, p3.yxz + 33.33);
 return fract((p3.xxy + p3.yxx) * p3.zyx);
}
float noise(vec2 p) {
 vec2 i = floor(p), f = fract(p);
 f = f * f * (3. - 2. * f);
 return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x),
            mix(hash(i + vec2(0, 1)), hash(i + 1.), f.x), f.y);
}
float fbm(vec2 p, int octaves) {
 mat2 rot = mat2(1.69, 1.22, -1.22, 1.69);
 float n = 0., w = .51;
 for (int i = 0; i < octaves; ++i) {
  n += w * noise(p);
  p = rot * p + 7.61;
  w *= .5;
 }
 return n;
}
vec3 starLayer(vec3 v, float scale, float density, float starSize, float twinkleAmt, float time) {
 vec3 gp = v * scale;
 vec3 cell = floor(gp);
 vec3 f = fract(gp) - .5;
 vec3 rnd = hash33(cell);
 float thresh = mix(1.0, .68, clamp(density, 0., 1.));
 if (rnd.x < thresh) return vec3(0.);
 vec3 offset = (rnd - .5) * .56;
 float d = length(f - offset);
 float rad = .14 * clamp(starSize, .3, 3.0);
 float core = smoothstep(rad, rad * .06, d);
 float tw = mix(1.0, .62 + .38 * sin(time * (1.2 + rnd.y * 3.8) + rnd.z * 42.0), clamp(twinkleAmt, 0., 2.) * .5);
 float mag = smoothstep(thresh, 1.0, rnd.x);
 vec3 starCol = mix(vec3(.68, .84, 1.0), vec3(1.0, .80, .58), rnd.z);
 return starCol * core * core * mag * tw;
}
vec3 sampleMilkyWay(vec3 v) {
 float mw = env.skyOptics.w;
 if (mw <= .001 || v.y <= .01) return vec3(0.);
 // Tilted galactic plane
 vec3 gv = normalize(vec3(v.x * .86 - v.y * .51, v.x * .51 + v.y * .86, v.z));
 float band = exp(-pow(gv.y * 4.2, 2.0));
 vec2 uv = vec2(atan(gv.z, gv.x) * 2.4, gv.y * 6.0);
 float glow = fbm(uv * 1.4, 4);
 float dust = smoothstep(.38, .72, fbm(uv * 2.8 + vec2(3.7, 1.9), 4));
 vec3 galacticCol = mix(vec3(.32, .42, .68), vec3(.95, .86, .74), smoothstep(.42, .85, glow));
 return galacticCol * band * (.28 + .72 * glow) * (1. - dust * .72) * mw * smoothstep(.01, .20, v.y) * .85;
}
vec3 sampleShootingStars(vec3 v, float time) {
 float amt = env.skyFX.y;
 if (amt <= .001 || v.y <= .04) return vec3(0.);
 vec3 acc = vec3(0.);
 for (int i = 0; i < 4; ++i) {
  float fi = float(i);
  float period = 3.2 + fi * 1.9;
  float phase = floor(time / period + fi * .37);
  float lt = fract(time / period + fi * .37);
  if (lt > .26) continue;
  float u = lt / .26;
  vec3 r = hash33(vec3(phase, fi * 13.7, 4.1));
  vec3 startDir = normalize(vec3((r.x - .5) * 1.7, .16 + r.y * .55, -1.0 + (r.z - .5) * .6));
  vec3 vel = normalize(vec3(.55 - r.z * 1.1, -.22 - r.y * .25, .12)) * .58;
  vec3 head = normalize(startDir + vel * u);
  vec3 tail = normalize(startDir + vel * max(u - .18, 0.));
  vec3 seg = head - tail;
  float segLen2 = max(dot(seg, seg), 1e-6);
  float proj = clamp(dot(v - tail, seg) / segLen2, 0., 1.);
  float d = length(v - (tail + seg * proj));
  float fade = sin(u * PI) * pow(proj, 2.3);
  acc += mix(vec3(.58, .82, 1.0), vec3(1.0, .96, .88), proj) * exp(-d * 340.0) * fade * 3.8;
 }
 return acc * amt;
}
// Smooth continuous volumetric Aurora Borealis (zero slicing, zero stipple!)
vec3 sampleAurora(vec3 v, float time, bool highQuality) {
 float intensity = env.nebulaColorA.w;
 if (intensity <= .001 || v.y <= .015) return vec3(0.);
 float speed = env.nebulaColorB.w;
 float heightScale = max(env.auroraColorA.w, .25);
 float fold = max(env.skyDetail.z, .2);
 float t = time * speed;
 float hMask = smoothstep(.015, .14, v.y) * smoothstep(.96, .35, v.y);
 if (hMask <= .001) return vec3(0.);
 // Project onto two curved vertical aurora bands with zero discrete slice noise
 vec2 p = v.xz / (v.y + .18);
 int oct = highQuality ? 3 : 2;
 float w1 = fbm(p * .45 + vec2(t * .14, -t * .06), oct);
 float w2 = fbm(p * .85 - vec2(t * .09, t * .11) + w1 * 1.1, oct);
 // Two graceful sweeping arcs across the sky dome
 float y1 = .20 * heightScale + .10 * sin(p.x * .9 * fold + w1 * 3.8 + t * .18);
 float y2 = .30 * heightScale + .13 * cos(p.x * .7 * fold - w2 * 3.4 - t * .14 + 1.9);
 // Vertical ray streaks stretched upward from each glowing lower edge
 float d1 = v.y - y1;
 float d2 = v.y - y2;
 float up1 = smoothstep(-.018, .020, d1) * exp(-max(d1, 0.) * (5.2 / heightScale));
 float up2 = smoothstep(-.022, .026, d2) * exp(-max(d2, 0.) * (4.4 / heightScale));
 float base1 = exp(-pow(d1 * 28.0, 2.0));
 float base2 = exp(-pow(d2 * 24.0, 2.0)) * .75;
 float rays1 = .40 + .60 * pow(max(sin(p.x * 14.0 * fold + w1 * 9.0 + t * .5), 0.), 2.2);
 float rays2 = .45 + .55 * pow(max(sin(p.x * 11.0 * fold - w2 * 8.0 - t * .38 + 1.3), 0.), 2.0);
 float fine1 = .72 + .28 * fbm(vec2(p.x * 9.5 + t * .2, p.y * 1.4), 2);
 // Horizontal ribbon break-up so deep night sky + stars shine between arcs
 float span1 = smoothstep(.22, .72, fbm(vec2(p.x * .6 + t * .05, 1.3), 2));
 float span2 = smoothstep(.28, .76, fbm(vec2(p.x * .5 - t * .04, 5.7), 2));
 vec3 col1 = mix(env.auroraColorA.rgb, env.auroraColorB.rgb, clamp(d1 / (.32 * heightScale), 0., 1.));
 vec3 col2 = mix(env.auroraColorA.rgb * .85, env.auroraColorB.rgb * 1.1, clamp(d2 / (.36 * heightScale), 0., 1.));
 vec3 a1 = col1 * (base1 * 1.65 + up1 * rays1 * fine1 * 1.15) * span1;
 vec3 a2 = col2 * (base2 * 1.25 + up2 * rays2 * fine1 * .90) * span2;
 return (a1 + a2) * (intensity * hMask * .92);
}
vec3 sampleBody2(vec3 v, vec3 sun) {
 float bSize = env.auroraColorB.w;
 if (bSize <= .001) return vec3(0.);
 vec3 bDir = normalize(env.body2Dir.xyz);
 float bGlow = max(env.body2Dir.w, 0.);
 float bCrater = clamp(env.body2Color.w, 0., 1.);
 float bRing = clamp(env.cloudTint.w, 0., 1.);
 vec3 bCol = env.body2Color.rgb;
 vec3 result = vec3(0.);
 float cosAng = dot(v, bDir);
 float radius = .045 * bSize;
 vec3 upRef = abs(bDir.y) > .95 ? vec3(0., 0., 1.) : vec3(0., 1., 0.);
 vec3 bRight = normalize(cross(upRef, bDir));
 vec3 bUp = cross(bDir, bRight);
 vec2 local = vec2(dot(v, bRight), dot(v, bUp)) / max(cosAng, .05);
 float dist = length(local);
 float ringMask = 0.;
 vec3 ringCol = vec3(0.);
 bool ringInFront = false;
 if (bRing > .001 && cosAng > .1 && dist < radius * 3.1) {
  vec2 rp = vec2(local.x * .92 - local.y * .39, (local.x * .39 + local.y * .92) * 3.4);
  float rd = length(rp);
  float band = smoothstep(radius * 1.28, radius * 1.42, rd) * (1. - smoothstep(radius * 2.55, radius * 2.85, rd));
  float striation = .62 + .38 * sin(rd / max(radius, .001) * 24.0) * cos(rd / max(radius, .001) * 11.0);
  ringMask = band * striation * bRing * .72;
  ringCol = mix(bCol * .7, vec3(1.0, .94, .86), .45) * (.55 + .45 * max(dot(bDir, sun), 0.));
  ringInFront = (local.x * .39 + local.y * .92) < 0.;
 }
 if (bGlow > .001) {
  float r = length(v - bDir);
  result += bCol * bGlow * (.28 * exp(-r * 6.5 / max(bSize * .6, .4)) + .75 * exp(-r * 22.0 / max(bSize * .5, .4)));
 }
 if (ringMask > .001 && !ringInFront)
  result = mix(result, ringCol, ringMask);
 if (cosAng > 0. && dist < radius * 1.08) {
  float edge = 1. - smoothstep(radius * .94, radius * 1.03, dist);
  if (bCrater <= .02) {
   result = mix(result, bCol * (3.6 + 2.2 * bGlow), edge);
  } else {
   float rNorm = clamp(dist / max(radius, 1e-4), 0., 1.);
   float z = sqrt(max(1. - rNorm * rNorm, 0.));
   vec3 surfN = normalize(bRight * (local.x / max(radius, 1e-4))
                        + bUp * (local.y / max(radius, 1e-4))
                        - bDir * z);
   float lat = local.y / max(radius, 1e-4);
   float lon = local.x / max(radius, 1e-4);
   float detail = fbm(vec2(lon * 2.8, lat * 4.5), 4);
   float bands = .5 + .5 * sin(lat * 11.0 + detail * 2.8);
   vec3 tex = mix(bCol * .58, bCol * 1.18, mix(bands, detail, bCrater * .6));
   float lit = max(dot(surfN, normalize(sun + bDir * .12)), 0.);
   float limb = pow(1. - z, 3.0);
   vec3 shaded = tex * (mix(.04, 1.35, lit)) + bCol * limb * (.22 + .5 * bGlow);
   result = mix(result, shaded, edge);
  }
 }
 if (ringMask > .001 && ringInFront)
  result = mix(result, ringCol, ringMask);
 return result;
}
vec3 sampleSky(vec3 v, vec3 sun, float light, bool withMountains, bool withSunDisc) {
 float r = length(v - sun);
 float sunSize = max(env.fogParams.z, .1);
 float sunGlow = max(env.fogParams.w, 0.);
 float hSharp = max(env.skyOptics.x, .2);
 float warmth = light * exp(-2.2 * r) * (.45 + .55 * min(sunGlow, 2.));
 vec3 sunTint = env.sunColor.rgb;
 vec3 horizon = mix(env.horizonColor.rgb, env.horizonColor.rgb * .55 + sunTint * .62, clamp(warmth, 0., 1.));
 float h = max(0., v.y);
 vec3 sky = mix(horizon, env.skyColor.rgb, 1. - exp(-7.0 * hSharp * h));
 sky = mix(sky, env.zenithColor.rgb, smoothstep(.26, .98, h));
 // Dynamic sky lightning flash (0 = off)
 float flash = pow(max(sin(env.balanceParams.w * 1.73) * sin(env.balanceParams.w * 5.31) * sin(env.balanceParams.w * 11.7), 0.), 14.0) * env.skyFX.x;
 sky += vec3(.55, .72, 1.0) * flash * .45;
 // Milky Way dust band
 sky += sampleMilkyWay(v);
 // Cosmic nebula / volcanic glow ribbons
 float nebInt = env.skyExtra.z;
 if (nebInt > .001 && h > .005) {
  float tilt = v.x * .62 + v.y * .78;
  float band = exp(-pow((v.y - .35 - v.x * .25) * 3.0, 2.0));
  vec2 nuv = v.xz / (h + .45) * 1.65 + vec2(tilt * .8, -tilt * .5);
  float w = fbm(nuv + env.balanceParams.w * .004, 4);
  float n1 = fbm(nuv * 1.35 + w * 1.6, 4);
  float n2 = fbm(nuv * 2.1 - w * 1.4 + 9.2, 3);
  vec3 neb = env.nebulaColorA.rgb * smoothstep(.36, .78, n1)
           + env.nebulaColorB.rgb * smoothstep(.42, .82, n2);
  sky += neb * smoothstep(.01, .22, h) * (.35 + .65 * band) * nebInt * .78;
 }
 // Multi-layer twinkling starfield
 float starsDen = env.skyExtra.x;
 float starsBri = env.skyExtra.y;
 if (starsDen > .001 && starsBri > .001 && h > .01) {
  float sSize = env.skyOptics.y;
  float sTw = env.skyOptics.z;
  float starMask = smoothstep(.01, .22, h);
  vec3 st = starLayer(v, 118.0, starsDen, sSize, sTw, env.balanceParams.w)
          + starLayer(v + vec3(.31, .17, .53), 58.0, starsDen * .72, sSize * 1.1, sTw, env.balanceParams.w) * 1.45;
  sky += st * starsBri * starMask;
 }
 // Shooting stars / meteors
 sky += sampleShootingStars(v, env.balanceParams.w);
 // Volumetric Aurora Borealis curtains
 sky += sampleAurora(v, env.balanceParams.w, withSunDisc);
 // Secondary celestial body
 {
  float bSize = env.auroraColorB.w;
  if (bSize > .001) {
   vec3 bDir = normalize(env.body2Dir.xyz);
   float bMask = smoothstep(.045 * bSize * .96, .045 * bSize * 1.03, length(v - bDir));
   vec3 bCol = sampleBody2(v, sun);
   if (env.body2Color.w > .02 && dot(v, bDir) > 0.)
    sky = mix(bCol, sky, bMask);
   else
    sky += bCol;
  }
 }
 // Primary sun halo & HDR disc
 sky += sunTint * vec3(1., .68, .28) * light * sunGlow * (.45 * exp(-4. * r) + 1.15 * exp(-16. * r));
 {
  float disc = 1. - smoothstep(.040 * sunSize, .045 * sunSize, r);
  sky = mix(sky, sunTint * (4.2 + 2.8 * min(light, 1.5)), disc * clamp(light * 3., 0., 1.));
 }
 // Drifting procedural clouds with altitude, thickness, wind angle & internal lightning
 float coverage = clamp(env.skyColor.w, 0., 1.);
 if (h > .012 && coverage > .01) {
  float scale = max(env.horizonColor.w, .15);
  float alt = max(env.skyFX.z, .25);
  float thick = max(env.skyFX.w, .2);
  float ang = env.skyDetail.x;
  vec2 windDir = vec2(cos(ang), sin(ang));
  vec2 drift = windDir * env.balanceParams.w * env.zenithColor.w * .82;
  vec2 uv = (v.xz / (h + .07 * alt) * vec2(.93, 1.41) + drift) * scale;
  float n = fbm(uv, withSunDisc ? 5 : 3);
  float edge = mix(.78, .22, coverage);
  float softness = mix(.34, .12, clamp(thick * .45, 0., 1.));
  float density = smoothstep(edge, edge + softness, n) * smoothstep(.012, .14, h);
  float rim = smoothstep(edge + .01, edge + .2, fbm(uv + .075 * sun.xz * scale, 3));
  float bright = .22 + 1.05 * min(light, 1.25);
  vec3 tint = env.cloudTint.rgb;
  float cGlow = max(env.skyExtra.w, 0.);
  vec3 litCloud = mix(vec3(.55, .65, .82), vec3(1.18, 1.15, 1.08), clamp(light, 0., 1.)) * bright * tint;
  vec3 darkCloud = mix(env.skyColor.rgb * .55, vec3(.42, .52, .68), clamp(light, 0., 1.)) * bright * tint;
  vec3 cloud = mix(litCloud, darkCloud, rim * .82);
  cloud += warmth * sunTint * .48 * sunGlow;
  cloud += tint * cGlow * (1. - rim * .65) * .85;
  cloud += vec3(.65, .82, 1.0) * flash * (1. - rim * .4) * 2.2;
  // Natural silver lining when thin cloud edges pass across the sun
  float sunScatter = exp(-9. * r) * (1. - rim * .65) * (1. - density * .6);
  cloud += sunTint * sunGlow * light * sunScatter * 1.1;
  sky = mix(sky, cloud, density * clamp((.84 + .14 * coverage) * min(thick, 1.2), 0., .98));
 }
 // Distant mountain silhouettes with custom detail & tint
 if (withMountains) {
  float mtn = max(env.groundColor.w, 0.);
  if (mtn > .01 && abs(v.y) < .18 * max(mtn, 1.)) {
   vec2 q = normalize(v.xz);
   float detail = max(env.skyDetail.y, .2);
   float farHill = (.008 + .096 * fbm(q * (5.2 * detail), 5)) * mtn;
   float nearHill = (.047 * fbm(q * (9.1 * detail) + 31., 5)) * mtn;
   vec3 haze = mix(env.mtnColor.rgb, horizon, .42 + clamp(warmth * .45, 0., .5));
   if (env.fogColor.w > 0.)
    haze = mix(haze, env.fogColor.rgb, clamp(1. - exp(-env.fogColor.w * 110.), 0., .92));
   sky = mix(sky, haze, 1. - smoothstep(farHill - .002, farHill + .002, v.y));
   sky = mix(sky, haze * .82, 1. - smoothstep(nearHill - .002, nearHill + .002, v.y));
  }
 }
 return sky;
}
vec3 shadeFloor(vec3 v, vec2 p, float t, vec3 sun, float light, vec3 horizonCol) {
 int style = int(env.groundParams.x + .5);
 float rough = clamp(env.groundParams.y, .05, 1.);
 float reflAmount = clamp(env.groundParams.z, 0., 1.);
 float gridOp = clamp(env.groundParams.w, 0., 1.);
 float dist = abs(t);
 vec3 flatHorizon = mix(env.groundColor.rgb * (.45 + .55 * light), horizonCol * .82, exp(-5.2 * abs(v.y)));
 flatHorizon += env.sunColor.rgb * (.28 + .24 * env.fogParams.w) * light * exp(-4.8 * length(vec3(v.x, abs(v.y), v.z) - sun));
 vec3 floorColor = flatHorizon;
 if (style == 2) {
  float ndv = max(-v.y, .001);
  float fresnel = .08 + .92 * pow(1. - ndv, 4.0);
  vec3 R = normalize(vec3(v.x, abs(v.y) + .001, v.z));
  vec3 skyRefl = sampleSky(R, sun, light, true, false);
  vec3 softRefl = mix(horizonCol, env.skyColor.rgb, .35) * (.25 + .75 * light);
  // Keep sun/planet discs visible in mirror horizon while using cheaper aurora/cloud octaves
  floorColor = mix(env.groundColor.rgb * (.35 + .65 * light), mix(skyRefl, softRefl, smoothstep(.05, .8, rough)), clamp(fresnel * (.35 + .65 * reflAmount), 0., .92));
 } else if (style == 1) {
  float ndv = max(-v.y, .001);
  float fresnel = .04 + .55 * pow(1. - ndv, 4.5);
  vec3 R = normalize(vec3(v.x, abs(v.y) + .001, v.z));
  vec3 softRefl = mix(sampleSky(R, sun, light, false, false), horizonCol * .85, .55);
  floorColor = mix(flatHorizon, softRefl, fresnel * reflAmount * (1. - rough * .7));
 }
 if (t > 0. && lights.sunDir.w > 0. && dist < lights.sunDir.w) {
  float vis = floorShadow(v * t, dist);
  float sunFactor = smoothstep(0.0, 0.25, lights.sunDir.y);
  float strength = clamp(light * 0.55 * sunFactor, 0.0, 0.62);
  vec3 skyFill = max(mix(env.horizonColor.rgb, env.skyColor.rgb, 0.55), vec3(0.02));
  float skyLum = max(dot(skyFill, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
  vec3 skyChroma = clamp(skyFill / skyLum, vec3(0.45), vec3(1.65));
  vec3 shadowed = floorColor * (1.0 - strength) * mix(vec3(1.0), skyChroma, 0.72);
  floorColor = mix(shadowed, floorColor, vis);
 }
 if (env.fogColor.w > 0.) {
  float d = max(dist - env.fogParams.x, 0.);
  float ff = clamp(1. - exp(-env.fogColor.w * d), 0., 1.);
  float scatter = pow(max(dot(v, sun), 0.), 6.) * env.fogParams.w * .35;
  vec3 fogCol = env.fogColor.rgb + env.sunColor.rgb * scatter * min(1.5, env.sunColor.w / 4.5);
  floorColor = mix(floorColor, fogCol, ff);
 }
 if (origin.w > 3.5 && t > 0. && gridOp > .001 && style != 4) {
  float radialFade = exp(-dist * (style == 3 ? .012 : .018));
  float minor = gridLine(p, .02);
  float major = gridLine(p * .1, .06);
  float superMajor = gridLine(p * .01, .14);
  vec2 axisWidth = max(fwidth(p), vec2(1e-5));
  vec2 axisDist = abs(p) / axisWidth;
  float bgLum = dot(floorColor, vec3(.2126, .7152, .0722));
  vec3 lineColor = bgLum > .35 ? vec3(.98, .99, 1.0) : vec3(.74, .82, .92);
  float alpha = (style == 3
                 ? (minor * .24 + major * .52 + superMajor * .70)
                 : (minor * .15 + major * .38 + superMajor * .52)) * radialFade * gridOp;
  floorColor = mix(floorColor, lineColor, clamp(alpha, 0., .85));
  float axisFade = exp(-dist * .014) * gridOp;
  float zAxis = (1. - smoothstep(.35, 1.4, axisDist.x)) * axisFade;
  float xAxis = (1. - smoothstep(.35, 1.4, axisDist.y)) * axisFade;
  floorColor = mix(floorColor, vec3(.24, .58, .96), zAxis * .78);
  floorColor = mix(floorColor, vec3(.94, .32, .28), xAxis * .78);
  float originDot = (1. - smoothstep(.10, .18, length(p))) * axisFade;
  floorColor = mix(floorColor, vec3(1., 1., 1.), originDot * .7);
 }
 return floorColor;
}
void main(){
 vec3 dir = normalize(ray);
 float t = -origin.y / (abs(dir.y) < 1e-5 ? 1e-5 : dir.y);
 vec2 p = origin.xz + dir.xz * t;
 float power = length(sunVector);
 vec3 sun = sunVector / max(power, .0001);
 float light = min(1.8, power / 4.5);
 vec3 sky = sampleSky(dir, sun, light, true, true);
 vec3 horizonCol = mix(env.horizonColor.rgb, env.horizonColor.rgb * .55 + env.sunColor.rgb * .62,
                       clamp(light * exp(-2.2 * length(vec3(dir.x, 0., dir.z) - sun)) * .7, 0., 1.));
 float ground = smoothstep(-.008, .003, -dir.y);
 vec3 result = sky;
 if (ground > .001) {
  vec3 fl = shadeFloor(dir, p, t, sun, light, horizonCol);
  result = mix(sky, fl, ground);
 }
 // Store alpha=0 so GTAO only darkens opaque scene ambient, never the sky dome.
 color = vec4(max(result, vec3(0.)), 0.);
}
