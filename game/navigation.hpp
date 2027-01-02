#pragma once
#include <Game.hpp>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <utility>
#include <vector>

namespace fr {

class Navigation {
public:
  static constexpr int kDefaultTileSizeCells = 48;
  static constexpr int kMaxTiles = 1024;
  static constexpr int kMaxObstacles = 256;
  static constexpr int kMaxCrowdAgents = 128;
  static constexpr int kMaxLayersPerTile = 8;
  static constexpr int kObstacleUpdatesPerStep = 4;

  void clear();

  // Builds a tiled dtNavMesh + dtTileCache anchored at double-precision `origin`.
  // `triangles` are flat XYZ triplets (9 floats per triangle) in local space relative to `origin`.
  bool build(glm::dvec3 origin, const std::vector<float> &triangles,
             float radius, float height, float climb, float slope, float cell,
             int tileSizeCells = kDefaultTileSizeCells);

  // Streaming-ready per-tile API (tx, ty are tile grid coordinates relative to `origin`).
  // `localTriangles` are flat XYZ triplets in local space relative to `origin`.
  bool buildTileAt(int tx, int ty, const std::vector<float> &localTriangles);
  bool removeTile(int tx, int ty);
  int tileCount() const;
  glm::dvec3 origin() const;
  float borderWidth() const;
  std::pair<int, int> worldToTile(glm::dvec3 worldPos) const;

  // Pathfinding across all tiles with dynamic obstacles respected.
  std::vector<glm::dvec3> path(glm::dvec3 start, glm::dvec3 goal) const;

  // Dynamic obstacles backed by dtTileCache (return nonzero handle, or 0 on failure).
  uint32_t addObstacleCylinder(glm::dvec3 centerBottom, float radius, float height);
  uint32_t addObstacleBox(glm::dvec3 center, glm::vec3 halfExtents, float yawDeg = 0.f);
  bool removeObstacle(uint32_t handle);
  void clearObstacles();
  int obstacleCount() const;
  void updateObstacles(float dt, int maxUpdates = kObstacleUpdatesPerStep);
  void flushObstacles();

  // DetourCrowd multi-agent steering & local avoidance.
  // Returns agent slot handle >= 0 (Detour crowd index) or -1 on failure.
  int addAgent(glm::dvec3 pos, float radius, float height, float maxSpeed,
               float maxAccel, int avoidanceQuality = 2);
  bool removeAgent(int id);
  bool setAgentTarget(int id, glm::dvec3 target);
  bool stopAgent(int id);
  bool setAgentParams(int id, float maxSpeed, float maxAccel);
  bool syncAgentPosition(int id, glm::dvec3 pos);
  void stepCrowd(float dt);
  CrowdAgentState agentState(int id) const;
  int activeAgentCount() const;
  void clearCrowd();

  NavStats stats() const;
  bool isBuilt() const { return data != nullptr; }

private:
  struct Data;
  std::shared_ptr<Data> data;
};

} // namespace fr
