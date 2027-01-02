#include "navigation.hpp"
#include <Game.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool cond, const char *msg) {
  if (!cond)
    throw std::runtime_error(msg);
}

void pushTri(std::vector<float> &tris, glm::vec3 a, glm::vec3 b, glm::vec3 c) {
  tris.insert(tris.end(), {a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z});
}

// Upward-facing horizontal quad at height y (CCW when viewed from +Y).
void pushFloorQuad(std::vector<float> &tris, float x0, float x1, float z0,
                   float z1, float y = 0.f) {
  pushTri(tris, {x0, y, z0}, {x0, y, z1}, {x1, y, z1});
  pushTri(tris, {x0, y, z0}, {x1, y, z1}, {x1, y, z0});
}

void pushBoxWall(std::vector<float> &tris, float x0, float x1, float z0,
                 float z1, float y0, float y1) {
  // Top face
  pushFloorQuad(tris, x0, x1, z0, z1, y1);
  // 4 vertical walls (outward normals)
  pushTri(tris, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0});
  pushTri(tris, {x0, y0, z0}, {x1, y1, z0}, {x1, y0, z0});
  pushTri(tris, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1});
  pushTri(tris, {x1, y0, z1}, {x0, y1, z1}, {x0, y0, z1});
  pushTri(tris, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0});
  pushTri(tris, {x0, y0, z1}, {x0, y1, z0}, {x0, y0, z0});
  pushTri(tris, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1});
  pushTri(tris, {x1, y0, z0}, {x1, y1, z1}, {x1, y0, z1});
}

double distXZ(glm::dvec3 a, glm::dvec3 b) {
  return std::hypot(a.x - b.x, a.z - b.z);
}

void testTiledCrossTilePath() {
  fr::Navigation nav;
  std::vector<float> tris;
  pushFloorQuad(tris, -20.f, 20.f, -5.f, 5.f, 0.f);
  require(nav.build({0, 0, 0}, tris, 0.35f, 1.8f, 0.4f, 45.f, 0.25f, 24),
          "Tiled navmesh build failed");
  require(nav.tileCount() > 1, "Expected multiple tiles on 40x10 floor");
  auto st = nav.stats();
  require(st.built && st.tiles == nav.tileCount() && st.tileSizeCells == 24,
          "NavStats mismatch after tiled build");

  auto p = nav.path({-18.0, 0.0, 0.0}, {18.0, 0.0, 0.0});
  require(p.size() >= 2, "Cross-tile path should succeed");
  require(distXZ(p.front(), {-18.0, 0.0, 0.0}) < 0.75,
          "Path start inaccurate");
  require(distXZ(p.back(), {18.0, 0.0, 0.0}) < 0.75,
          "Path goal inaccurate");
  std::puts("PASS: Tiled NavMesh build & cross-tile pathfinding");
}

void testDoublePrecisionOrigin() {
  const glm::dvec3 origin{50000.0, 100.0, -30000.0};
  fr::Navigation nav;
  std::vector<float> tris;
  pushFloorQuad(tris, -20.f, 20.f, -5.f, 5.f, 0.f);
  require(nav.build(origin, tris, 0.35f, 1.8f, 0.4f, 45.f, 0.25f, 24),
          "Large-origin navmesh build failed");
  const glm::dvec3 start = origin + glm::dvec3(-16.0, 0.0, 1.0);
  const glm::dvec3 goal = origin + glm::dvec3(16.0, 0.0, -1.0);
  auto p = nav.path(start, goal);
  require(p.size() >= 2, "Large-origin path failed");
  require(distXZ(p.front(), start) < 0.6 && std::abs(p.front().y - start.y) < 0.5,
          "Large-origin start precision lost");
  require(distXZ(p.back(), goal) < 0.6 && std::abs(p.back().y - goal.y) < 0.5,
          "Large-origin goal precision lost");
  std::puts("PASS: Double-precision origin anchoring");
}

void testTileStreamingRemoveAndRebuild() {
  fr::Navigation nav;
  std::vector<float> tris;
  pushFloorQuad(tris, -20.f, 20.f, -5.f, 5.f, 0.f);
  require(nav.build({0, 0, 0}, tris, 0.35f, 1.8f, 0.4f, 45.f, 0.25f, 24),
          "Streaming navmesh build failed");

  const int tilesBefore = nav.tileCount();
  require(tilesBefore >= 4, "Need >=4 tiles for middle-tile streaming test");
  auto [midX, midY0] = nav.worldToTile({0.0, 0.0, -3.0});
  auto [midX2, midY1] = nav.worldToTile({0.0, 0.0, 3.0});
  (void)midX2;
  require(nav.removeTile(midX, midY0), "Failed to remove middle tile row 0");
  if (midY1 != midY0)
    nav.removeTile(midX, midY1);
  require(nav.tileCount() < tilesBefore, "Tile count did not decrease after removeTile");

  auto broken = nav.path({-15.0, 0.0, 0.0}, {15.0, 0.0, 0.0});
  require(broken.empty(), "Path should fail when middle tile band is removed");

  require(nav.buildTileAt(midX, midY0, tris), "Failed to rebuild middle tile row 0");
  if (midY1 != midY0)
    require(nav.buildTileAt(midX, midY1, tris), "Failed to rebuild middle tile row 1");
  require(nav.tileCount() == tilesBefore, "Tile count did not recover after buildTileAt");

  auto restored = nav.path({-15.0, 0.0, 0.0}, {15.0, 0.0, 0.0});
  require(restored.size() >= 2, "Path should succeed again after rebuilding middle tile");
  std::puts("PASS: Per-tile streaming removeTile & buildTileAt");
}

void testDynamicObstaclesBoxAndCylinder() {
  fr::Navigation nav;
  std::vector<float> tris;
  // Wide floor with a central wall at x in [-0.5, 0.5] leaving a 2m doorway in z in [-1, 1].
  pushFloorQuad(tris, -12.f, 12.f, -8.f, 8.f, 0.f);
  pushBoxWall(tris, -0.5f, 0.5f, -8.f, -1.0f, 0.f, 3.f);
  pushBoxWall(tris, -0.5f, 0.5f, 1.0f, 8.f, 0.f, 3.f);

  require(nav.build({0, 0, 0}, tris, 0.35f, 1.8f, 0.4f, 45.f, 0.2f, 48),
          "Doorway navmesh build failed");

  const glm::dvec3 start{-6.0, 0.0, 0.0};
  const glm::dvec3 goal{6.0, 0.0, 0.0};
  auto openPath = nav.path(start, goal);
  require(openPath.size() >= 2, "Expected open path through doorway");

  // Block doorway with box obstacle.
  uint32_t box = nav.addObstacleBox({0.0, 1.0, 0.0}, {0.9f, 1.5f, 1.4f}, 0.f);
  require(box != 0, "addObstacleBox returned 0");
  require(nav.obstacleCount() == 1, "obstacleCount should be 1 after box add");
  nav.flushObstacles();
  auto blockedBox = nav.path(start, goal);
  require(blockedBox.empty(), "Box obstacle should block the doorway");

  require(nav.removeObstacle(box), "removeObstacle(box) failed");
  nav.flushObstacles();
  require(nav.obstacleCount() == 0, "obstacleCount should be 0 after box remove");
  auto reopenedBox = nav.path(start, goal);
  require(reopenedBox.size() >= 2, "Doorway path should reopen after removing box");

  // Block doorway with cylinder obstacle.
  uint32_t cyl = nav.addObstacleCylinder({0.0, 0.0, 0.0}, 1.3f, 2.5f);
  require(cyl != 0, "addObstacleCylinder returned 0");
  nav.flushObstacles();
  auto blockedCyl = nav.path(start, goal);
  require(blockedCyl.empty(), "Cylinder obstacle should block the doorway");

  require(nav.removeObstacle(cyl), "removeObstacle(cyl) failed");
  nav.flushObstacles();
  auto reopenedCyl = nav.path(start, goal);
  require(reopenedCyl.size() >= 2, "Doorway path should reopen after removing cylinder");
  std::puts("PASS: Dynamic obstacles (box & cylinder) carve and restore paths");
}

void testCrowdMutualAvoidance() {
  fr::Navigation nav;
  std::vector<float> tris;
  pushFloorQuad(tris, -12.f, 12.f, -8.f, 8.f, 0.f);
  require(nav.build({0, 0, 0}, tris, 0.35f, 1.8f, 0.4f, 45.f, 0.25f, 24),
          "Crowd navmesh build failed");

  const float r = 0.45f;
  const glm::dvec3 aStart{-6.0, 0.0, 0.0};
  const glm::dvec3 bStart{6.0, 0.0, 0.0};
  int a = nav.addAgent(aStart, r, 1.8f, 3.0f, 10.0f, 2);
  int b = nav.addAgent(bStart, r, 1.8f, 3.0f, 10.0f, 2);
  require(a >= 0 && b >= 0 && a != b, "Failed to add 2 crowd agents");
  require(nav.activeAgentCount() == 2, "Expected 2 active crowd agents");
  require(nav.setAgentTarget(a, bStart) && nav.setAgentTarget(b, aStart),
          "Failed to set swapped crowd targets");

  double minSep = 1e9;
  const float dt = 1.f / 60.f;
  for (int step = 0; step < 60 * 8; ++step) {
    nav.stepCrowd(dt);
    auto sa = nav.agentState(a);
    auto sb = nav.agentState(b);
    require(sa.active && sb.active, "Crowd agent became inactive unexpectedly");
    double sep = distXZ(sa.pos, sb.pos);
    minSep = std::min(minSep, sep);
  }
  auto sa = nav.agentState(a);
  auto sb = nav.agentState(b);
  require(distXZ(sa.pos, bStart) < 1.2, "Agent A did not arrive near target");
  require(distXZ(sb.pos, aStart) < 1.2, "Agent B did not arrive near target");
  require(minSep > r, "Crowd agents collapsed onto each other during swap");
  std::puts("PASS: DetourCrowd head-on mutual avoidance");
}

void testGameBackwardCompatAndLuaNavApi() {
  namespace fs = std::filesystem;
  fs::path tmpDir = fs::temp_directory_path() / "farreach_nav_lua_test";
  std::error_code ec;
  fs::remove_all(tmpDir, ec);
  fs::create_directories(tmpDir, ec);
  fs::path scriptPath = tmpDir / "nav_test.lua";
  {
    std::ofstream out(scriptPath);
    out << R"LUA(
function start()
  -- Backward compatible world.* API with optional 6th tileSizeCells arg
  local okOld = world.build_navmesh(0.35, 1.8, 0.4, 45, 0.25, 24)
  if not okOld then state.err = "world.build_navmesh failed" return end
  local pOld = world.find_path(-8, 0, 0, 8, 0, 0)
  if #pOld < 2 then state.err = "world.find_path failed" return end

  -- New nav.* API
  local s0 = nav.stats()
  if not s0.built or s0.tiles < 2 then state.err = "nav.stats invalid" return end
  local box = nav.add_obstacle_box(0, 1, 0, 1.0, 1.5, 4.5, 0)
  if box == 0 then state.err = "nav.add_obstacle_box failed" return end
  nav.flush_obstacles()
  local pBlocked = nav.find_path(-8, 0, 0, 8, 0, 0)
  if #pBlocked ~= 0 then state.err = "obstacle did not block path" return end
  if not nav.remove_obstacle(box) then state.err = "nav.remove_obstacle failed" return end
  nav.flush_obstacles()
  local pOpen = nav.find_path(-8, 0, 0, 8, 0, 0)
  if #pOpen < 2 then state.err = "path did not reopen" return end

  local ag = nav.add_agent(world.self, 3.0, 8.0, 0.35, 1.8)
  if ag < 0 then state.err = "nav.add_agent failed" return end
  if not nav.set_target(ag, 6, 0, 0) then state.err = "nav.set_target failed" return end
  for i = 1, 90 do nav.step(1/60) end
  local ast = nav.agent_state(ag)
  if not ast.active or not ast.has_target or ast.pos.x <= -5.0 then
    state.err = "crowd agent did not move toward target"
    return
  end
  state.ok = true
  state.tiles = s0.tiles
  state.agent_x = ast.pos.x
end
)LUA";
  }

  fr::Object floor;
  floor.name = "Floor";
  floor.pos = {0.0, -0.5, 0.0};
  floor.body = fr::Body::Static;
  floor.size = {24.f, 1.f, 8.f};

  fr::Object npc;
  npc.name = "Npc";
  npc.pos = {-6.0, 0.0, 0.0};
  npc.body = fr::Body::Character;
  npc.height = 1.8f;
  npc.width = 0.35f;
  npc.script = scriptPath;

  fr::Camera cam{};
  fr::Game game({floor, npc}, cam, [](std::string) {}, {}, false, tmpDir);
  entt::entity npcEnt = game.findByGuid(npc.guid);
  require(npcEnt != entt::null, "NPC entity not found");

  fr::ReflectMap st;
  require(game.readScriptState(npcEnt, st), "Failed to read Lua script state");
  if (auto it = st.find("err"); it != st.end())
    throw std::runtime_error("Lua nav test error: " + it->second.asString());
  auto okIt = st.find("ok");
  require(okIt != st.end() && okIt->second.asBool(false),
          "Lua nav test did not set state.ok = true");

  // Destroying entity should cleanly remove its bound crowd agent.
  require(game.navStats().agents == 1, "Expected 1 crowd agent before destroy");
  game.mutableRegistry().emplace_or_replace<fr::PendingDestroy>(npcEnt);
  game.tickFixed(1.f / 60.f, {});
  require(game.navStats().agents == 0,
          "Bound crowd agent was not removed when entity was reaped");

  fs::remove_all(tmpDir, ec);
  std::puts("PASS: Backward-compatible world.* & Lua nav.* API + reap cleanup");
}

} // namespace

int main() {
  try {
    testTiledCrossTilePath();
    testDoublePrecisionOrigin();
    testTileStreamingRemoveAndRebuild();
    testDynamicObstaclesBoxAndCylinder();
    testCrowdMutualAvoidance();
    testGameBackwardCompatAndLuaNavApi();
    std::puts("ALL NAVIGATION TESTS PASSED");
    return 0;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
  }
}
