#include <FarReach.hpp>
#include <Game.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace fr;

namespace {
void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

Object makeStaticBox(const char *name, glm::dvec3 pos, glm::vec3 size,
                     bool trigger = false) {
  Object o;
  o.name = name;
  o.body = Body::Static;
  o.collider = Collider::Box;
  o.pos = pos;
  o.size = size;
  o.trigger = trigger;
  return o;
}

glm::vec2 octEncodeCpu(const glm::vec3 &d) {
  const float s = std::abs(d.x) + std::abs(d.y) + std::abs(d.z);
  glm::vec2 p = s > 1e-6f ? glm::vec2(d.x, d.y) / s : glm::vec2(0.f);
  if (d.z < 0.f) {
    const float sx = p.x >= 0.f ? 1.f : -1.f;
    const float sy = p.y >= 0.f ? 1.f : -1.f;
    p = {(1.f - std::abs(p.y)) * sx, (1.f - std::abs(p.x)) * sy};
  }
  return p * 0.5f + 0.5f;
}

// Bilinear octahedral moment fetch with Majercik 2019 1-px gutter wrap.
glm::vec2 sampleOctMomentsBilinear(const ProbeVolumeData &d, size_t flatProbe,
                                   const glm::vec2 &octUv) {
  const int N = d.depthOctRes;
  const size_t bins = size_t(N * N);
  const glm::vec2 *tile = &d.depthMoments[flatProbe * bins];
  if (tile[0].x < 0.f)
    return {-1.f, 0.f};
  auto fetchGutter = [&](int lx, int ly) -> glm::vec2 {
    // lx, ly in [0, N+1]; interior is [1, N].
    if (lx >= 1 && lx <= N && ly >= 1 && ly <= N)
      return tile[size_t((ly - 1) * N + (lx - 1))];
    if (ly == 0 && lx >= 1 && lx <= N)
      return tile[size_t(N - lx)];
    if (ly == N + 1 && lx >= 1 && lx <= N)
      return tile[size_t((N - 1) * N + (N - lx))];
    if (lx == 0 && ly >= 1 && ly <= N)
      return tile[size_t((N - ly) * N)];
    if (lx == N + 1 && ly >= 1 && ly <= N)
      return tile[size_t((N - ly) * N + (N - 1))];
    if (lx == 0 && ly == 0)
      return tile[size_t((N - 1) * N + (N - 1))];
    if (lx == N + 1 && ly == 0)
      return tile[size_t((N - 1) * N)];
    if (lx == 0 && ly == N + 1)
      return tile[size_t(N - 1)];
    return tile[0];
  };
  const glm::vec2 local =
      glm::vec2(1.f) + glm::clamp(octUv, 0.f, 1.f) * float(N) - glm::vec2(0.5f);
  const int x0 = std::clamp(int(std::floor(local.x)), 0, N);
  const int y0 = std::clamp(int(std::floor(local.y)), 0, N);
  const float tx = std::clamp(local.x - float(x0), 0.f, 1.f);
  const float ty = std::clamp(local.y - float(y0), 0.f, 1.f);
  const glm::vec2 m00 = fetchGutter(x0, y0);
  const glm::vec2 m10 = fetchGutter(x0 + 1, y0);
  const glm::vec2 m01 = fetchGutter(x0, y0 + 1);
  const glm::vec2 m11 = fetchGutter(x0 + 1, y0 + 1);
  return glm::mix(glm::mix(m00, m10, tx), glm::mix(m01, m11, tx), ty);
}

// Mirrors the shader's 8-corner DDGI gather (trilinear + normal wrap + bilinear Chebyshev + dark fallback).
glm::vec4 sampleProbeDDGI(const ProbeVolumeData &d, glm::dvec3 pos,
                          const glm::vec3 &geomN, const glm::vec3 &viewDir) {
  const glm::vec3 minCorner = glm::vec3(d.center - 0.5 * glm::dvec3(d.size));
  const glm::vec3 cellSize = d.size / glm::vec3(d.dims);
  const float minStep = std::min({cellSize.x, cellSize.y, cellSize.z});
  const glm::vec3 samplePos =
      glm::vec3(pos) + geomN * std::min(0.12f, minStep * 0.08f) + viewDir * 0.04f;
  const glm::vec3 puv = (samplePos - minCorner) / d.size;
  const glm::vec3 gridF =
      glm::clamp(puv * glm::vec3(d.dims) - 0.5f, glm::vec3(0.f),
                 glm::max(glm::vec3(d.dims - glm::ivec3(1)), glm::vec3(0.f)));
  const glm::ivec3 baseIdx = glm::ivec3(glm::floor(gridF));
  const glm::vec3 alpha = gridF - glm::vec3(baseIdx);
  const int octRes = d.depthOctRes;
  const bool hasDepth =
      octRes > 0 && d.depthMoments.size() ==
                        size_t(d.dims.x * d.dims.y * d.dims.z) *
                            size_t(octRes * octRes);

  glm::vec4 sumVal(0.f);
  float sumW = 0.f;
  float chebSumW = 0.f;

  for (int i = 0; i < 8; ++i) {
    const glm::ivec3 off(i & 1, (i >> 1) & 1, (i >> 2) & 1);
    const glm::ivec3 pIdx = glm::min(baseIdx + off, d.dims - glm::ivec3(1));
    const size_t flat =
        size_t(pIdx.x) +
        size_t(d.dims.x) * (size_t(pIdx.y) + size_t(d.dims.y) * size_t(pIdx.z));
    const glm::vec3 probePosW = minCorner + (glm::vec3(pIdx) + 0.5f) * cellSize;
    const glm::vec3 toProbe = probePosW - samplePos;
    const float distToProbe = glm::length(toProbe);
    const glm::vec3 dirToProbe =
        distToProbe > 1e-5f ? (toProbe / distToProbe) : geomN;

    float chebW = 1.f;
    if (hasDepth) {
      const glm::vec2 octUv = octEncodeCpu(-dirToProbe);
      const glm::vec2 m = sampleOctMomentsBilinear(d, flat, octUv);
      if (m.x < 0.f)
        continue;
      if (distToProbe > m.x) {
        const float var = std::clamp(m.y - m.x * m.x, 0.02f, 0.08f);
        const float md = distToProbe - m.x;
        const float p = var / (var + md * md);
        chebW = std::clamp(p * p * p, 0.f, 1.f);
        constexpr float crush = 0.2f;
        if (chebW < crush)
          chebW *= (chebW * chebW) / (crush * crush);
        chebW *= glm::smoothstep(0.02f, 0.12f, chebW);
      }
    }
    if (chebW <= 0.f)
      continue;
    const glm::vec4 pData = d.texels[flat];
    const glm::vec3 tri =
        glm::mix(glm::vec3(1.f) - alpha, alpha, glm::vec3(off));
    const float wTri = tri.x * tri.y * tri.z;
    chebSumW += wTri * chebW;
    const float wrapN = (glm::dot(dirToProbe, geomN) + 1.f) * 0.5f;
    const float wNorm = wrapN * wrapN + 0.001f;
    const float w = wTri * wNorm * chebW;
    if (w > 1e-5f) {
      sumVal += pData * w;
      sumW += w;
    }
  }
  const float visGate = glm::smoothstep(0.f, 0.06f, chebSumW);
  return sumW > 1e-5f ? (sumVal / sumW) * visGate : glm::vec4(0.f);
}

glm::vec4 sampleProbeTrilinear(const ProbeVolumeData &d, glm::dvec3 worldPos) {
  const glm::dvec3 minCorner = d.center - 0.5 * glm::dvec3(d.size);
  const glm::dvec3 uvw = (worldPos - minCorner) / glm::dvec3(d.size);
  const glm::vec3 f = glm::clamp(glm::vec3(uvw) * glm::vec3(d.dims) - 0.5f,
                                 glm::vec3(0.f),
                                 glm::vec3(d.dims - glm::ivec3(1)));
  const glm::ivec3 i0 = glm::ivec3(glm::floor(f));
  const glm::ivec3 i1 = glm::min(i0 + glm::ivec3(1), d.dims - glm::ivec3(1));
  const glm::vec3 t = f - glm::vec3(i0);
  auto at = [&](int x, int y, int z) -> glm::vec4 {
    const size_t idx =
        size_t(x) + size_t(d.dims.x) * (size_t(y) + size_t(d.dims.y) * size_t(z));
    return d.texels[idx];
  };
  auto lerpZ = [&](int z) {
    const glm::vec4 x00 = glm::mix(at(i0.x, i0.y, z), at(i1.x, i0.y, z), t.x);
    const glm::vec4 x10 = glm::mix(at(i0.x, i1.y, z), at(i1.x, i1.y, z), t.x);
    return glm::mix(x00, x10, t.y);
  };
  return glm::mix(lerpZ(i0.z), lerpZ(i1.z), t.z);
}
} // namespace

int main(int argc, char **argv) try {
  const bool runValidation =
      argc > 1 && std::string_view(argv[1]) == "--validation";

  // Hollow DarkRoom_Test geometry:
  // Exterior: 5.2 (X) x 3.2 (Y) x 6.4 (Z), wall thickness 0.28 m
  // Doorway on +Z face centered at X=0: width 2.4 m, height 2.5 m
  constexpr double W = 5.2;
  constexpr double L = 6.4;
  constexpr double H = 3.2;
  constexpr double T = 0.28;
  constexpr double DW = 2.4;
  constexpr double DH = 2.5;
  constexpr double sideW = (W - DW) * 0.5;
  constexpr double lintelH = H - DH;

  std::vector<Object> objs;
  // Giant flat ground plane (must be excluded from AABB framing, but hit by rays).
  objs.push_back(makeStaticBox("Ground Collider", {0, -0.5, 0}, {600, 1, 600}));
  // Back wall (-Z)
  objs.push_back(makeStaticBox("BackWall", {0, H * 0.5, -L * 0.5 + T * 0.5},
                               {float(W), float(H), float(T)}));
  // Left & Right walls
  objs.push_back(makeStaticBox("LeftWall", {-W * 0.5 + T * 0.5, H * 0.5, 0},
                               {float(T), float(H), float(L)}));
  objs.push_back(makeStaticBox("RightWall", {W * 0.5 - T * 0.5, H * 0.5, 0},
                               {float(T), float(H), float(L)}));
  // Ceiling
  objs.push_back(makeStaticBox("Ceiling", {0, H - T * 0.5, 0},
                               {float(W), float(T), float(L)}));
  // Front wall (+Z) with doorway opening
  objs.push_back(makeStaticBox(
      "FrontLeft", {-(DW * 0.5 + sideW * 0.5), H * 0.5, L * 0.5 - T * 0.5},
      {float(sideW), float(H), float(T)}));
  objs.push_back(makeStaticBox(
      "FrontRight", {DW * 0.5 + sideW * 0.5, H * 0.5, L * 0.5 - T * 0.5},
      {float(sideW), float(H), float(T)}));
  objs.push_back(makeStaticBox(
      "FrontLintel", {0, DH + lintelH * 0.5, L * 0.5 - T * 0.5},
      {float(DW), float(lintelH), float(T)}));
  // Trigger in doorway & dynamic box inside must be ignored by static baker.
  objs.push_back(
      makeStaticBox("DoorTrigger", {0, 1.2, L * 0.5}, {2.2f, 2.2f, 0.5f}, true));
  Object dyn;
  dyn.name = "Crate";
  dyn.body = Body::Dynamic;
  dyn.collider = Collider::Box;
  dyn.pos = {0, 1.2, 0};
  dyn.size = {1.f, 1.f, 1.f};
  objs.push_back(dyn);

  Camera cam;
  cam.position = {0, 1.6, 8};
  Game game(std::move(objs), cam, [](auto line) { puts(line.c_str()); });
  Environment env;
  game.setEnvState(env, 0.f, 45.f, 4.5f, 1.f, true);

  // Verify default state before bake.
  expect(!game.probeVolumeStats().valid, "Probes should not auto-bake in Game()");

  const bool ok = game.bakeProbeVolume(1.5f, 32);
  expect(ok, "bakeProbeVolume failed on hollow room");
  const auto st = game.probeVolumeStats();
  const auto &data = game.probeVolumeData();
  expect(st.valid && data.enabled, "Probe volume stats should be valid");
  expect(st.dims.x > 0 && st.dims.x <= 64 && st.dims.y > 0 && st.dims.y <= 32 &&
             st.dims.z > 0 && st.dims.z <= 64,
         "Probe dims out of bounds");
  expect(st.validProbes > 0, "Expected valid probes");
  expect(data.size.x < 30.f && data.size.z < 30.f,
         "Huge ground collider should be excluded from probe volume framing");

  for (const auto &t : data.texels) {
    expect(std::isfinite(t.r) && std::isfinite(t.g) && std::isfinite(t.b) &&
               std::isfinite(t.a),
           "Probe texel contains NaN/Inf");
    expect(t.a >= 0.f && t.a <= 1.001f, "skyVis out of [0,1]");
  }

  const glm::vec4 aboveRoof = sampleProbeTrilinear(data, {0.0, 4.5, 0.0});
  const glm::vec4 outsideHigh = sampleProbeTrilinear(data, {0.0, 3.9, 4.2});
  const glm::vec4 outsideNearWall = sampleProbeTrilinear(data, {0.0, 1.5, 4.2});
  const glm::vec4 doorway = sampleProbeTrilinear(data, {0.0, 1.25, L * 0.5 - T * 0.5});
  const glm::vec4 nearDoor = sampleProbeTrilinear(data, {0.0, 1.2, 2.0});
  const glm::vec4 deepInside = sampleProbeTrilinear(data, {0.0, 1.4, -2.0});

  auto lum = [](glm::vec3 c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
  };
  printf("GI ProbeVolume %dx%dx%d (size %.2fx%.2fx%.2f, valid %d, bake %.2f ms)\n",
         st.dims.x, st.dims.y, st.dims.z, st.size.x, st.size.y, st.size.z,
         st.validProbes, st.bakeMs);
  printf("  aboveRoof:       skyVis=%.3f bounce=%.4f\n", aboveRoof.a, lum(aboveRoof));
  printf("  outsideHigh:     skyVis=%.3f bounce=%.4f\n", outsideHigh.a, lum(outsideHigh));
  printf("  outsideNearWall: skyVis=%.3f bounce=%.4f\n", outsideNearWall.a, lum(outsideNearWall));
  printf("  doorway:         skyVis=%.3f bounce=%.4f\n", doorway.a, lum(doorway));
  printf("  nearDoor:        skyVis=%.3f bounce=%.4f\n", nearDoor.a, lum(nearDoor));
  printf("  deepInside:      skyVis=%.3f bounce=%.4f\n", deepInside.a, lum(deepInside));

  expect(aboveRoof.a > 0.85f, "Above roof skyVis must be > 0.85");
  expect(outsideHigh.a > 0.85f, "Outside above-wall skyVis must be > 0.85");
  expect(outsideNearWall.a > 0.50f && outsideNearWall.a < 0.85f,
         "Probe 1m in front of 5.2x3.2m wall should have partial skyVis");
  expect(deepInside.a < 0.12f, "Deep inside DarkRoom must have skyVis < 0.12");
  expect(doorway.a > 0.10f && doorway.a < 0.80f,
         "Doorway skyVis must lie in (0.10, 0.80)");
  expect(lum(nearDoor) > lum(deepInside),
         "Near-doorway bounce irradiance should exceed deep back wall");

  expect(data.depthOctRes == 8 &&
             data.depthMoments.size() ==
                 size_t(data.dims.x * data.dims.y * data.dims.z) * 64u,
         "Expected 8x8 octahedral DDGI depth moments");
  for (const auto &m : data.depthMoments)
    expect(std::isfinite(m.x) && std::isfinite(m.y),
           "Depth moment contains NaN/Inf");

  // ── Regression 2 (CPU): Back lower corners must NOT leak exterior light through thin walls/floor ──
  const glm::dvec3 backLeftCorner{-W * 0.5 + T + 0.15, 0.15, -L * 0.5 + T + 0.15};
  const glm::dvec3 backRightCorner{W * 0.5 - T - 0.15, 0.15, -L * 0.5 + T + 0.15};
  const glm::vec4 cornerTriL = sampleProbeTrilinear(data, backLeftCorner);
  const glm::vec4 cornerDdgiL = sampleProbeDDGI(
      data, backLeftCorner, glm::normalize(glm::vec3(1.f, 1.f, 1.f)),
      glm::normalize(glm::vec3(0.4f, 0.3f, 0.85f)));
  const glm::vec4 cornerDdgiR = sampleProbeDDGI(
      data, backRightCorner, glm::normalize(glm::vec3(-1.f, 1.f, 1.f)),
      glm::normalize(glm::vec3(-0.4f, 0.3f, 0.85f)));
  printf("  cornerBL:        trilinear=%.3f -> ddgi=%.3f bounce=%.4f\n",
         cornerTriL.a, cornerDdgiL.a, lum(cornerDdgiL));
  printf("  cornerBR:        ddgi=%.3f bounce=%.4f\n",
         cornerDdgiR.a, lum(cornerDdgiR));
  // Verify every exterior probe adjacent to back-left corner is strictly occluded by Chebyshev!
  {
    const glm::vec3 minCorner = glm::vec3(data.center - 0.5 * glm::dvec3(data.size));
    const glm::vec3 cellSize = data.size / glm::vec3(data.dims);
    const glm::vec3 puv = (glm::vec3(backLeftCorner) - minCorner) / data.size;
    const glm::vec3 gridF = glm::clamp(
        puv * glm::vec3(data.dims) - 0.5f, glm::vec3(0.f),
        glm::max(glm::vec3(data.dims - glm::ivec3(1)), glm::vec3(0.f)));
    const glm::ivec3 baseIdx = glm::ivec3(glm::floor(gridF));
    const size_t octBins = size_t(data.depthOctRes * data.depthOctRes);
    int extTotal = 0, extBlocked = 0;
    for (int i = 0; i < 8; ++i) {
      const glm::ivec3 pIdx =
          glm::min(baseIdx + glm::ivec3(i & 1, (i >> 1) & 1, (i >> 2) & 1),
                   data.dims - glm::ivec3(1));
      const size_t flat = size_t(pIdx.x) + size_t(data.dims.x) * (size_t(pIdx.y) + size_t(data.dims.y) * size_t(pIdx.z));
      const glm::vec3 pW = minCorner + (glm::vec3(pIdx) + 0.5f) * cellSize;
      const glm::vec3 toP = pW - glm::vec3(backLeftCorner);
      const float dist = glm::length(toP);
      const glm::vec2 octUv = octEncodeCpu(-toP / std::max(dist, 1e-5f));
      const glm::vec2 m = sampleOctMomentsBilinear(data, flat, octUv);
      float cheb = 1.f;
      if (m.x < 0.f) {
        cheb = 0.f;
      } else if (dist > m.x) {
        const float var = std::clamp(m.y - m.x * m.x, 0.02f, 0.08f);
        const float md = dist - m.x;
        const float p = var / (var + md * md);
        cheb = std::clamp(p * p * p, 0.f, 1.f);
        if (cheb < 0.2f)
          cheb *= (cheb * cheb) / 0.04f;
      }
      const bool isExterior = (pW.x < -W * 0.5 || pW.z < -L * 0.5 || pW.y < 0.0);
      printf("    BL probe(%d,%d,%d) %s skyVis=%.3f dist=%.2f m=(%.2f,%.2f) cheb=%.4f\n",
             pIdx.x, pIdx.y, pIdx.z, isExterior ? "EXT" : "INT",
             data.texels[flat].a, dist, m.x, m.y, cheb);
      if (isExterior)
        extTotal++;
      if (isExterior && cheb < 0.05f)
        extBlocked++;
    }
    expect(extBlocked >= extTotal - 1,
           "Too many exterior probes leaked past DDGI Chebyshev");
  }
  expect(cornerDdgiL.a < 0.08f && cornerDdgiR.a < 0.08f,
         "Back lower corners leaked skyVis through thin walls/floor");

  // ── Regression 3 (CPU): Convex body inside room near thin wall & doorway must NOT jump outdoors ──
  const glm::dvec3 charNearWall{W * 0.5 - T - 0.35, 1.2, 2.0};
  const float maxCell = std::max({data.size.x / data.dims.x,
                                  data.size.y / data.dims.y,
                                  data.size.z / data.dims.z});
  const glm::vec4 oldWallJump = sampleProbeTrilinear(
      data, charNearWall + glm::dvec3(maxCell * 0.45, 0.0, 0.0));
  const glm::vec4 newWallSample = sampleProbeDDGI(
      data, charNearWall, glm::vec3(1.f, 0.f, 0.f), glm::vec3(-1.f, 0.f, 0.f));
  const glm::vec4 newDoorFacing = sampleProbeDDGI(
      data, {0.9, 1.2, 2.0}, glm::vec3(0.f, 0.f, 1.f), glm::vec3(-0.3f, 0.f, -0.95f));
  printf("  charNearWall:    oldJump(+%.2fm)=%.3f -> ddgi=%.3f (doorFacing=%.3f)\n",
         maxCell * 0.45, oldWallJump.a, newWallSample.a, newDoorFacing.a);
  expect(newWallSample.a < 0.25f,
         "Convex body near thin wall jumped outside to daylight skyVis");
  expect(newDoorFacing.a < 0.45f,
         "Convex body inside room near doorway jumped outside to daylight skyVis");

  // ── Regression 4 (CPU): Scan back-wall/ceiling seam & right doorway jamb for spikes ──
  {
    const glm::vec3 seamN = glm::normalize(glm::vec3(0.f, -0.7f, 0.7f));
    const glm::vec3 seamV = glm::vec3(0.f, -0.3f, 0.95f);
    float seamMax = 0.f, seamMaxStep = 0.f, prev = -1.f;
    for (int i = 0; i <= 20; ++i) {
      const double x = glm::mix(-W * 0.5 + T + 0.12, W * 0.5 - T - 0.12, double(i) / 20.0);
      const glm::vec4 s =
          sampleProbeDDGI(data, {x, H - T - 0.10, -L * 0.5 + T + 0.10}, seamN, seamV);
      seamMax = std::max(seamMax, s.a);
      if (prev >= 0.f)
        seamMaxStep = std::max(seamMaxStep, std::abs(s.a - prev));
      prev = s.a;
    }
    // Right doorway jamb (inner side, facing -Z toward room interior).
    float jambMax = 0.f, jambMaxStep = 0.f;
    prev = -1.f;
    for (int i = 0; i <= 16; ++i) {
      const double y = glm::mix(0.20, DH - 0.10, double(i) / 16.0);
      const glm::vec4 s = sampleProbeDDGI(
          data, {DW * 0.5 + 0.12, y, L * 0.5 - T - 0.12},
          glm::vec3(0.f, 0.f, -1.f), glm::vec3(-0.3f, 0.f, -0.95f));
      jambMax = std::max(jambMax, s.a);
      if (prev >= 0.f)
        jambMaxStep = std::max(jambMaxStep, std::abs(s.a - prev));
      prev = s.a;
    }
    printf("  seamScan:        maxSkyVis=%.3f maxStep=%.3f | jambScan: maxSkyVis=%.3f maxStep=%.3f\n",
           seamMax, seamMaxStep, jambMax, jambMaxStep);
    expect(seamMax < 0.10f && seamMaxStep < 0.05f,
           "Ceiling/back-wall seam has a bright spike or discontinuity");
    expect(jambMax < 0.45f && jambMaxStep < 0.12f,
           "Doorway jamb scan has a bright jump or discontinuity");
  }

  if (runValidation) {
    Engine engine({640, 360, false, true, true});
    auto makeQuad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                        glm::vec3 n, glm::vec3 col) {
      std::vector<Vertex> verts = {
          {a, n, col}, {b, n, col}, {c, n, col}, {d, n, col}};
      std::vector<uint32_t> inds = {0, 1, 2, 0, 2, 3};
      return engine.upload(verts, inds);
    };
    const glm::vec3 white{0.8f, 0.8f, 0.8f};
    const float ix = float(W * 0.5 - T);
    const float iz = float(-L * 0.5 + T);
    const float ih = float(H - T);
    const float izF = float(L * 0.5 - T);
    Mesh backWallM = makeQuad({-ix, 0, iz}, {ix, 0, iz}, {ix, ih, iz},
                              {-ix, ih, iz}, {0, 0, 1}, white);
    Mesh leftWallM = makeQuad({-ix, 0, izF}, {-ix, 0, iz}, {-ix, ih, iz},
                              {-ix, ih, izF}, {1, 0, 0}, white);
    Mesh rightWallM = makeQuad({ix, 0, iz}, {ix, 0, izF}, {ix, ih, izF},
                               {ix, ih, iz}, {-1, 0, 0}, white);
    Mesh floorM = makeQuad({-ix, 0, izF}, {ix, 0, izF}, {ix, 0, iz},
                           {-ix, 0, iz}, {0, 1, 0}, white);
    std::vector<Draw> roomDraws = {{backWallM}, {leftWallM}, {rightWallM}, {floorM}};

    engine.setEnvironment(env);
    Lighting l;
    sunlight(l, 0.f, 45.f, 0.f, false, env.sunColor); // Ambient-only to isolate skyVis & corner leaks.
    l.sky = {0.45f, 0.55f, 0.70f};
    l.ground = {0.18f, 0.15f, 0.12f};
    engine.setLighting(l);
    Camera testCam;
    testCam.position = {0, 1.4, 1.0};

    // 1. Render with fallback 1x1x1 (no probes => full sky ambient)
    auto fFallback = engine.render(testCam, roomDraws, true);
    fFallback = engine.render(testCam, roomDraws, true);
    // 2. Upload baked probes (with 4x4 octahedral DDGI depth moments) & capture full room view
    engine.setProbeVolume(data);
    engine.render(testCam, roomDraws, true);
    std::vector<uint8_t> roomPixels;
    engine.setCapture(&roomPixels);
    auto fProbed = engine.render(testCam, roomDraws, true);
    engine.setCapture(nullptr);
    printf("  GPU center pixel: fallback=(%u,%u,%u) darkRoom=(%u,%u,%u)\n",
           fFallback.centerPixel.r, fFallback.centerPixel.g, fFallback.centerPixel.b,
           fProbed.centerPixel.r, fProbed.centerPixel.g, fProbed.centerPixel.b);
    expect(fProbed.centerPixel.r < fFallback.centerPixel.r &&
               fProbed.centerPixel.b < fFallback.centerPixel.b,
           "Baked probes must darken ambient inside DarkRoom_Test");

    // Check actual back-left and back-right lower corners in the rendered framebuffer!
    const auto [fbW, fbH] = engine.extent();
    expect(roomPixels.size() == size_t(fbW) * size_t(fbH) * 4u,
           "Room capture size mismatch");
    auto sampleLumAt = [&](int px, int py) {
      px = std::clamp(px, 0, int(fbW) - 1);
      py = std::clamp(py, 0, int(fbH) - 1);
      const size_t o = (size_t(py) * size_t(fbW) + size_t(px)) * 4u;
      return 0.2126f * roomPixels[o] + 0.7152f * roomPixels[o + 1] +
             0.0722f * roomPixels[o + 2];
    };
    auto projectToPixel = [&](glm::dvec3 wp) -> glm::ivec2 {
      const float aspect = float(fbW) / float(fbH);
      const glm::mat4 vp =
          cameraProjection(testCam, aspect) * cameraViewMatrix(testCam);
      const glm::vec4 clip = vp * glm::vec4(glm::vec3(wp - testCam.position), 1.f);
      const glm::vec2 ndc = glm::vec2(clip) / std::max(clip.w, 1e-5f);
      return {int((ndc.x * 0.5f + 0.5f) * float(fbW)),
              int((ndc.y * 0.5f + 0.5f) * float(fbH))};
    };
    const glm::ivec2 pxCenter = projectToPixel({0.0, 1.4, iz});
    const glm::ivec2 pxCornerL = projectToPixel({-ix + 0.08, 0.08, iz + 0.08});
    const glm::ivec2 pxCornerR = projectToPixel({ix - 0.08, 0.08, iz + 0.08});
    const glm::ivec2 pxTopL = projectToPixel({-ix + 0.08, ih - 0.08, iz + 0.08});
    const glm::ivec2 pxTopR = projectToPixel({ix - 0.08, ih - 0.08, iz + 0.08});
    const float lumCenter = sampleLumAt(pxCenter.x, pxCenter.y);
    const float lumCornerL = sampleLumAt(pxCornerL.x, pxCornerL.y);
    const float lumCornerR = sampleLumAt(pxCornerR.x, pxCornerR.y);
    const float lumTopL = sampleLumAt(pxTopL.x, pxTopL.y);
    const float lumTopR = sampleLumAt(pxTopR.x, pxTopR.y);
    // Scan the entire projected interior back-wall rectangle (including ceiling seam & corners).
    float maxWallLum = 0.f;
    float maxWallJump = 0.f;
    int minX = std::max(0, std::min(pxCornerL.x, pxTopL.x) + 1);
    int maxX = std::min(int(fbW) - 1, std::max(pxCornerR.x, pxTopR.x) - 1);
    int minY = std::max(0, std::min(pxTopL.y, pxTopR.y) + 1);
    int maxY = std::min(int(fbH) - 1, std::max(pxCornerL.y, pxCornerR.y) - 1);
    for (int py = minY; py <= maxY; py += 2) {
      float prevL = -1.f;
      for (int px = minX; px <= maxX; px += 2) {
        const float lv = sampleLumAt(px, py);
        maxWallLum = std::max(maxWallLum, lv);
        if (prevL >= 0.f)
          maxWallJump = std::max(maxWallJump, std::abs(lv - prevL));
        prevL = lv;
      }
    }
    printf("  GPU room lum:    center=%.1f BL=%.1f BR=%.1f TL=%.1f TR=%.1f maxWall=%.1f maxJump=%.1f\n",
           lumCenter, lumCornerL, lumCornerR, lumTopL, lumTopR, maxWallLum, maxWallJump);
    expect(lumCornerL <= lumCenter + 12.f && lumCornerR <= lumCenter + 12.f &&
               lumTopL <= lumCenter + 12.f && lumTopR <= lumCenter + 12.f,
           "Back corner leaked bright outdoor light through walls/floor");
    expect(maxWallLum <= lumCenter + 18.f && maxWallJump <= 14.f,
           "Interior back wall has a sharp triangular/stairstep light spike");

    // 3. Regression 1 (GPU): Skin SSS backLit/fuzz must be strictly ZERO when sunVis == 0!
    {
      auto skinMat = std::make_shared<Material>();
      skinMat->baseColor = {0.9f, 0.72f, 0.62f};
      skinMat->roughness = 0.5f;
      skinMat->sss = 1.0f;
      MeshData skinData;
      skinData.material = skinMat;
      // Tilted normal facing slightly away from camera & sun so backLit/fuzz peak strongly.
      const glm::vec3 skN = glm::normalize(glm::vec3(0.92f, 0.0f, 0.39f));
      skinData.vertices = {
          {{-1.f, -1.f, 0.f}, skN, {1.f, 1.f, 1.f}},
          {{1.f, -1.f, 0.f}, skN, {1.f, 1.f, 1.f}},
          {{1.f, 1.f, 0.f}, skN, {1.f, 1.f, 1.f}},
          {{-1.f, 1.f, 0.f}, skN, {1.f, 1.f, 1.f}}};
      skinData.indices = {0, 1, 2, 0, 2, 3};
      Mesh skinMesh = engine.upload(skinData);
      // Double-sided giant blocker sitting between the skin mesh and the sun so sunVis == 0.
      auto blockerMat = std::make_shared<Material>();
      blockerMat->baseColor = {0.1f, 0.1f, 0.1f};
      blockerMat->doubleSided = true;
      MeshData blockerData;
      blockerData.material = blockerMat;
      blockerData.vertices = {
          {{-10, -10, 0}, {0, 0, -1}, {1, 1, 1}},
          {{-10, 10, 0}, {0, 0, -1}, {1, 1, 1}},
          {{10, 10, 0}, {0, 0, -1}, {1, 1, 1}},
          {{10, -10, 0}, {0, 0, -1}, {1, 1, 1}}};
      blockerData.indices = {0, 1, 2, 0, 2, 3};
      Mesh blocker = engine.upload(blockerData);
      Draw skinDraw{skinMesh, {0.0, 1.4, -2.0}};
      Draw blockerDraw{blocker, {0.0, 1.4, -5.0}};
      std::vector<Draw> skinDraws = {skinDraw, blockerDraw};

      Lighting sunL;
      sunlight(sunL, 180.f, 0.f, 10.f, true, {1.f, 0.95f, 0.85f}); // Sun directly behind blocker (-Z)
      sunL.sky = {0.f, 0.f, 0.f};
      sunL.ground = {0.f, 0.f, 0.f};
      sunL.shadowRadius = 25.f;
      Environment darkEnv = env;
      darkEnv.iblIntensity = 0.f;
      darkEnv.bloom = false;
      engine.setEnvironment(darkEnv);
      engine.setLighting(sunL);
      engine.clearProbeVolume();
      auto fSkin = engine.render(testCam, skinDraws, true);
      fSkin = engine.render(testCam, skinDraws, true);
      printf("  GPU skin (sunVis=0): (%u,%u,%u)\n",
             fSkin.centerPixel.r, fSkin.centerPixel.g, fSkin.centerPixel.b);
      expect(fSkin.centerPixel.r <= 2 && fSkin.centerPixel.g <= 2 &&
                 fSkin.centerPixel.b <= 2,
             "Skin backLit/fuzz leaked direct sunlight through occluded wall");
      engine.release(skinMesh);
      engine.release(blocker);

      // Restore lighting & probes for the remaining lifecycle checks.
      engine.setEnvironment(env);
      engine.setLighting(l);
      engine.setProbeVolume(data);
    }

    // 4. Hot-replace probe volume without vkDeviceWaitIdle (tests deferred image retire)
    engine.setProbeVolume(data);
    engine.render(testCam, roomDraws, true);
    engine.render(testCam, roomDraws, true);
    // 5. Test RenderTarget descriptor set binding=10 & 11
    auto rt = engine.createRenderTarget(128, 128);
    expect(bool(rt), "createRenderTarget failed");
    expect(engine.renderToTarget(rt.id, testCam, roomDraws),
           "renderToTarget with probes failed");
    // 6. Test SplitView descriptor set binding=10 & 11
    CameraView views[2] = {{testCam, 0, 0, 320, 360, true},
                           {testCam, 320, 0, 320, 360, true}};
    engine.renderSplit(views, roomDraws, true);
    // 7. Clear back to fallback & render again
    engine.clearProbeVolume();
    engine.render(testCam, roomDraws, true);
    auto fCleared = engine.render(testCam, roomDraws, true);
    expect(fCleared.centerPixel == fFallback.centerPixel,
           "clearProbeVolume must restore fallback pixel-for-pixel");
    engine.destroyRenderTarget(rt.id);
    for (Mesh m : {backWallM, leftWallM, rightWallM, floorM})
      engine.release(m);
    engine.waitIdle();
    printf("Vulkan validation probe pass OK\n");
  }

  game.clearProbeVolume();
  expect(!game.probeVolumeStats().valid, "clearProbeVolume should invalidate stats");

  // ── Regression 5: 132°-rotated DarkRoom_Test inside a >5000-probe city grid ──
  // Reproduces the exact bug where (a) all 8 cell corners lie outside an acute
  // rotated floor corner and (b) total > 4000 previously downgraded depthOctRes to 4x4.
  {
    constexpr float yawDeg = 132.f;
    const glm::quat rotQ = glm::angleAxis(glm::radians(yawDeg), glm::vec3(0, 1, 0));
    auto makeRotBox = [&](const char *name, glm::vec3 localPos, glm::vec3 size) {
      Object o;
      o.name = name;
      o.body = Body::Static;
      o.collider = Collider::Box;
      o.pos = glm::dvec3(rotQ * localPos);
      o.angles = {0.f, yawDeg, 0.f};
      o.size = size;
      return o;
    };
    std::vector<Object> cityObjs;
    cityObjs.push_back(makeStaticBox("Ground Collider", {0, -0.5, 0}, {600, 1, 600}));
    cityObjs.push_back(makeRotBox("BackWall", {0, float(H * 0.5), float(-L * 0.5 + T * 0.5)},
                                  {float(W), float(H), float(T)}));
    cityObjs.push_back(makeRotBox("LeftWall", {float(-W * 0.5 + T * 0.5), float(H * 0.5), 0},
                                  {float(T), float(H), float(L)}));
    cityObjs.push_back(makeRotBox("RightWall", {float(W * 0.5 - T * 0.5), float(H * 0.5), 0},
                                  {float(T), float(H), float(L)}));
    cityObjs.push_back(makeRotBox("Ceiling", {0, float(H - T * 0.5), 0},
                                  {float(W), float(T), float(L)}));
    cityObjs.push_back(makeRotBox(
        "FrontLeft", {float(-(DW * 0.5 + sideW * 0.5)), float(H * 0.5), float(L * 0.5 - T * 0.5)},
        {float(sideW), float(H), float(T)}));
    cityObjs.push_back(makeRotBox(
        "FrontRight", {float(DW * 0.5 + sideW * 0.5), float(H * 0.5), float(L * 0.5 - T * 0.5)},
        {float(sideW), float(H), float(T)}));
    cityObjs.push_back(makeRotBox(
        "FrontLintel", {0, float(DH + lintelH * 0.5), float(L * 0.5 - T * 0.5)},
        {float(DW), float(lintelH), float(T)}));
    // Distant small bollards expand AABB to ~36x36 m => >5000 probes at cellSize=1.6 m.
    cityObjs.push_back(makeStaticBox("MarkerSW", {-17.0, 0.5, -17.0}, {1, 1, 1}));
    cityObjs.push_back(makeStaticBox("MarkerNE", {17.0, 4.5, 17.0}, {1, 9, 1}));

    Game cityGame(std::move(cityObjs), cam, [](auto line) { puts(line.c_str()); });
    cityGame.setEnvState(env, 0.f, 45.f, 4.5f, 1.f, true);
    expect(cityGame.bakeProbeVolume(1.6f, 32), "Rotated city bakeProbeVolume failed");
    const auto cst = cityGame.probeVolumeStats();
    const auto &cdata = cityGame.probeVolumeData();
    const size_t cTotal = size_t(cst.dims.x) * size_t(cst.dims.y) * size_t(cst.dims.z);
    printf("Rotated 132deg city %dx%dx%d (%zu probes, octRes %d, valid %d, bake %.2f ms)\n",
           cst.dims.x, cst.dims.y, cst.dims.z, cTotal, cdata.depthOctRes,
           cst.validProbes, cst.bakeMs);
    expect(cTotal > 5000, "City test grid should exceed 5000 probes");
    expect(cdata.depthOctRes == 8,
           "Large city grid (>4000 probes) must keep 8x8 DDGI depth moments");

    // Verify open-sky probes remain completely undarkened.
    const glm::vec4 cRoof = sampleProbeDDGI(
        cdata, {0.0, 4.8, 0.0}, {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f});
    const glm::vec4 cOutHigh = sampleProbeDDGI(
        cdata, {8.0, 4.5, 8.0}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f});
    const glm::vec4 cOutWall = sampleProbeDDGI(
        cdata, glm::dvec3(rotQ * glm::vec3(0.f, 1.5f, float(L * 0.5 + 1.0))),
        rotQ * glm::vec3(0.f, 0.f, 1.f), rotQ * glm::vec3(0.f, 0.f, 1.f));
    printf("  openPoints: roof=%.3f outHigh=%.3f outWall=%.3f\n",
           cRoof.a, cOutHigh.a, cOutWall.a);
    expect(cRoof.a > 0.90f && cOutHigh.a > 0.90f && cOutWall.a > 0.55f,
           "Outdoor probes must not darken after smooth sumW fade");

    // Dense floor/ceiling scan of all 4 interior corners (including acute floor triangles).
    const float ix = float(W * 0.5 - T);
    const float izB = float(-L * 0.5 + T);
    const float ih = float(H - T);
    float maxCornerFloor = 0.f, maxCornerCeil = 0.f;
    float maxFloorStep = 0.f, maxCeilStep = 0.f;
    const glm::vec3 floorN(0.f, 1.f, 0.f);
    const glm::vec3 ceilN(0.f, -1.f, 0.f);
    for (float sx : {-1.f, 1.f}) {
      float prevF = -1.f, prevC = -1.f;
      for (int i = 0; i <= 10; ++i) {
        const float d = 0.08f + 0.14f * float(i);
        const glm::vec3 lpF{sx * (ix - d), 0.02f, izB + d};
        const glm::vec3 lpC{sx * (ix - d), ih - 0.04f, izB + d};
        const glm::vec3 wpF = rotQ * lpF;
        const glm::vec3 wpC = rotQ * lpC;
        const glm::vec3 vd = glm::normalize(rotQ * glm::vec3(0.f, 1.4f, 1.5f) - wpF);
        const float vf = sampleProbeDDGI(cdata, wpF, floorN, vd).a;
        const float vc = sampleProbeDDGI(cdata, wpC, ceilN, vd).a;
        maxCornerFloor = std::max(maxCornerFloor, vf);
        maxCornerCeil = std::max(maxCornerCeil, vc);
        if (prevF >= 0.f) maxFloorStep = std::max(maxFloorStep, std::abs(vf - prevF));
        if (prevC >= 0.f) maxCeilStep = std::max(maxCeilStep, std::abs(vc - prevC));
        prevF = vf;
        prevC = vc;
      }
    }
    // Check character standing in the deep rotated back-left corner.
    const glm::vec3 rotCharPos = rotQ * glm::vec3(-ix + 0.35f, 1.2f, izB + 0.35f);
    const float rotCharVis = sampleProbeDDGI(
        cdata, rotCharPos, rotQ * glm::vec3(0.f, 0.f, -1.f),
        rotQ * glm::vec3(0.f, 0.f, 1.f)).a;
    printf("  rot132 corners: floorMax=%.3f (step=%.3f) ceilMax=%.3f (step=%.3f) char=%.3f\n",
           maxCornerFloor, maxFloorStep, maxCornerCeil, maxCeilStep, rotCharVis);
    expect(maxCornerFloor < 0.12f && maxFloorStep < 0.08f,
           "Rotated room floor corner leaked bright daylight triangle");
    expect(maxCornerCeil < 0.12f && maxCeilStep < 0.08f,
           "Rotated room ceiling corner leaked bright daylight");
    expect(rotCharVis < 0.12f,
           "Character inside rotated room corner lit like daylight");

    if (runValidation) {
      Engine engine({640, 360, false, true, true});
      auto makeRotQuad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                             glm::vec3 n, glm::vec3 col) {
        const glm::vec3 rn = rotQ * n;
        std::vector<Vertex> verts = {
            {rotQ * a, rn, col}, {rotQ * b, rn, col},
            {rotQ * c, rn, col}, {rotQ * d, rn, col}};
        std::vector<uint32_t> inds = {0, 1, 2, 0, 2, 3};
        return engine.upload(verts, inds);
      };
      const glm::vec3 white{0.8f, 0.8f, 0.8f};
      const float izF = float(L * 0.5 - T);
      Mesh rBack = makeRotQuad({-ix, 0, izB}, {ix, 0, izB}, {ix, ih, izB},
                               {-ix, ih, izB}, {0, 0, 1}, white);
      Mesh rLeft = makeRotQuad({-ix, 0, izF}, {-ix, 0, izB}, {-ix, ih, izB},
                               {-ix, ih, izF}, {1, 0, 0}, white);
      // Stop floor quad inside the walls to avoid 4x MSAA edge-centroid extrapolation
      // outside the back wall corner; tests the full acute floor/wall corner.
      Mesh rFloor = makeRotQuad({-ix + 0.04f, 0, izF}, {ix, 0, izF}, {ix, 0, izB + 0.04f},
                                {-ix + 0.04f, 0, izB + 0.04f}, {0, 1, 0}, white);
      std::vector<Draw> rDraws = {{rBack}, {rLeft}, {rFloor}};
      engine.setEnvironment(env);
      Lighting rl;
      sunlight(rl, 0.f, 45.f, 0.f, false, env.sunColor);
      rl.sky = {0.45f, 0.55f, 0.70f};
      rl.ground = {0.18f, 0.15f, 0.12f};
      engine.setLighting(rl);
      engine.setProbeVolume(cdata);
      Camera rCam;
      rCam.position = glm::dvec3(rotQ * glm::vec3(0.5f, 1.3f, 1.0f));
      const glm::vec3 target = rotQ * glm::vec3(-ix + 0.3f, 0.35f, izB + 0.3f);
      const glm::vec3 fwd = glm::normalize(target - glm::vec3(rCam.position));
      rCam.rotation = glm::quatLookAt(fwd, glm::vec3(0, 1, 0));
      engine.render(rCam, rDraws, true);
      std::vector<uint8_t> rPx;
      engine.setCapture(&rPx);
      engine.render(rCam, rDraws, true);
      engine.setCapture(nullptr);
      const auto [rw, rh] = engine.extent();
      float rMax = 0.f, rMaxJump = 0.f;
      // Inspect central 60% viewport patch covering the rotated floor/wall/back-left corner.
      const int x0 = int(rw) / 5, x1 = int(rw) * 4 / 5;
      const int y0 = int(rh) / 5, y1 = int(rh) * 4 / 5;
      for (int py = y0; py <= y1; py += 2) {
        float prevL = -1.f;
        for (int px = x0; px <= x1; px += 2) {
          const size_t o = (size_t(py) * size_t(rw) + size_t(px)) * 4u;
          const float lv = 0.2126f * rPx[o] + 0.7152f * rPx[o + 1] + 0.0722f * rPx[o + 2];
          if (lv > rMax) rMax = lv;
          if (prevL >= 0.f) rMaxJump = std::max(rMaxJump, std::abs(lv - prevL));
          prevL = lv;
        }
      }
      printf("  GPU rot132 corner patch: maxLum=%.1f maxJump=%.1f\n", rMax, rMaxJump);
      expect(rMax < 50.f && rMaxJump < 45.f,
             "Rotated 132deg corner rendered a bright triangle or hard edge");
      for (Mesh m : {rBack, rLeft, rFloor})
        engine.release(m);
      engine.waitIdle();
      printf("Vulkan validation rotated-city 8x8 DDGI OK\n");
    }
    cityGame.clearProbeVolume();
  }
  return 0;
} catch (const std::exception &e) {
  fprintf(stderr, "GiProbesTest FAILED: %s\n", e.what());
  return 1;
}
