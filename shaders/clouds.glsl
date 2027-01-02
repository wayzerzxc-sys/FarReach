layout(set=0,binding=9) uniform sampler3D weatherNoise;

// Distances in km. Intersect the curved layer at both ends of the march.
float skyShell(float y, float altitude) {
 float b = 6371.0 * max(y, 0.);
 float c = max(altitude,0.) * (12742. + max(altitude,0.));
 return c / max(sqrt(b*b+c)+b, 1e-5);
}

float cloudMass(vec4 n, float h, float threshold) {
 float profile = (1.-smoothstep(.0,.15,h))*.32 + smoothstep(.28,1.,h)*.35;
 return (.62*n.r + .18*n.g + .20*n.b - threshold - profile);
}

// Fast 4-tap world-space-locked cloud optical transmittance along sunDir.
// Returns 1.0 immediately for clear skies or night (zero cost when coverage == 0).
float cloudSunTransmittance(vec3 posRel, vec3 sunDir) {
 float coverage = clamp(env.skyColor.w, 0.0, 1.0);
 if (coverage <= 0.001 || sunDir.y <= 0.0) return 1.0;
 float scale = max(env.horizonColor.w, 0.15);
 float altitude = max(env.skyFX.z, 0.25);
 float thickness = clamp(env.skyFX.w, 0.2, 2.5);
 float base = 1.45 * altitude;
 float depth = 0.65 + 0.55 * thickness;
 float surfY = (env.gain.w + posRel.y) * 0.001;
 if (surfY >= base + depth) return 1.0;
 float start = (surfY < base) ? skyShell(sunDir.y, base - surfY) : 0.0;
 float end = skyShell(sunDir.y, base + depth - surfY);
 float span = end - start;
 if (span <= 1e-4) return 1.0;

 vec2 wind = vec2(cos(env.skyDetail.x), sin(env.skyDetail.x));
 float time = env.balanceParams.w * env.zenithColor.w;
 float threshold = mix(0.765, 0.275, coverage);
 vec3 freq = vec3(0.119 * scale, 0.124, 0.119 * scale);
 // World-space lock: env.cloudOrigin.xy is double-precision fract(camPos.xz * 0.001 * freq.x).
 vec2 baseUvXZ = env.cloudOrigin.xy + (posRel.xz * 0.001 + wind * time * 0.56) * freq.x
               + vec2(0.523, 0.282);

 float effSpan = min(span, depth * 4.5);
 float overcast = smoothstep(0.72, 0.98, coverage);
 float tau = 0.0;
 const float fracs[4] = float[4](0.15, 0.36, 0.60, 0.84);
 const float weights[4] = float[4](0.24, 0.26, 0.26, 0.24);
 for (int i = 0; i < 4; ++i) {
  float t = start + fracs[i] * span;
  vec2 xzKm = sunDir.xz * t;
  float worldY = surfY + sunDir.y * t + dot(xzKm, xzKm) / 12742.0;
  float h = clamp((worldY - base) / depth, 0.0, 1.0);
  vec3 p = vec3(baseUvXZ.x + xzKm.x * freq.x,
                (surfY + sunDir.y * t - base) * freq.y + 0.36,
                baseUvXZ.y + xzKm.y * freq.z);
  vec4 n = textureLod(weatherNoise, p, 0.0);
  float mass = cloudMass(n, h, threshold);
  float density = smoothstep(-0.007, 0.20, mass) * smoothstep(0.0, 0.12, h);
  float deck = overcast * 0.85 * smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(0.45, 0.95, h));
  density = max(density, deck);
  tau += density * (effSpan * weights[i]);
 }
 float overcastTau = overcast * overcast * 3.6 * thickness;
 return exp(-(tau * (7.5 * thickness) + overcastTau));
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
              vec3 solar, vec3 haze, float lowSun, float flash, bool full,
              vec3 camOrigin) {
 float coverage = clamp(env.skyColor.w,0.,1.);
 if (coverage<=0. || rayDir.y<=0.) return background;
 float scale = max(env.horizonColor.w,.15);
 float altitude = max(env.skyFX.z,.25);
 float thickness = clamp(env.skyFX.w,.2,2.5);
 float base = 1.45*altitude;
 float depth = .65 + .55*thickness;
 float cameraY = camOrigin.y*.001;
 float start = skyShell(rayDir.y,base-cameraY);
 float end = skyShell(rayDir.y,base+depth-cameraY);
 float fade = exp(-start*.032) * smoothstep(.012,.195,rayDir.y);
 if (fade<.002 || end<=start) return background;
 vec2 wind = vec2(cos(env.skyDetail.x),sin(env.skyDetail.x));
 float time = env.balanceParams.w * env.zenithColor.w;
 vec2 anchor = camOrigin.xz*.001 + wind*time*.56;
 float mu = clamp(dot(rayDir,sun),-1.,1.);
 float phase = .08 / pow(1.49 - 1.4*mu,1.5);
 float strength = min(light,1.4) * mix(.19,1.,smoothstep(.12,.64,light));
 vec3 tint = env.cloudTint.rgb;
 vec3 incident = mix(env.sunColor.rgb,solar*vec3(1.16,.78,.56),lowSun*.75)
               * strength * smoothstep(-.1,.08,sun.y);
 vec3 skylight = mix(env.skyColor.rgb,env.horizonColor.rgb,.34);
 // A faint high veil with broad gaps. Keep the field isotropic so
 // wind translates it without stretching it into streaks.
 if (full && cameraY<6.*altitude) {
  vec2 q = (rayDir.xz*skyShell(rayDir.y,6.*altitude-cameraY)
           + anchor + wind*time*.24)*(.085*scale);
  vec4 veil = textureLod(weatherNoise,vec3(q,.34),0.);
  vec4 ice = textureLod(weatherNoise,vec3(q*3.7,.74),0.);
  float mist = smoothstep(.49,.79,dot(veil.rg,vec2(.56,.24))+.20*ice.g);
  background = mix(background,tint*(skylight*.45+incident*(.64+phase*.24)),
                   mist*fade*.063*smoothstep(.01,.38,coverage));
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
 float shift = mix(dot(phaseNoise.ga-.5,vec2(.85,.65)),
                   (phaseNoise.r-.5)*.54,detail);
 float previous = 0.;
 float day = smoothstep(.13,.65,light);
 float overcast = smoothstep(.75,.98,coverage);
 float deckTransmit = 1./(1.+.32*max(thickness-.6,0.));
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
  float deck = overcast * .85 * smoothstep(.0,.12,h) * (1.-smoothstep(.45,.95,h));
  if (mass<-.075 && deck<.001) continue;
  // Sample separate scales without bending the coordinate field.
  vec3 fineP = p*2.71 + vec3(.0,time*.014,.0);
  fineP.xz = mat2(.8,.6,-.6,.8)*fineP.xz;
  vec4 fine = textureLod(weatherNoise,fineP,0.);
  float edge = smoothstep(-.075,.048,mass);
  float billow = dot(fine-.5,vec4(.13,.085,.14,.052));
  mass += billow*(.22+.78*detail)*edge;
  mass -= .03*(1.-edge);
  if(full && mass<.19 && detail>.05) {
   vec2 grain = textureLod(weatherNoise,fineP*3.48,0.).ga;
   mass += (dot(grain,vec2(.52,.48))-.56)*.125*detail*edge;
  }
  // Broaden the density transition for long grazing segments.
  float blur = .067*smoothstep(.03,.09,rate);
  float density = max(smoothstep(-.007-blur,.20+blur,mass)*smoothstep(.0,.12,h), deck);
  if (density<.001) continue;
  float tau = cloudShadow(p,h,sunStep,sun.y/depth,threshold,extinction);
  tau += 1.6*max(.0, fine.g-.38) + .55*density;
  float direct = exp(-tau*1.65);
  float multi = max(exp(-tau*.38), overcast * .32 * deckTransmit * (.45 + .55*h));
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
 float horizon = smoothstep(.02,.21,rayDir.y)*smoothstep(.0,.18,coverage);
 return background*(1.-opacity*horizon) + horizon*mix(haze*opacity,tint*sum,fade);
}
