#include "Particles.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

using namespace fr;

static void check(bool cond, const char *msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << "\n";
    std::exit(1);
  }
}

int main() {
  // 1) Capacity enforcement & zero overflow
  {
    ParticleSystem ps(64);
    ParticleSpawnOptions opts{};
    opts.count = 100;
    opts.lifetimeMin = 2.f;
    opts.lifetimeMax = 2.f;
    uint32_t spawned = ps.spawn({0, 0, 0}, {0, 1, 0}, opts);
    check(spawned == 64 && ps.activeCount() == 64, "capacity cap enforced");
  }

  // 2) Lifetime expiry
  {
    ParticleSystem ps(128);
    ParticleSpawnOptions opts{};
    opts.count = 20;
    opts.lifetimeMin = 0.2f;
    opts.lifetimeMax = 0.2f;
    ps.spawn({0, 1, 0}, {0, 0, 0}, opts);
    for (int i = 0; i < 6; ++i)
      ps.step(0.05f, {});
    check(ps.activeCount() == 0, "particles expire cleanly");
  }

  // 3) Burst & prewarm
  {
    ParticleSystem ps(512);
    ParticleEmitterFeed feed{};
    feed.id = 42;
    feed.worldPos = {0, 1, 0};
    check(applyParticlePreset(feed.emitter, "fire"), "fire preset exists");
    feed.emitter.prewarm = true;
    ps.step(0.016f, std::span{&feed, 1});
    check(ps.activeCount() > 10, "prewarm fills fire immediately");
    uint32_t before = ps.activeCount();
    ps.burst(feed, 15);
    check(ps.activeCount() == before + 15, "burst adds exact count");
  }

  {
    ParticleSystem ps(512);
    ps.spawn({}, {}, {});
    ParticleEmitterFeed f{};
    f.id = 42;
    applyParticlePreset(f.emitter, "smoke");
    ps.step(0.016f, std::span{&f, 1});
    check(ps.countByOwner(0) == 1 && std::abs(ps.particles()[0].age - 0.016f) < 1e-6f,
          "prewarm preserves unrelated particles");
    ps.clear();
    f.emitter.prewarm = false;
    f.emitter.rate = 40.f;
    ps.step(0.0125f, std::span{&f, 1});
    f.worldPos.x = 4.;
    ps.step(0.1f, std::span{&f, 1});
    check(ps.activeCount() == 4, "continuous emission");
    for (int i = 0; i < 4; ++i) {
      const auto &pt = ps.particles()[i];
      check(std::abs(pt.age - (0.0875f - i * 0.025f)) < 1e-5f, "subframe age");
      check(std::abs(pt.origin.x - (i + 0.5f)) < 1e-5f, "continuous trail");
    }
  }

  // 4) Gravity, wind, floor bounce & kill
  {
    ParticleSystem ps(64);
    ParticleSpawnOptions opts{};
    opts.count = 1;
    opts.lifetimeMin = 5.f;
    opts.lifetimeMax = 5.f;
    opts.gravityScale = 1.f;
    opts.drag = 0.f;
    opts.wind = {4.f, 0.f, 0.f};
    opts.floorCollision = true;
    opts.floorY = 0.f;
    opts.bounce = 0.5f;
    ps.spawn({0, 0.5, 0}, {0, 0, 0}, opts);
    for (int i = 0; i < 20; ++i)
      ps.step(0.05f, {});
    check(ps.activeCount() == 1, "bouncing particle stays alive");
    check(ps.particles()[0].pos.x > 0.5f, "wind pushes particle along +X");
    const double worldY = ps.anchor().y + double(ps.particles()[0].pos.y);
    check(worldY >= -1e-4, "floor bounce clamps world Y >= floorY");

    ps.clear();
    opts.killOnHit = true;
    ps.spawn({0, 0.2, 0}, {0, -2, 0}, opts);
    for (int i = 0; i < 10; ++i)
      ps.step(0.05f, {});
    check(ps.activeCount() == 0, "killOnHit removes particle on floor contact");
  }

  // 5) 3-stop color & size curves
  {
    ParticleSystem ps(16);
    ParticleSpawnOptions opts{};
    opts.count = 1;
    opts.lifetimeMin = 1.f;
    opts.lifetimeMax = 1.f;
    opts.colorStart = {1, 0, 0};
    opts.colorMid = {0, 1, 0};
    opts.colorEnd = {0, 0, 1};
    opts.colorMidTime = 0.5f;
    opts.sizeStart = 1.f;
    opts.sizeMid = 3.f;
    opts.sizeEnd = 5.f;
    opts.sizeMidTime = 0.5f;
    opts.fadeIn = 0.f;
    opts.fadeOut = 0.f;
    ps.spawn({0, 0, 0}, {0, 0, 0}, opts);
    for (int i = 0; i < 10; ++i)
      ps.step(0.05f, {});
    auto built = ps.buildInstances({0, 0, 0});
    check(built.instances.size() == 1, "one instance built");
    const auto &inst = built.instances[0];
    check(std::abs(inst.colorAlpha.g - 1.f) < 0.05f, "mid color interpolated");
    check(std::abs(inst.posSize.w - 3.f) < 0.1f, "mid size interpolated");
  }

  // 6) Blend separation & large double-precision world coordinates
  {
    ParticleSystem ps(256);
    const glm::dvec3 bigOrigin{1000000.0, 2000.0, -750000.0};
    uint32_t spawned = ps.spawnEffect("explosion", bigOrigin, 1.0f);
    check(spawned > 40, "explosion effect spawns layered particles");
    auto built = ps.buildInstances(bigOrigin + glm::dvec3(0.0, 0.0, 5.0));
    check(built.alphaCount > 0, "explosion has Alpha smoke");
    check(built.additiveCount > 0, "explosion has Additive fire/sparks");
    check(built.distortCount > 0, "explosion has Distort shockwave/heat haze");
    check(built.instances.size() ==
              size_t(built.alphaCount + built.additiveCount + built.distortCount),
          "instance counts sum accurately");
    // Verify blend ordering: [Alpha][Additive][Distort]
    for (uint32_t i = 0; i < built.alphaCount; ++i)
      check((built.instances[i].meta.x & 0xFu) == uint32_t(ParticleBlend::Alpha), "alpha ordered first");
    for (uint32_t i = built.alphaCount; i < built.alphaCount + built.additiveCount; ++i)
      check((built.instances[i].meta.x & 0xFu) == uint32_t(ParticleBlend::Additive), "additive ordered second");
    for (uint32_t i = built.alphaCount + built.additiveCount; i < built.instances.size(); ++i)
      check((built.instances[i].meta.x & 0xFu) == uint32_t(ParticleBlend::Distort), "distort ordered third");

    // Check camera-relative precision at 1,000,000m
    const auto &first = built.instances[0];
    check(std::abs(first.posSize.z - (-5.0f)) < 2.0f, "camera-relative precision preserved at large coordinates");
  }

  // 7) All presets valid
  {
    for (const auto &pr : particlePresets()) {
      ParticleEmitter em{};
      check(applyParticlePreset(em, pr.id), "preset applies cleanly");
      ParticleSystem ps;
      ParticleEmitterFeed feed{};
      feed.id = 91;
      feed.emitter = em;
      for (int frame = 0; frame < 12; ++frame)
        ps.step(1.f / 60.f, std::span{&feed, 1});
      check(ps.activeCount() > 0 && ps.activeCount() <= uint32_t(em.maxParticles),
            "preset emits inside budget at ground level");
      if (em.proceduralTex == ParticleProcedural::Rain) {
        bool falling = false, ripple = false;
        for (auto &pt : ps.particles()) {
          falling |= pt.vel.y < 0.f && pt.pos.y > 1.f;
          ripple |= pt.proceduralTex == ParticleProcedural::Ring;
        }
        check(falling && ripple, "rain produces falling drops and impact rings");
      }
    }
  }

  // 8) MeshSurface sampling: spatial box clipping, AlphaMask vs Opaque filter, ignition spread, normal bias, empty fallback
  {
    auto leafMat = std::make_shared<Material>();
    leafMat->alphaMode = AlphaMode::Mask;
    auto woodMat = std::make_shared<Material>();
    woodMat->alphaMode = AlphaMode::Opaque;

    MeshData leafMesh{};
    leafMesh.material = leafMat;
    leafMesh.vertices = {
        {{-1.f, 2.f, -1.f}, {0.f, 1.f, 0.f}},
        {{ 1.f, 2.f, -1.f}, {0.f, 1.f, 0.f}},
        {{ 1.f, 2.f,  1.f}, {0.f, 1.f, 0.f}},
        {{-1.f, 2.f,  1.f}, {0.f, 1.f, 0.f}},
    };
    leafMesh.indices = {0, 1, 2, 0, 2, 3};

    MeshData woodMesh{};
    woodMesh.material = woodMat;
    woodMesh.vertices = {
        {{-0.2f, 0.f, 0.f}, {0.f, 0.f, 1.f}},
        {{ 0.2f, 0.f, 0.f}, {0.f, 0.f, 1.f}},
        {{ 0.2f, 1.5f, 0.f}, {0.f, 0.f, 1.f}},
        {{-0.2f, 1.5f, 0.f}, {0.f, 0.f, 1.f}},
    };
    woodMesh.indices = {0, 1, 2, 0, 2, 3};

    // Far-away triangle that MUST be rejected by spatial box
    MeshData farMesh{};
    farMesh.material = leafMat;
    farMesh.vertices = {
        {{50.f, 2.f, 50.f}, {0.f, 1.f, 0.f}},
        {{52.f, 2.f, 50.f}, {0.f, 1.f, 0.f}},
        {{50.f, 2.f, 52.f}, {0.f, 1.f, 0.f}},
    };
    farMesh.indices = {0, 1, 2};

    std::vector<MeshData> tree = {leafMesh, woodMesh, farMesh};
    const glm::dmat4 world(1.0);
    const glm::dvec3 emitterPos{0.0, 1.0, 0.0};
    const glm::vec3 halfExt{3.0f, 3.0f, 3.0f};

    // Filter 1 = AlphaMask / Leaves only
    auto leavesOnly = sampleMeshSurface(tree, world, emitterPos, emitterPos, halfExt, 1, 128);
    check(leavesOnly.size() == 128, "leaves filter returns requested sample count");
    for (const auto &s : leavesOnly) {
      check((s.flags & 1u) != 0 && (s.flags & 2u) == 0, "surfaceFilter=1 keeps only AlphaMask leaves");
      check(std::abs((emitterPos.y + s.localPos.y) - 2.0) < 1e-3, "leaf sample sits on Y=2 leaf plane");
      check(std::abs(s.localPos.x) <= 3.01f && std::abs(s.localPos.z) <= 3.01f, "far triangle rejected by box");
    }

    // Filter 2 = Opaque / Branches only
    auto woodOnly = sampleMeshSurface(tree, world, emitterPos, emitterPos, halfExt, 2, 128);
    check(woodOnly.size() == 128, "opaque filter returns requested sample count");
    for (const auto &s : woodOnly) {
      check((s.flags & 2u) != 0 && (s.flags & 1u) == 0, "surfaceFilter=2 keeps only Opaque branches");
      check(std::abs(s.localPos.z) < 1e-3f, "wood sample sits on Z=0 trunk plane");
      check(s.normal.z > 0.9f, "wood normal preserved");
    }

    // Progressive ignition spread test
    ParticleSystem ps(512);
    ParticleEmitterFeed feed{};
    feed.id = 777;
    feed.worldPos = {0.0, 0.0, 0.0};
    feed.emitter.shape = ParticleShape::MeshSurface;
    feed.emitter.surfaceOffset = 0.0f;
    feed.emitter.inheritSurfaceNormal = true;
    feed.emitter.speedMin = 2.f;
    feed.emitter.speedMax = 2.f;
    feed.emitter.spread = 0.f;
    feed.emitter.gravityScale = 0.f;
    feed.emitter.drag = 0.f;
    feed.emitter.turbulenceStrength = 0.f;
    feed.emitter.rate = 0.f;
    feed.emitter.ignitionSpreadSpeed = 2.0f;
    feed.emitter.ignitionRadius = 0.2f;
    feed.emitter.lifetimeMin = 5.f;
    feed.emitter.lifetimeMax = 5.f;

    std::vector<ParticleSurfaceSample> lineSamples;
    for (int i = 0; i < 100; ++i) {
      float x = float(i) * 0.05f; // 0..4.95m
      lineSamples.push_back({{x, 0.f, 0.f}, {0.f, 1.f, 0.f}, x, 1u});
    }
    ps.setSurfaceSamples(feed.id, 1234, lineSamples);
    check(ps.hasSurfaceCache(feed.id, 1234), "surface cache signature matched");
    check(!ps.hasSurfaceCache(feed.id, 9999), "surface cache rejects stale signature");

    // At t=0 (radius 0.2m), burst particles must stay within <= 0.25m of origin
    ps.burst(feed, 20);
    check(ps.activeCount() == 20, "mesh surface burst spawns 20 particles");
    for (const auto &pt : ps.particles()) {
      check(pt.pos.x <= 0.25f, "ignition starts near origin");
      check(pt.vel.y > 1.8f, "inheritSurfaceNormal launches along normal");
    }

    // After 2.5s elapsed (radius ~5.2m), wide spread reaches far points
    ps.clearOwner(feed.id);
    ps.setSurfaceSamples(feed.id, 1234, lineSamples);
    for (int i = 0; i < 50; ++i)
      ps.step(0.05f, std::span{&feed, 1});
    ps.burst(feed, 60);
    float maxX = 0.f;
    for (const auto &pt : ps.particles())
      maxX = std::max(maxX, pt.pos.x);
    check(maxX > 2.0f, "ignition radius expands outward over time");

    // Empty cache fallback (no crash, still emits via sphere fallback)
    ps.clearOwner(feed.id);
    feed.emitter.shapeSize = {1.f, 1.f, 1.f};
    ps.burst(feed, 12);
    check(ps.activeCount() == 12, "empty MeshSurface cache falls back safely");
  }

  std::cout << "ParticleTest passed (" << particlePresets().size() << " presets + MeshSurface verified)\n";
  return 0;
}
