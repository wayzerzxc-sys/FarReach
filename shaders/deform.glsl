layout(location=9) in uvec4 joints;
layout(location=10) in vec4 weights;
layout(location=11) in uint palette;
layout(location=12) in uvec4 joints1;
layout(location=13) in vec4 weights1;
layout(location=15) in uint morph;
layout(set=0,binding=3,std430) readonly buffer Bones { mat4 bones[]; };

// Header at bones[morph][0]:
//   x = firstVertex (page-relative vertex base for indexed draws)
//   y = hasMorphVerts (1.0 if per-vertex morph deltas follow at morph+1, 0.0 otherwise)
//   z = procOffset (0.0 if no procedural deform, else SSBO index of 2-mat4 deform block)
vec3 evalProceduralDeform(vec3 p, mat4 m0, mat4 m1) {
 float weight     = m0[0].x;
 float squash     = m0[0].y;
 float bendAngle  = m0[0].z;
 float bendDir    = m0[0].w;
 float twistAngle = m0[1].x;
 float taper      = m0[1].y;
 float waveAmp    = m0[1].z;
 float waveFreq   = m0[1].w;
 float wavePhase  = m0[2].x;
 vec3  waveDir    = m0[2].yzw;
 vec3  jelly      = m0[3].xyz;
 float jellyWob   = m0[3].w;
 float jellyFreq  = m1[0].x;
 float jellyPhase = m1[0].y;
 float minY       = m1[0].z;
 vec2  centerXZ   = m1[1].xz;
 float h          = max(m1[1].w, 1e-4);

 float t = clamp((p.y - minY) / h, 0.0, 1.0);
 vec3 q = vec3(p.x - centerXZ.x, p.y - minY, p.z - centerXZ.y);

 // Linear taper from bottom (1.0) to top (1 + taper).
 q.xz *= max(1.0 + taper * t, 0.05);

 // Volume-preserving squash & stretch along Y.
 float sy = max(1.0 + squash, 0.1);
 float sxz = inversesqrt(sy);
 q.y *= sy;
 q.xz *= sxz;
 float hs = h * sy;

 // Twist around Y axis proportional to normalized height.
 if (abs(twistAngle) > 1e-5) {
  float ang = twistAngle * t;
  float cs = cos(ang), sn = sin(ang);
  q.xz = mat2(cs, -sn, sn, cs) * q.xz;
 }

 // Circular arc bend along azimuth bendDir in XZ plane.
 if (abs(bendAngle) > 1e-5) {
  float cd = cos(bendDir), sd = sin(bendDir);
  float bx = q.x * cd + q.z * sd;
  float bz = -q.x * sd + q.z * cd;
  float R = hs / bendAngle;
  float theta = (q.y / max(hs, 1e-4)) * bendAngle;
  float r = R - bx;
  float nbx = R - r * cos(theta);
  float ny = r * sin(theta);
  q.x = nbx * cd - bz * sd;
  q.z = nbx * sd + bz * cd;
  q.y = ny;
 }

 // Wave / wind / breathing sway (anchored at base t=0).
 if (abs(waveAmp) > 1e-5) {
  float dl = length(waveDir);
  vec3 wd = dl > 1e-5 ? waveDir / dl : vec3(1.0, 0.0, 0.0);
  float s = sin(wavePhase + t * waveFreq * 6.2831853);
  q += wd * (waveAmp * s * t);
 }

 // Jelly spring shear + height-modulated ripple wobble.
 if (dot(jelly, jelly) > 1e-9 || abs(jellyWob) > 1e-5) {
  float jy = clamp(jelly.y, -0.7, 1.5);
  float jsy = max(1.0 + jy, 0.25);
  float jsxz = inversesqrt(jsy);
  float wob = jellyWob * sin(jellyPhase + t * jellyFreq);
  q.y *= jsy * max(1.0 + wob * 0.25, 0.25);
  q.xz *= jsxz * max(1.0 - wob * 0.12, 0.25);
  float sway = t * (0.6 + 0.4 * t);
  q.xz += jelly.xz * sway;
 }

 vec3 outP = vec3(q.x + centerXZ.x, q.y + minY, q.z + centerXZ.y);
 return mix(p, outP, clamp(weight, 0.0, 1.0));
}

void applyProceduralDeform(inout vec3 p, inout vec3 n, inout vec3 tan, uint procIdx) {
 mat4 m0 = bones[procIdx + 0u];
 mat4 m1 = bones[procIdx + 1u];
 float h = max(m1[1].w, 1e-4);
 float eps = clamp(h * 0.002, 1e-4, 1e-2);
 vec3 p0 = evalProceduralDeform(p, m0, m1);
 vec3 dpx = (evalProceduralDeform(p + vec3(eps, 0.0, 0.0), m0, m1) - p0) / eps;
 vec3 dpy = (evalProceduralDeform(p + vec3(0.0, eps, 0.0), m0, m1) - p0) / eps;
 vec3 dpz = (evalProceduralDeform(p + vec3(0.0, 0.0, eps), m0, m1) - p0) / eps;
 mat3 J = mat3(dpx, dpy, dpz);
 vec3 c0 = cross(J[1], J[2]);
 vec3 c1 = cross(J[2], J[0]);
 vec3 c2 = cross(J[0], J[1]);
 float det = dot(J[0], c0);
 mat3 adjT = (det < 0.0) ? mat3(-c0, -c1, -c2) : mat3(c0, c1, c2);
 vec3 nn = adjT * n;
 float nl = length(nn);
 if (nl > 1e-6) n = nn / nl;
 vec3 tt = J * tan;
 float tl = length(tt);
 if (tl > 1e-6) tan = tt / tl;
 p = p0;
}

mat4 deformation() {
 if (morph == 0u) return mat4(0);
 vec4 hdr = bones[morph][0];
 if (hdr.y <= 0.5) return mat4(0);
 return bones[morph + 1u + uint(gl_VertexIndex) - uint(hdr.x)];
}
mat4 skinnedModel() {
 if (palette == 0u) return model;
 mat4 skin = mat4(0);
 for (int i=0; i<4; ++i) {
   if (weights[i]>0) skin += bones[palette+joints[i]]*weights[i];
   if (weights1[i]>0) skin += bones[palette+joints1[i]]*weights1[i];
 }
 return model * (skin / max(dot(weights+weights1,vec4(1)),1e-6));
}
