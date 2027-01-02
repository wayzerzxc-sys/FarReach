#include "tools/PickModelCache.hpp"
#include "tools/Picking.hpp"
#include <Game.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr);             \
      return 1;                                                                \
    }                                                                          \
  } while (0)

using namespace fr;

namespace {

void addQuad(MeshData &md, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
  uint32_t base = uint32_t(md.vertices.size());
  auto push = [&](glm::vec3 p) {
    Vertex v{};
    v.position = p;
    v.normal = {0.f, 1.f, 0.f};
    md.vertices.push_back(v);
  };
  push(a);
  push(b);
  push(c);
  push(d);
  md.indices.push_back(base + 0);
  md.indices.push_back(base + 1);
  md.indices.push_back(base + 2);
  md.indices.push_back(base + 0);
  md.indices.push_back(base + 2);
  md.indices.push_back(base + 3);
}

void addBox(MeshData &md, glm::vec3 lo, glm::vec3 hi) {
  // -Z
  addQuad(md, {lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z});
  // +Z
  addQuad(md, {lo.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {hi.x, hi.y, hi.z}, {hi.x, lo.y, hi.z});
  // -X
  addQuad(md, {lo.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {lo.x, hi.y, hi.z}, {lo.x, lo.y, hi.z});
  // +X
  addQuad(md, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {hi.x, hi.y, lo.z});
  // -Y
  addQuad(md, {lo.x, lo.y, lo.z}, {lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, lo.y, lo.z});
  // +Y
  addQuad(md, {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z});
}

// Hollow 5.8 x 3.5 x 7.0 room (pivot on floor y=0):
// x in [-2.9, +2.9], y in [0.0, 3.5], z in [-3.5, +3.5].
// Front wall (z=+3.5) has an open doorway: x in [-1.0, +1.0], y in [0.0, 2.2].
// Optional back wall (z=-3.5).
std::vector<MeshData> buildHollowRoom(bool withBackWall) {
  MeshData md;
  const float hx = 2.9f;
  const float h = 3.5f;
  const float hz = 3.5f;
  // Floor & ceiling
  addQuad(md, {-hx, 0.f, -hz}, {hx, 0.f, -hz}, {hx, 0.f, hz}, {-hx, 0.f, hz});
  addQuad(md, {-hx, h, -hz}, {-hx, h, hz}, {hx, h, hz}, {hx, h, -hz});
  // Left & right walls
  addQuad(md, {-hx, 0.f, -hz}, {-hx, 0.f, hz}, {-hx, h, hz}, {-hx, h, -hz});
  addQuad(md, {hx, 0.f, -hz}, {hx, h, -hz}, {hx, h, hz}, {hx, 0.f, hz});
  // Back wall
  if (withBackWall)
    addQuad(md, {-hx, 0.f, -hz}, {hx, 0.f, -hz}, {hx, h, -hz}, {-hx, h, -hz});
  // Front wall with open doorway [-1.0..1.0] x [0.0..2.2]
  addQuad(md, {-hx, 0.f, hz}, {-1.0f, 0.f, hz}, {-1.0f, h, hz}, {-hx, h, hz});
  addQuad(md, {1.0f, 0.f, hz}, {hx, 0.f, hz}, {hx, h, hz}, {1.0f, h, hz});
  addQuad(md, {-1.0f, 2.2f, hz}, {1.0f, 2.2f, hz}, {1.0f, h, hz}, {-1.0f, h, hz});
  return {std::move(md)};
}

std::vector<MeshData> buildSolidBoxModel(glm::vec3 lo, glm::vec3 hi) {
  MeshData md;
  addBox(md, lo, hi);
  return {std::move(md)};
}

// Huge 200x40x200 city mesh with ground + outer towers around an open central plaza.
std::vector<MeshData> buildCityMesh() {
  MeshData ground;
  addQuad(ground, {-100.f, 0.f, -100.f}, {100.f, 0.f, -100.f},
          {100.f, 0.f, 100.f}, {-100.f, 0.f, 100.f});
  MeshData towers;
  addBox(towers, {-95.f, 0.f, -95.f}, {-70.f, 40.f, -70.f});
  addBox(towers, {70.f, 0.f, -95.f}, {95.f, 35.f, -70.f});
  addBox(towers, {-95.f, 0.f, 70.f}, {-70.f, 30.f, 95.f});
  addBox(towers, {70.f, 0.f, 70.f}, {95.f, 40.f, 95.f});
  return {std::move(ground), std::move(towers)};
}

// Dense synthetic city with 240,000 triangles (200 x 100 boxes x 12 tris).
std::vector<MeshData> buildDenseCityMesh(int nx, int nz) {
  MeshData md;
  md.vertices.reserve(size_t(nx) * size_t(nz) * 24u);
  md.indices.reserve(size_t(nx) * size_t(nz) * 36u);
  const float spacing = 2.0f;
  const float ox = -0.5f * float(nx) * spacing;
  const float oz = -0.5f * float(nz) * spacing;
  for (int iz = 0; iz < nz; ++iz) {
    for (int ix = 0; ix < nx; ++ix) {
      float cx = ox + (float(ix) + 0.5f) * spacing;
      float cz = oz + (float(iz) + 0.5f) * spacing;
      // Leave a central plaza empty around origin so we can place a target inside.
      if (std::abs(cx) < 8.f && std::abs(cz) < 8.f) {
        // Put a thin ground tile at y = 0 instead of a tall building.
        addBox(md, {cx - 0.9f, -0.2f, cz - 0.9f}, {cx + 0.9f, 0.0f, cz + 0.9f});
      } else {
        float h = 5.f + float((ix * 37 + iz * 17) % 35);
        addBox(md, {cx - 0.6f, 0.f, cz - 0.6f}, {cx + 0.6f, h, cz + 0.6f});
      }
    }
  }
  return {std::move(md)};
}

bool nearF(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
bool nearD(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }

} // namespace

int main() {
  PickModelCache cache;
  const fs::path roomPath = "virtual/DarkRoom_Test.glb";
  const fs::path openRoomPath = "virtual/OpenRoom_Test.glb";
  const fs::path innerBoxPath = "virtual/InnerCrate.glb";
  const fs::path bikePath = "virtual/Bike.glb";
  const fs::path cityPath = "virtual/Vetrodolsk_City.glb";
  const fs::path denseCityPath = "virtual/DenseCity_240k.glb";

  cache.putMeshData(roomPath, buildHollowRoom(true));
  cache.putMeshData(openRoomPath, buildHollowRoom(false));
  cache.putMeshData(innerBoxPath, buildSolidBoxModel({-0.4f, 0.f, -0.4f}, {0.4f, 0.8f, 0.4f}));
  cache.putMeshData(bikePath, buildSolidBoxModel({-0.9f, 0.f, -0.3f}, {0.9f, 1.1f, 0.3f}));
  cache.putMeshData(cityPath, buildCityMesh());

  // ── 1. Real bounds of a 5.8 x 3.5 x 7.0 model (NOT 1x1x1!) ──
  {
    Object room;
    room.name = "DarkRoom_Test";
    room.source = roomPath;
    room.pos = {10.0, 2.0, -5.0};
    room.body = Body::Static;
    room.collider = Collider::Mesh;
    room.size = {1.f, 1.f, 1.f}; // Default size must NOT override real model bounds!

    ObjectBounds b = objectBounds(room, &cache);
    CHECK(b.fromModel);
    CHECK(nearF(b.halfExtents.x, 2.9f));
    CHECK(nearF(b.halfExtents.y, 1.75f));
    CHECK(nearF(b.halfExtents.z, 3.5f));
    CHECK(nearD(b.center.x, 10.0));
    CHECK(nearD(b.center.y, 3.75)); // pos.y (2.0) + localCenter.y (1.75)
    CHECK(nearD(b.center.z, -5.0));

    // ConvexHull, HeightField, Body::None also use real model bounds
    for (auto c : {Collider::ConvexHull, Collider::HeightField}) {
      room.collider = c;
      ObjectBounds cb = objectBounds(room, &cache);
      CHECK(cb.fromModel);
      CHECK(nearF(cb.halfExtents.x, 2.9f));
      CHECK(nearF(cb.halfExtents.y, 1.75f));
      CHECK(nearF(cb.halfExtents.z, 3.5f));
    }
    room.body = Body::None;
    ObjectBounds nb = objectBounds(room, &cache);
    CHECK(nb.fromModel);
    CHECK(nearF(nb.halfExtents.x, 2.9f));
    CHECK(nearF(nb.halfExtents.y, 1.75f));
    CHECK(nearF(nb.halfExtents.z, 3.5f));

    // Non-uniform scale + 90 deg Y rotation -> world AABB swaps X & Z
    room.body = Body::Static;
    room.collider = Collider::Mesh;
    room.scale = {2.f, 1.5f, 0.5f};
    room.angles = {0.f, 90.f, 0.f};
    ObjectBounds rb = objectBounds(room, &cache);
    CHECK(nearF(rb.halfExtents.x, 5.8f));
    CHECK(nearF(rb.halfExtents.y, 2.625f));
    CHECK(nearF(rb.halfExtents.z, 1.75f));
    glm::vec3 wAabb = worldAabbHalfExtents(rb);
    CHECK(nearF(wAabb.x, 1.75f, 1e-2f));
    CHECK(nearF(wAabb.y, 2.625f, 1e-2f));
    CHECK(nearF(wAabb.z, 5.8f, 1e-2f));

    // Pure primitive colliders without models keep their exact collider bounds
    Object boxCol;
    boxCol.body = Body::Static;
    boxCol.collider = Collider::Box;
    boxCol.size = {4.f, 2.f, 6.f};
    ObjectBounds bb = objectBounds(boxCol, &cache);
    CHECK(!bb.fromModel);
    CHECK(nearF(bb.halfExtents.x, 2.f));
    CHECK(nearF(bb.halfExtents.y, 1.f));
    CHECK(nearF(bb.halfExtents.z, 3.f));

    Object sphCol;
    sphCol.body = Body::Dynamic;
    sphCol.collider = Collider::Sphere;
    sphCol.size = {3.f, 3.f, 3.f};
    ObjectBounds sb = objectBounds(sphCol, &cache);
    CHECK(!sb.fromModel);
    CHECK(nearF(sb.halfExtents.x, 1.5f));
    CHECK(nearF(sb.halfExtents.y, 1.5f));
    CHECK(nearF(sb.halfExtents.z, 1.5f));

    Object capCol;
    capCol.body = Body::Static;
    capCol.collider = Collider::Capsule;
    capCol.size = {1.f, 4.f, 1.f};
    ObjectBounds capb = objectBounds(capCol, &cache);
    CHECK(!capb.fromModel);
    CHECK(nearF(capb.halfExtents.x, 0.5f));
    CHECK(nearF(capb.halfExtents.y, 2.0f));
    CHECK(nearF(capb.halfExtents.z, 0.5f));

    Object compCol;
    compCol.body = Body::Dynamic;
    compCol.collider = Collider::Compound;
    compCol.compoundShapes.push_back({Collider::Box, {2.f, 2.f, 2.f}, {-2.f, 0.f, 0.f}, {}});
    compCol.compoundShapes.push_back({Collider::Sphere, {2.f, 2.f, 2.f}, {2.f, 0.f, 0.f}, {}});
    ObjectBounds compb = objectBounds(compCol, &cache);
    CHECK(!compb.fromModel);
    CHECK(nearF(compb.halfExtents.x, 3.f));
    CHECK(nearF(compb.halfExtents.y, 1.f));
    CHECK(nearF(compb.halfExtents.z, 1.f));
  }

  // ── 2. Hollow room: wall click hits room; doorway click selects object INSIDE ──
  {
    Project doc;
    SelectionState sel;
    ViewportRect vp{0.f, 0.f, 1280.f, 720.f};

    Object room;
    room.name = "DarkRoom_Test";
    room.source = roomPath;
    room.pos = {0.0, 0.0, 0.0};
    room.body = Body::Static;
    room.collider = Collider::Mesh;
    doc.objects.push_back(room);

    Object inner;
    inner.name = "InnerCrate";
    inner.source = innerBoxPath;
    inner.pos = {0.0, 0.6, 0.0}; // Inside the room, visible through open doorway
    inner.body = Body::Static;
    inner.collider = Collider::Mesh;
    doc.objects.push_back(inner);

    Camera cam;
    cam.position = {0.0, 1.1, 10.0};
    cam.rotation = orientation(0.f, 0.f, 0.f); // looking along -Z
    cam.verticalFov = 60.f;

    auto pickWorld = [&](glm::dvec3 target) -> int {
      ImVec2 sp{};
      bool vis = projectPoint(cam, vp, target, sp);
      if (!vis)
        return -999;
      return pickObject(doc, sel, cam, vp, sp, &cache);
    };

    // Click on left front wall -> hits Room (index 0)
    CHECK(pickWorld({-2.0, 1.5, 3.5}) == 0);
    // Click on right front wall -> hits Room (index 0)
    CHECK(pickWorld({2.0, 1.5, 3.5}) == 0);
    // Click above doorway transom -> hits Room (index 0)
    CHECK(pickWorld({0.0, 2.9, 3.5}) == 0);
    // Click THROUGH open doorway at the inner crate -> hits InnerCrate (index 1)!
    CHECK(pickWorld({0.0, 1.0, 0.0}) == 1);

    // Click THROUGH open doorway beside the crate -> hits back wall of Room at t ~ 13.5m (NOT front AABB at 6.5m)
    ImVec2 spDoorSide{};
    CHECK(projectPoint(cam, vp, {0.75, 1.0, -3.5}, spDoorSide));
    Ray rDoorSide = screenToRay(cam, vp, spDoorSide);
    PickHit backWallHit = raycastObjects(doc, &sel, rDoorSide, 100.0, &cache);
    CHECK(backWallHit.objectIndex == 0);
    CHECK(backWallHit.meshHit);
    CHECK(backWallHit.distance > 12.5 && backWallHit.distance < 15.0);

    // Room with NO back wall: clicking through doorway beside the crate misses everything!
    doc.objects[0].source = openRoomPath;
    CHECK(pickWorld({0.75, 1.0, -3.5}) == -1);
    // Clicking the inner crate through the doorway still hits InnerCrate!
    CHECK(pickWorld({0.0, 1.0, 0.0}) == 1);
  }

  // ── 3. Objects inside huge City AABB are honestly picked (City doesn't steal clicks) ──
  {
    Project doc;
    SelectionState sel;
    ViewportRect vp{0.f, 0.f, 1280.f, 720.f};

    Object city;
    city.name = "Vetrodolsk_City";
    city.source = cityPath;
    city.pos = {0.0, 0.0, 0.0};
    city.body = Body::Static;
    city.collider = Collider::Mesh;
    doc.objects.push_back(city); // index 0

    Object bike;
    bike.name = "Bike";
    bike.source = bikePath;
    bike.pos = {-3.0, 0.0, 0.0};
    bike.body = Body::Dynamic;
    bike.collider = Collider::ConvexHull;
    doc.objects.push_back(bike); // index 1

    Object player;
    player.name = "Hero";
    player.pos = {3.0, 0.0, 0.0};
    player.body = Body::Character;
    player.width = 0.4f;
    player.height = 1.8f;
    doc.objects.push_back(player); // index 2

    Camera cam;
    // Camera sits INSIDE the 200x40x200 city AABB!
    cam.position = {0.0, 2.0, 12.0};
    cam.rotation = orientation(0.f, -5.f, 0.f);
    cam.verticalFov = 60.f;

    auto pickWorld = [&](glm::dvec3 target) -> int {
      ImVec2 sp{};
      bool vis = projectPoint(cam, vp, target, sp);
      if (!vis)
        return -999;
      return pickObject(doc, sel, cam, vp, sp, &cache);
    };

    // Click Bike inside city AABB -> Bike (1)
    CHECK(pickWorld({-3.0, 0.55, 0.0}) == 1);
    // Click Character inside city AABB -> Hero (2)
    CHECK(pickWorld({3.0, 0.9, 0.0}) == 2);
    // Click City ground -> City (0)
    CHECK(pickWorld({0.0, 0.0, 0.0}) == 0);
    // Click City corner tower -> City (0)
    CHECK(pickWorld({-80.0, 20.0, -80.0}) == 0);
    // Look up into open sky (still inside city's 40m-tall AABB) -> miss (-1)
    cam.rotation = orientation(0.f, 15.f, 0.f);
    CHECK(pickObject(doc, sel, cam, vp, {640.f, 100.f}, &cache) == -1);
  }

  // ── 4. Graceful OBB fallback while model is not yet in PickModelCache ──
  {
    Project doc;
    SelectionState sel;
    ViewportRect vp{0.f, 0.f, 1280.f, 720.f};

    Object pending;
    pending.name = "PendingAsyncModel";
    pending.source = "virtual/not_loaded_yet.glb";
    pending.pos = {0.0, 0.0, 0.0};
    pending.body = Body::Static;
    pending.collider = Collider::Mesh;
    pending.size = {2.f, 2.f, 2.f};
    doc.objects.push_back(pending);

    ObjectBounds b0 = objectBounds(doc.objects[0], &cache);
    CHECK(!b0.fromModel);
    CHECK(nearF(b0.halfExtents.x, 1.f));

    Camera cam;
    cam.position = {0.0, 0.0, 8.0};
    cam.rotation = orientation(0.f, 0.f, 0.f);
    CHECK(pickObject(doc, sel, cam, vp, {640.f, 360.f}, &cache) == 0);

    // Once loaded into cache, switches seamlessly to real model bounds & BVH
    cache.putMeshData(pending.source, buildHollowRoom(false));
    ObjectBounds b1 = objectBounds(doc.objects[0], &cache);
    CHECK(b1.fromModel);
    CHECK(nearF(b1.halfExtents.x, 2.9f));
    // Now clicking center of open doorway (no back wall) misses!
    cam.position = {0.0, 1.0, 10.0};
    CHECK(pickObject(doc, sel, cam, vp, {640.f, 360.f}, &cache) == -1);
  }

  // ── 5. Performance benchmark on a 240,000-triangle city mesh ──
  {
    auto tBuild0 = std::chrono::steady_clock::now();
    auto denseParts = buildDenseCityMesh(200, 100); // 20,000 boxes * 12 tris = 240,000 tris
    auto denseModel = cache.putMeshData(denseCityPath, denseParts);
    auto tBuild1 = std::chrono::steady_clock::now();
    double buildMs =
        std::chrono::duration<double, std::milli>(tBuild1 - tBuild0).count();
    CHECK(denseModel->triangles.size() == 240000);
    CHECK(!denseModel->nodes.empty());

    Project doc;
    SelectionState sel;
    ViewportRect vp{0.f, 0.f, 1280.f, 720.f};

    Object denseCity;
    denseCity.name = "DenseCity";
    denseCity.source = denseCityPath;
    denseCity.body = Body::Static;
    denseCity.collider = Collider::Mesh;
    doc.objects.push_back(denseCity); // index 0

    Object plazaBike;
    plazaBike.name = "PlazaBike";
    plazaBike.source = bikePath;
    plazaBike.pos = {0.0, 0.0, 0.0};
    plazaBike.body = Body::None;
    doc.objects.push_back(plazaBike); // index 1

    Camera cam;
    cam.position = {0.0, 2.5, 10.0};
    cam.rotation = orientation(0.f, -10.f, 0.f);
    cam.verticalFov = 60.f;

    // Verify bike in plaza is picked despite 240k-tri city AABB around it
    ImVec2 bikeScr{};
    CHECK(projectPoint(cam, vp, {0.0, 0.55, 0.0}, bikeScr));
    CHECK(pickObject(doc, sel, cam, vp, bikeScr, &cache) == 1);

    // Measure 200 picks across the viewport
    constexpr int kPicks = 200;
    int cityHits = 0, bikeHits = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kPicks; ++i) {
      float sx = 80.f + float(i % 20) * 58.f;
      float sy = 80.f + float(i / 20) * 58.f;
      int hit = pickObject(doc, sel, cam, vp, {sx, sy}, &cache);
      if (hit == 0)
        ++cityHits;
      else if (hit == 1)
        ++bikeHits;
    }
    auto t1 = std::chrono::steady_clock::now();
    double totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double avgMs = totalMs / double(kPicks);
    std::printf("PickingTest perf: 240k tris BVH build=%.2f ms, %d picks total=%.2f ms (avg=%.4f ms/pick, cityHits=%d, bikeHits=%d)\n",
                buildMs, kPicks, totalMs, avgMs, cityHits, bikeHits);
    CHECK(cityHits > 0);
    CHECK(avgMs < 2.0);
  }

  std::printf("PickingTest OK\n");
  return 0;
}
