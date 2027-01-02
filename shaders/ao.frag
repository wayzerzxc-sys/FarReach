#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 pixel;
layout(set=0,binding=0) uniform sampler2D texA; // depthTex for mode 0, aoTex for mode 1/2
layout(set=0,binding=1) uniform sampler2D texB; // depthTex for mode 1/2
layout(push_constant) uniform AoPush {
 vec4 params; // x = mode (0=GTAO, 1=blurH, 2=blurV), y = radius, z = intensity, w = power
 vec4 proj;   // x = tx, y = ty, z = nearPlane, w = aspect
 vec4 texel;  // xy = invAoSize, zw = vpMin
 vec4 bounds; // xy = vpMax, z = orthoFlag (0/1), w = orthoDepth
} pc;
float depthToViewZ(float d){
 if(pc.bounds.z > 0.5)
  return pc.proj.z + (1.0 - d) * max(pc.bounds.w, 1.0);
 if(d <= 1e-6) return -1.0;
 return pc.proj.z / d;
}
float viewZ(vec2 p){
 float d = texture(texB, clamp(p, pc.texel.zw, pc.bounds.xy)).r;
 if(d <= 1e-6) return -1.0;
 return depthToViewZ(d);
}
vec3 viewPos(vec2 vpUv, float z){
 vec2 ndc = vpUv * 2.0 - 1.0;
 if(pc.bounds.z > 0.5)
  return vec3(ndc.x * pc.proj.x, -ndc.y * pc.proj.y, -z);
 return vec3(ndc.x * pc.proj.x * z, -ndc.y * pc.proj.y * z, -z);
}
float ign(vec2 p){
 return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}
void main(){
 int mode = int(pc.params.x + 0.5);
 if(mode == 0){
  // Half-res GTAO-style horizon occlusion on Reverse-Z depth buffer
  vec2 vpMin = pc.texel.zw;
  vec2 vpMax = pc.bounds.xy;
  vec2 span = max(vpMax - vpMin, vec2(1e-5));
  vec2 sampleUv = clamp(vpMin + uv * span, vpMin, vpMax);
  float d0 = texture(texA, sampleUv).r;
  if(d0 <= 1e-6){
   pixel = vec4(1.0);
   return;
  }
  float z0 = depthToViewZ(d0);
  vec3 P = viewPos(uv, z0);
  // Reconstruct view-space normal using full-res depth texel spacing so thin
  // silhouettes (ankles, wrists, wheel spokes) do not blend across background depth.
  vec2 depthTexel = 1.0 / max(vec2(textureSize(texA, 0)), vec2(1.0));
  vec2 nStep = depthTexel / span;
  float zR = texture(texA, clamp(sampleUv + vec2( depthTexel.x, 0.0), vpMin, vpMax)).r;
  float zL = texture(texA, clamp(sampleUv + vec2(-depthTexel.x, 0.0), vpMin, vpMax)).r;
  float zU = texture(texA, clamp(sampleUv + vec2(0.0, -depthTexel.y), vpMin, vpMax)).r;
  float zD = texture(texA, clamp(sampleUv + vec2(0.0,  depthTexel.y), vpMin, vpMax)).r;
  float zr = zR > 1e-6 ? depthToViewZ(zR) : z0;
  float zl = zL > 1e-6 ? depthToViewZ(zL) : z0;
  float zu = zU > 1e-6 ? depthToViewZ(zU) : z0;
  float zd = zD > 1e-6 ? depthToViewZ(zD) : z0;
  vec3 dX = abs(zr - z0) < abs(zl - z0)
              ? viewPos(uv + vec2( nStep.x, 0.0), zr) - P
              : P - viewPos(uv + vec2(-nStep.x, 0.0), zl);
  vec3 dY = abs(zd - z0) < abs(zu - z0)
              ? viewPos(uv + vec2(0.0,  nStep.y), zd) - P
              : P - viewPos(uv + vec2(0.0, -nStep.y), zu);
  vec3 N = cross(dX, dY);
  float nLen2 = dot(N, N);
  if(nLen2 < 1e-10){
   pixel = vec4(1.0);
   return;
  }
  N *= inversesqrt(nLen2);
  if(N.z < 0.0) N = -N;

  float radius = max(pc.params.y, 0.05);
  float intensity = clamp(pc.params.z, 0.0, 2.0);
  float power = max(pc.params.w, 0.25);
  float screenRadius = (pc.bounds.z > 0.5)
    ? clamp(radius / max(pc.proj.y * 2.0, 0.1), 0.003, 0.065)
    : clamp(radius / max(z0 * pc.proj.y * 2.0, 0.1), 0.003, 0.065);
  float noise = ign(gl_FragCoord.xy) * (6.2831853 / 6.0);
  float occ = 0.0;
  float total = 0.0;
  // Opposing pairs reduce noise on curved surfaces in contact shadows.
  const int DIRS = 6;
  const int STEPS = 2;
  for(int i = 0; i < DIRS; ++i){
   float ang = noise + float(i) * (6.2831853 / float(DIRS));
   vec2 dir = vec2(cos(ang), sin(ang)) * vec2(1.0 / max(pc.proj.w, 0.25), 1.0);
   for(int s = 1; s <= STEPS; ++s){
    float frac = (float(s) - 0.25) / float(STEPS);
    vec2 offs = dir * (screenRadius * frac);
    vec2 suv = uv + offs;
    vec2 sTex = clamp(vpMin + suv * span, vpMin, vpMax);
    float sd = texture(texA, sTex).r;
    if(sd <= 1e-6) continue;
    float sz = depthToViewZ(sd);
    vec3 v = viewPos(suv, sz) - P;
    float d2 = dot(v, v);
    if(d2 < 1e-6 || d2 > radius * radius) continue;
    float dist = sqrt(d2);
    float nd = max(dot(N, v / dist) - 0.12, 0.0);
    // Quadratic falloff tightly anchors contact shadows without smearing dark halos
    // under raised limbs or across empty floor space.
    float fall = 1.0 - clamp(dist / radius, 0.0, 1.0);
    occ += nd * fall * fall;
    total += 1.0;
   }
  }
  float ao = 1.0;
  if(total > 0.0){
   float raw = clamp((occ / float(DIRS * STEPS)) * 2.1 * intensity, 0.0, 0.85);
   ao = pow(max(1.0 - raw, 0.0), power);
  }
  pixel = vec4(ao, ao, ao, 1.0);
  return;
 }
 // Tight separable bilateral depth-aware blur (mode 1 = H, mode 2 = V)
 vec2 axis = (mode == 1) ? vec2(pc.texel.x, 0.0) : vec2(0.0, pc.texel.y);
 vec2 vpMin = pc.texel.zw;
 vec2 vpMax = pc.bounds.xy;
 vec2 span = max(vpMax - vpMin, vec2(1e-5));
 float zC = viewZ(vpMin + uv * span);
 float sum = texture(texA, uv).r;
 float wSum = 1.0;
 if(zC > 0.0){
  float zThresh = max(zC * 0.025, 0.02);
  for(int k = -2; k <= 2; ++k){
   if(k == 0) continue;
   vec2 suv = clamp(uv + axis * float(k), vec2(0.0), vec2(1.0));
   float zS = viewZ(vpMin + suv * span);
   if(zS <= 0.0) continue;
   float dz = abs(zS - zC) / zThresh;
   float w = exp(-float(k * k) * 0.45 - dz * dz * 6.0);
   sum += texture(texA, suv).r * w;
   wSum += w;
  }
 }
 float res = sum / wSum;
 pixel = vec4(res, res, res, 1.0);
}
