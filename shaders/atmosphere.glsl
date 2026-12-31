// Approximate single scattering in linear RGB. Finite air mass at grazing
// angles keeps the horizon continuous without tracing a second atmosphere.
vec3 airLight(vec3 base, vec3 dir, vec3 sun, vec3 solar, float intensity) {
 float viewMass = inversesqrt(max(dir.y,0.)*max(dir.y,0.)+.0016);
 float sunMass = inversesqrt(max(sun.y,0.)*max(sun.y,0.)+.0025);
 vec3 opticalDepth = vec3(.049,.108,.245);
 vec3 transmission = exp(-opticalDepth*(sunMass-1.)*.64);
 vec3 scatter = 1.-exp(-opticalDepth*viewMass);
 float mu = clamp(dot(dir,sun),-1.,1.);
 float phase = .75*(1.+mu*mu);
 float lit = smoothstep(-.13,.1,sun.y) * smoothstep(.1,.66,intensity);
 vec3 tint = mix(vec3(1.),solar,.46);
 vec3 rayleigh = scatter * transmission * phase * tint;
 float horizon = exp(-max(0.,dir.y)*6.);
 float twilight = 1.-smoothstep(.03,.33,sun.y);
 vec3 sunset = vec3(1.,.32,.082)*twilight*horizon*pow(max(mu,0.),4.);
 return mix(base, base*(.60+.12*horizon) + .37*rayleigh + sunset*.61,lit);
}
