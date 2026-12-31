layout(set=0,binding=9) uniform sampler3D weatherNoise;

// Distances in km. Intersect the curved layer at both ends of the march.
float skyShell(float y, float altitude) {
 float b = 6371.0 * max(y, 0.);
 float c = max(altitude,0.) * (12742. + max(altitude,0.));
 return c / max(sqrt(b*b+c)+b, 1e-5);
}

float cloudMass(vec4 n, float h, float threshold) {
 float profile = (1.-smoothstep(.0,.15,h))*.32 + smoothstep(.28,1.,h)*.35;
 return (.61*n.r + .22*n.g + .17*n.b - threshold - profile);
}

float cloudShadow(vec3 p, float h, vec3 sunStep, float sunRise,
                  float threshold, float absorption) {
 float tau = 0.;
 float t = .065;
 for (int j=0;j<3;++j) {
  float y = h + t*sunRise;
  if (y>=1.) break;
  vec4 n = textureLod(weatherNoise,p+t*sunStep,0.);
  tau += max(0.,cloudMass(n,y,threshold)) * t;
  t *= 2.75;
 }
 return tau * absorption * 5.5;
}

vec3 cloudSky(vec3 background, vec3 rayDir, vec3 sun, float light,
              vec3 solar, vec3 haze, float lowSun, float flash, bool full) {
 float coverage = clamp(env.skyColor.w,0.,1.);
 if (coverage<=0. || rayDir.y<=0.) return background;
 float scale = max(env.horizonColor.w,.15);
 float altitude = max(env.skyFX.z,.25);
 float thickness = clamp(env.skyFX.w,.2,2.5);
 float base = 1.45*altitude;
 float depth = .65 + .55*thickness;
 float cameraY = origin.y*.001;
 float start = skyShell(rayDir.y,base-cameraY);
 float end = skyShell(rayDir.y,base+depth-cameraY);
 float fade = exp(-start*.032) * smoothstep(.012,.195,rayDir.y);
 if (fade<.002 || end<=start) return background;
 vec2 wind = vec2(cos(env.skyDetail.x),sin(env.skyDetail.x));
 float time = env.balanceParams.w * env.zenithColor.w;
 vec2 anchor = origin.xz*.001 + wind*time*.56;
 float mu = clamp(dot(rayDir,sun),-1.,1.);
 float phase = .08 / pow(1.49 - 1.4*mu,1.5);
 float strength = min(light,1.4) * mix(.19,1.,smoothstep(.12,.64,light));
 vec3 tint = env.cloudTint.rgb;
 vec3 incident = mix(env.sunColor.rgb,solar*vec3(1.16,.78,.56),lowSun*.75)
               * strength * smoothstep(-.1,.08,sun.y);
 vec3 skylight = mix(env.skyColor.rgb,env.horizonColor.rgb,.34);
 // High, wind-sheared ice filaments, behind the dense lower deck.
 if (full && cameraY<6.*altitude) {
  vec2 q = (rayDir.xz * skyShell(rayDir.y,6.*altitude-cameraY)
            + anchor + wind*time*.24) * (.025*scale);
  q = vec2(dot(q,wind),dot(q,vec2(-wind.y,wind.x)));
  // Break up the high layer into scattered patches. Shear only the
  // finest detail so a clear zenith never fills with parallel ribbons.
  vec4 warp = textureLod(weatherNoise,vec3(q*1.8,.34),0.);
  vec3 uvw = vec3(q*vec2(3.8,4.7),.74)+(warp.gar-.5)*.087;
  vec4 wisps = textureLod(weatherNoise,uvw,0.);
  vec3 curls = uvw*vec3(2.4,4.1,1.) + (wisps.gbr-.5)*.08;
  vec4 fineIce = textureLod(weatherNoise,curls,0.);
  float feather = mix(fineIce.g,fineIce.a,.45);
  float patchMask = smoothstep(.36,.68,warp.r*.65 + warp.g*.35);
  float ice = patchMask*smoothstep(.44,.73,dot(wisps,vec4(.23,.23,.1,.14))+.30*feather);
  background = mix(background,tint*(skylight*.45+incident*(.64+phase*.24)),
                   ice*fade*.12*smoothstep(.01,.38,coverage));
 }
 float threshold = mix(.765,.275,coverage);
 float extinction = 7.5*thickness;
 vec3 freq = vec3(.119*scale,.124,.119*scale);
 vec3 offset = vec3(anchor.x,-base,anchor.y)*freq+vec3(.523,.36,.282);
 vec3 sunStep = sun*freq;
 int count = full ? 16 : 6;
 float stepKm = (end-start)/float(count);
 float trans = 1.;
 vec3 sum = vec3(0.);
 float inscatter = env.skyExtra.w;
 // Integrate at continuous layer heights. Bias samples toward the
 // dense lower deck and use the actual interval for optical depth.
 float rate = stepKm*length(rayDir*freq);
 float detail = 1.-smoothstep(.014,.049,rate);
 float invCount = 1./float(count);
 // Vary the interior boundaries smoothly in world space. Keep both
 // endpoints fixed so changing the phase never changes path length.
 vec3 entry = rayDir*start*freq+offset;
 entry.y += cameraY*freq.y;
 vec4 phaseNoise = textureLod(weatherNoise,entry*2.1,0.);
 float shift = dot(phaseNoise.ga-.5,vec2(.85,.65));
 float previous = 0.;
 float day = smoothstep(.13,.65,light);
 for (int i=0;i<count;++i) {
  float u = float(i+1)*invCount;
  float boundary = u*(.64+.36*u) + 4.*u*(1.-u)*shift*invCount;
  float segment = (boundary-previous)*(end-start);
  float t = start+.5*(previous+boundary)*(end-start);
  previous = boundary;
  vec3 world = rayDir*t;
  world.y += cameraY;
  float h = (world.y + dot(world.xz,world.xz)/12742. - base)/depth;
  vec3 p = world*freq+offset;

  vec4 n = textureLod(weatherNoise,p,0.);
  float mass = cloudMass(n,h,threshold);
  if (mass<-.075) continue;
  // Rotate detail away from the weather grid. Vary growth locally and
  // filter frequencies above the spacing of the ray samples.
  vec3 fineP = p*2.83 + (n.gar-.5)*.33 + vec3(.0,time*.014,.0);
  fineP.xz = mat2(.8,.6,-.6,.8)*fineP.xz;
  vec4 fine = textureLod(weatherNoise,fineP,0.);
  float edge = smoothstep(-.075,.041,mass);
  float billow = dot(fine-.5,vec4(.159,.128,.145,.073));
  mass += billow*(.19+.81*detail)*edge;
  mass -= (.026+.046*(.5-n.a))*(1.-edge);
  if(full && mass<.16 && detail>.05)
   mass += (textureLod(weatherNoise,fineP*3.25+fine.agr*.16,0.).a-.5)*.18*detail*edge;
  float density = smoothstep(-.012,.23,mass)*smoothstep(.0,.12,h);
  if (density<.001) continue;
  float tau = cloudShadow(p,h,sunStep,sun.y/depth,threshold,extinction);
  tau += 1.6*max(.0, fine.g-.38) + .55*density;
  float direct = exp(-tau*1.65);
  float multi = exp(-tau*.38);
  float silver = phase*env.fogParams.w*direct*(1.-.76*density);

  vec3 ambient = skylight*(.095+.38*h) + vec3(.068,.081,.11)*strength;
  ambient *= .77 + .36*n.a + .20*fine.g;
  ambient *= mix(.95,.58,lowSun*day);
  vec3 radiance = ambient + incident*(1.46*direct+.34*multi+silver*.74);
  radiance += vec3(.64,.78,1.)*flash*1.5 + inscatter*(.13+.36*multi);
  float opacity = 1.-exp(-density*extinction*segment);
  sum += trans*opacity*radiance;
  trans *= 1.-opacity;
  if (trans<.008) break;
 }
 float opacity = 1.-trans;
 float horizon = smoothstep(.012,.17,rayDir.y)*smoothstep(.0,.18,coverage);
 return background*(1.-opacity*horizon) + horizon*mix(haze*opacity,tint*sum,fade);
}
