#version 450

layout(location=0) in vec2 inGrid; // [-0.5, 0.5] in local XZ

layout(location=0) out vec3 outPosWS;     // camera-relative world position
layout(location=1) out vec2 outWaveXZ;    // undisplaced local XZ (relative to waterOrigin) with flow applied
layout(location=2) out vec2 outRippleUv;  // UV into ripple heightfield
layout(location=3) out float outCrest;    // Gerstner steep crest factor
layout(location=4) out float outRippleH;  // vertex ripple height
layout(location=5) out vec2 outEdgeUv;    // normalized [0,1] plane UV for optional fade

layout(set=1,binding=2) uniform sampler2D rippleMap;
layout(set=1,binding=3) uniform WaterUBO {
  mat4 camVP;
  vec4 originTime;      // xyz = waterOrigin - camPos, w = time
  vec4 sizeFlow;        // xy = size XZ, zw = flowVelXZ (m/s)
  vec4 waveParams;      // x = amplitude, y = wavelength, z = speed, w = steepness
  vec4 windRipple;      // xy = normalized windDir, z = rippleStrength, w = rippleActive (0/1)
  vec4 shallowColor;    // rgb = shallowColor, w = depthAbsorption
  vec4 deepColor;       // rgb = deepColor, w = refractionStrength
  vec4 foamParams;      // x = foamDistance, y = foamStrength, z = reflectivity, w = roughness
  vec4 rippleBounds;    // xy = rippleCenterXZ - camPos.xz, z = rippleWorldSize, w = rippleInvRes
  vec4 dyeBounds;       // xy = dyeCenterXZ - camPos.xz, z = dyeWorldSize, w = dyeActive (0/1)
} w;

const float TWO_PI = 6.283185307;
const float DIR_ANGLES[5]    = float[5](0.0, -0.58, 0.43, -1.12, 0.88);
const float LEN_SCALES[5]    = float[5](1.00, 0.62, 0.37, 0.21, 0.13);
const float AMP_WEIGHTS[5]   = float[5](0.46, 0.26, 0.15, 0.08, 0.05);
const float SPEED_SCALES[5]  = float[5](1.00, 1.18, 1.42, 1.75, 2.15);
const float STEEP_WEIGHTS[5] = float[5](1.00, 0.85, 0.70, 0.55, 0.45);

void main() {
  vec2 localXZ = inGrid * w.sizeFlow.xy;
  vec3 baseRel = w.originTime.xyz + vec3(localXZ.x, 0.0, localXZ.y);
  float time = w.originTime.w;
  vec2 waveXZ = localXZ - w.sizeFlow.zw * time;

  float baseAmp = max(0.0, w.waveParams.x);
  float baseLen = max(0.25, w.waveParams.y);
  float baseSpeed = w.waveParams.z;
  float baseSteep = clamp(w.waveParams.w, 0.0, 0.95);
  vec2 baseDir = w.windRipple.xy;
  float bLen = length(baseDir);
  baseDir = bLen > 1e-5 ? baseDir / bLen : vec2(0.8, 0.6);

  vec3 disp = vec3(0.0);
  float crest = 0.0;

  if (baseAmp > 1e-5) {
    float qArr[5];
    float aArr[5];
    float kArr[5];
    float oArr[5];
    vec2  dArr[5];
    float qSum = 0.0;
    for (int i = 0; i < 5; ++i) {
      float c = cos(DIR_ANGLES[i]);
      float s = sin(DIR_ANGLES[i]);
      dArr[i] = vec2(baseDir.x * c - baseDir.y * s, baseDir.x * s + baseDir.y * c);
      float wl = max(0.15, baseLen * LEN_SCALES[i]);
      float k = TWO_PI / wl;
      float a = baseAmp * AMP_WEIGHTS[i];
      float omega = sqrt(9.81 * k) * baseSpeed * SPEED_SCALES[i];
      float q = (a * k > 1e-5) ? (baseSteep * STEEP_WEIGHTS[i] / (5.0 * a * k)) : 0.0;
      qSum += q * a * k;
      dArr[i] = dArr[i];
      kArr[i] = k;
      aArr[i] = a;
      oArr[i] = omega;
      qArr[i] = q;
    }
    float qScale = qSum > 0.9 ? (0.9 / qSum) : 1.0;
    for (int i = 0; i < 5; ++i) {
      float a = aArr[i];
      if (a <= 1e-6) continue;
      float q = qArr[i] * qScale;
      float phase = kArr[i] * dot(dArr[i], waveXZ) - oArr[i] * time;
      float s = sin(phase);
      float c = cos(phase);
      disp.x += q * a * dArr[i].x * c;
      disp.z += q * a * dArr[i].y * c;
      disp.y += a * s;
      crest += max(0.0, s) * AMP_WEIGHTS[i];
    }
  }

  vec3 posWS = baseRel + disp;

  vec2 rippleUv = (posWS.xz - w.rippleBounds.xy) / max(w.rippleBounds.z, 1e-3) + 0.5;
  float rH = 0.0;
  if (w.windRipple.w > 0.5 && w.windRipple.z > 0.001 &&
      all(greaterThan(rippleUv, vec2(0.01))) && all(lessThan(rippleUv, vec2(0.99)))) {
    vec2 edge = smoothstep(vec2(0.01), vec2(0.08), rippleUv) *
                smoothstep(vec2(0.01), vec2(0.08), vec2(1.0) - rippleUv);
    rH = textureLod(rippleMap, rippleUv, 0.0).r * w.windRipple.z * 0.22 * edge.x * edge.y;
    posWS.y += rH;
  }

  outPosWS = posWS;
  outWaveXZ = waveXZ;
  outRippleUv = rippleUv;
  outCrest = clamp(crest, 0.0, 1.0);
  outRippleH = rH;
  outEdgeUv = inGrid + 0.5;
  gl_Position = w.camVP * vec4(posWS, 1.0);
}
