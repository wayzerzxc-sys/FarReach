#version 450

struct ParticleInstance {
  vec4 posSize;    // xyz = camera-relative world pos, w = size (m)
  vec4 velRot;     // xyz = world velocity (m/s), w = roll rotation (rad)
  vec4 colorAlpha; // rgb = linear RGB * hdrIntensity, w = alpha [0..1]
  vec4 params;     // x = ageNorm, y = softness, z = stretchFactor, w = lighting/distortion
  uvec4 meta;      // x = blend|(align<<4)|(proc<<8)|(texIdx<<16), y = cols|(rows<<16), z = seedBits, w = 0
};

layout(std430, set=1, binding=3) readonly buffer Particles {
  ParticleInstance particles[];
};

layout(push_constant) uniform ParticlePush {
  mat4 camVP;
  vec4 camRight; // xyz = right, w = nearPlane
  vec4 camUp;    // xyz = up, w = time
  vec4 camFwd;   // xyz = forward, w = 0
} pc;

layout(location=0) out vec2 outUv;
layout(location=1) out vec2 outQuadUv;
layout(location=2) flat out vec4 outColorAlpha;
layout(location=3) flat out vec4 outParams;
layout(location=4) flat out uvec4 outMeta;
layout(location=5) out vec3 outRelPos;
layout(location=6) out float outViewZ;

layout(location=7) out vec3 outRadial;

const vec2 kCorners[6] = vec2[6](
  vec2(-1.0, -1.0), vec2( 1.0, -1.0), vec2( 1.0,  1.0),
  vec2(-1.0, -1.0), vec2( 1.0,  1.0), vec2(-1.0,  1.0)
);

void main() {
  ParticleInstance p = particles[gl_InstanceIndex];
  vec2 corner = kCorners[gl_VertexIndex];
  vec2 baseUv = corner * 0.5 + 0.5;
  outQuadUv = baseUv;

  uint alignMode = (p.meta.x >> 4u) & 0xFu;
  float size = max(p.posSize.w, 0.001);
  float halfS = size * 0.5;
  float rot = p.velRot.w;
  float c = cos(rot);
  float s = sin(rot);

  vec3 right = pc.camRight.xyz;
  vec3 up = pc.camUp.xyz;
  vec3 axisX;
  vec3 axisY;

  if (alignMode == 2u) {
    // Horizontal quad on XZ plane (shockwaves, ground ripples, rings)
    axisX = vec3(c, 0.0, s) * halfS;
    axisY = vec3(-s, 0.0, c) * halfS;
  } else if (alignMode == 1u) {
    // Velocity-stretched billboard aligned to view-perpendicular velocity tangent.
    // Buoyant Flame particles strongly bias toward world +Y so they always lick upward
    // with natural wind sway instead of tilting sideways off bark/leaf surface normals.
    uint procTex = (p.meta.x >> 8u) & 0xFFu;
    vec3 vel = p.velRot.xyz;
    float spd = length(vel);
    if (procTex == 4u) {
      vec3 horiz = vec3(vel.x, 0.0, vel.z);
      float hLen = length(horiz);
      float swayScale = min(hLen * 0.22, 0.36);
      vec3 dir = normalize(vec3(hLen > 1e-4 ? (horiz / hLen) * swayScale : vec3(0.0)) +
                           vec3(0.0, 1.0, 0.0));
      vec3 toCam = normalize(-p.posSize.xyz);
      vec3 side = cross(dir, toCam);
      float sideLen = length(side);
      if (sideLen > 1e-4) {
        side /= sideLen;
        float stretch = clamp(1.05 + max(vel.y, 0.0) * max(p.params.z, 0.0) * 0.30, 1.0, 2.4);
        axisX = side * halfS;
        float variation = (p.meta.x >> 16u) == 0u
            ? mix(0.68, 1.08, uintBitsToFloat(p.meta.z)) : 1.0;
        axisY = dir * (halfS * stretch * variation);
      } else {
        axisX = right * halfS;
        axisY = up * (halfS * 1.15);
      }
    } else if ((procTex == 2u || procTex == 7u) && (p.meta.x >> 16u) == 0u) {
      // Project the trail onto the image plane. Keep end-on sparks visible.
      vec2 motion = vec2(dot(vel, right), dot(vel, up));
      float speed = length(motion);
      vec2 tangent = speed > 1e-4 ? motion / speed : vec2(0.0, 1.0);
      axisX = (right * tangent.y - up * tangent.x) * halfS;
      axisY = (right * tangent.x + up * tangent.y) *
              (halfS + min(speed * max(p.params.z, 0.0) * 0.018, size * 5.0));
    } else if (spd > 0.05) {
      vec3 dir = vel / spd;
      vec3 toCam = normalize(-p.posSize.xyz);
      vec3 side = cross(dir, toCam);
      float sideLen = length(side);
      if (sideLen > 1e-4) {
        side /= sideLen;
        float stretch = 1.0 + spd * max(p.params.z, 0.0) * 0.35;
        axisX = side * halfS;
        axisY = dir * (halfS * stretch);
      } else {
        axisX = (right * c + up * s) * halfS;
        axisY = (-right * s + up * c) * halfS;
      }
    } else {
      axisX = (right * c + up * s) * halfS;
      axisY = (-right * s + up * c) * halfS;
    }
  } else {
    // Camera-facing billboard with roll rotation
    axisX = (right * c + up * s) * halfS;
    axisY = (-right * s + up * c) * halfS;
  }

  outRadial = normalize(axisX) * corner.x + normalize(axisY) * corner.y;
  // Anchor new flame sheets near the source, then let their tails detach.
  float lift = 0.0;
  if (alignMode == 1u && (p.meta.x >> 8u) == 4u)
    lift = 0.65 * (1.0 - smoothstep(0.0, 0.48, p.params.x));
  vec3 relPos = p.posSize.xyz + axisX * corner.x + axisY * (corner.y + lift);
  outRelPos = relPos;
  outViewZ = dot(relPos, pc.camFwd.xyz);

  // Flipbook UV slicing
  uint cols = max(p.meta.y & 0xFFFFu, 1u);
  uint rows = max((p.meta.y >> 16u) & 0xFFFFu, 1u);
  uint totalFrames = cols * rows;
  vec2 uv = vec2(baseUv.x, 1.0 - baseUv.y);
  if (totalFrames > 1u) {
    uint frame = min(uint(floor(clamp(p.params.x, 0.0, 0.9999) * float(totalFrames))), totalFrames - 1u);
    uint fx = frame % cols;
    uint fy = frame / cols;
    uv = (uv + vec2(float(fx), float(fy))) / vec2(float(cols), float(rows));
  }
  outUv = uv;

  outColorAlpha = p.colorAlpha;
  outParams = p.params;
  outMeta = p.meta;

  gl_Position = pc.camVP * vec4(relPos, 1.0);
}
