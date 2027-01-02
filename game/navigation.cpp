#include "navigation.hpp"
#include <DetourAlloc.h>
#include <DetourCommon.h>
#include <DetourCrowd.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <DetourTileCache.h>
#include <DetourTileCacheBuilder.h>
#include <Recast.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <unordered_set>
#include <vector>

namespace fr {
namespace {

constexpr int kMaxTileDimBytes = 255; // dtTileCacheLayerHeader width/height are unsigned char
constexpr int kMaxPolysQuery = 2048;
constexpr int kLinearArenaBytes = 64 * 1024;
constexpr float kMaxQueryLocalCoord = 100000.f;
constexpr float kPi = 3.14159265358979323846f;

struct PassthroughCompressor final : dtTileCacheCompressor {
  int maxCompressedSize(const int bufferSize) override { return bufferSize; }
  dtStatus compress(const unsigned char *buffer, const int bufferSize,
                    unsigned char *compressed, const int maxCompressedSize,
                    int *compressedSize) override {
    if (!buffer || !compressed || bufferSize < 0 || bufferSize > maxCompressedSize)
      return DT_FAILURE | DT_INVALID_PARAM;
    if (bufferSize > 0)
      std::memcpy(compressed, buffer, size_t(bufferSize));
    if (compressedSize)
      *compressedSize = bufferSize;
    return DT_SUCCESS;
  }
  dtStatus decompress(const unsigned char *compressed, const int compressedSize,
                      unsigned char *buffer, const int maxBufferSize,
                      int *bufferSize) override {
    if (!compressed || !buffer || compressedSize < 0 ||
        compressedSize > maxBufferSize)
      return DT_FAILURE | DT_INVALID_PARAM;
    if (compressedSize > 0)
      std::memcpy(buffer, compressed, size_t(compressedSize));
    if (bufferSize)
      *bufferSize = compressedSize;
    return DT_SUCCESS;
  }
};

struct LinearAllocator final : dtTileCacheAlloc {
  unsigned char *buffer = nullptr;
  size_t capacity = 0;
  size_t top = 0;
  std::vector<void *> overflow;

  explicit LinearAllocator(size_t cap) : capacity(cap) {
    buffer = static_cast<unsigned char *>(dtAlloc(cap, DT_ALLOC_PERM));
  }
  ~LinearAllocator() override {
    reset();
    dtFree(buffer);
  }
  void reset() override {
    top = 0;
    for (void *p : overflow)
      dtFree(p);
    overflow.clear();
  }
  void *alloc(const size_t size) override {
    if (!size)
      return nullptr;
    const size_t aligned = (size + 15u) & ~size_t(15u);
    if (buffer && top + aligned <= capacity) {
      unsigned char *ptr = buffer + top;
      top += aligned;
      return ptr;
    }
    void *ptr = dtAlloc(size, DT_ALLOC_TEMP);
    if (ptr)
      overflow.push_back(ptr);
    return ptr;
  }
  void free(void *) override {
    // Freed in reset().
  }
};

struct MeshProcess final : dtTileCacheMeshProcess {
  void process(dtNavMeshCreateParams *params, unsigned char *polyAreas,
               unsigned short *polyFlags) override {
    for (int i = 0; i < params->polyCount; ++i) {
      if (polyAreas[i] != DT_TILECACHE_NULL_AREA)
        polyFlags[i] = 1;
    }
  }
};

bool isFiniteVec3(const glm::dvec3 &v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool isFiniteVec3(const glm::vec3 &v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

uint32_t nextPow2(uint32_t v) {
  if (v <= 1)
    return 1;
  --v;
  v |= v >> 1;
  v |= v >> 2;
  v |= v >> 4;
  v |= v >> 8;
  v |= v >> 16;
  return v + 1;
}

int ilog2(uint32_t v) {
  int r = 0;
  while (v > 1) {
    v >>= 1;
    ++r;
  }
  return r;
}

void initCrowdAvoidance(dtCrowd &crowd) {
  dtObstacleAvoidanceParams params{};
  std::memcpy(&params, crowd.getObstacleAvoidanceParams(0), sizeof(params));

  // Quality 0: Low
  params.velBias = 0.5f;
  params.adaptiveDivs = 5;
  params.adaptiveRings = 2;
  params.adaptiveDepth = 1;
  crowd.setObstacleAvoidanceParams(0, &params);

  // Quality 1: Medium
  params.velBias = 0.5f;
  params.adaptiveDivs = 5;
  params.adaptiveRings = 2;
  params.adaptiveDepth = 2;
  crowd.setObstacleAvoidanceParams(1, &params);

  // Quality 2: Good (default)
  params.velBias = 0.5f;
  params.adaptiveDivs = 7;
  params.adaptiveRings = 2;
  params.adaptiveDepth = 3;
  crowd.setObstacleAvoidanceParams(2, &params);

  // Quality 3: High
  params.velBias = 0.5f;
  params.adaptiveDivs = 7;
  params.adaptiveRings = 3;
  params.adaptiveDepth = 3;
  crowd.setObstacleAvoidanceParams(3, &params);
}

struct TileLayerData {
  unsigned char *data = nullptr;
  int size = 0;
};

struct BuildConfig {
  float cell = 0.2f;
  float cellHeight = 0.1f;
  float agentRadius = 0.35f;
  float agentHeight = 1.8f;
  float agentClimb = 0.4f;
  float walkableSlope = 45.f;
  int walkableHeight = 18;
  int walkableClimb = 4;
  int walkableRadius = 2;
  int borderSize = 5;
  int tileSizeCells = Navigation::kDefaultTileSizeCells;
  float gridBmin[3]{};
  float gridBmax[3]{};
  int gridTilesX = 0;
  int gridTilesY = 0;
};

bool rasterizeTileLayers(const BuildConfig &bc, int tx, int ty,
                         const std::vector<float> &localTriangles,
                         PassthroughCompressor &comp,
                         std::vector<TileLayerData> &outLayers) {
  outLayers.clear();
  if (localTriangles.size() < 9)
    return true;

  const float tileWorldSize = float(bc.tileSizeCells) * bc.cell;
  const float borderWorld = float(bc.borderSize) * bc.cell;

  rcConfig cfg{};
  cfg.cs = bc.cell;
  cfg.ch = bc.cellHeight;
  cfg.walkableSlopeAngle = bc.walkableSlope;
  cfg.walkableHeight = bc.walkableHeight;
  cfg.walkableClimb = bc.walkableClimb;
  cfg.walkableRadius = bc.walkableRadius;
  cfg.maxEdgeLen = 12;
  cfg.maxSimplificationError = 1.3f;
  cfg.minRegionArea = rcSqr(8);
  cfg.mergeRegionArea = rcSqr(20);
  cfg.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
  cfg.tileSize = bc.tileSizeCells;
  cfg.borderSize = bc.borderSize;
  cfg.width = bc.tileSizeCells + bc.borderSize * 2;
  cfg.height = bc.tileSizeCells + bc.borderSize * 2;
  cfg.detailSampleDist = 6.f * bc.cell;
  cfg.detailSampleMaxError = bc.cellHeight;

  cfg.bmin[0] = bc.gridBmin[0] + float(tx) * tileWorldSize - borderWorld;
  cfg.bmin[1] = bc.gridBmin[1];
  cfg.bmin[2] = bc.gridBmin[2] + float(ty) * tileWorldSize - borderWorld;
  cfg.bmax[0] = bc.gridBmin[0] + float(tx + 1) * tileWorldSize + borderWorld;
  cfg.bmax[1] = bc.gridBmax[1];
  cfg.bmax[2] = bc.gridBmin[2] + float(ty + 1) * tileWorldSize + borderWorld;

  if (cfg.width <= 0 || cfg.height <= 0 || cfg.width > kMaxTileDimBytes ||
      cfg.height > kMaxTileDimBytes)
    return false;

  // Gather triangles whose AABB overlaps this tile's expanded bounds.
  const int totalTris = int(localTriangles.size() / 9);
  std::vector<float> tileVerts;
  std::vector<int> tileIndices;
  tileVerts.reserve(256 * 9);
  tileIndices.reserve(256 * 3);
  int addedTris = 0;
  const float *src = localTriangles.data();
  for (int t = 0; t < totalTris; ++t) {
    const float *v = src + t * 9;
    float tminX = std::min({v[0], v[3], v[6]});
    float tmaxX = std::max({v[0], v[3], v[6]});
    if (tmaxX < cfg.bmin[0] || tminX > cfg.bmax[0])
      continue;
    float tminZ = std::min({v[2], v[5], v[8]});
    float tmaxZ = std::max({v[2], v[5], v[8]});
    if (tmaxZ < cfg.bmin[2] || tminZ > cfg.bmax[2])
      continue;
    float tminY = std::min({v[1], v[4], v[7]});
    float tmaxY = std::max({v[1], v[4], v[7]});
    if (tmaxY < cfg.bmin[1] || tminY > cfg.bmax[1])
      continue;
    const int base = addedTris * 3;
    tileVerts.insert(tileVerts.end(), v, v + 9);
    tileIndices.push_back(base);
    tileIndices.push_back(base + 1);
    tileIndices.push_back(base + 2);
    ++addedTris;
  }
  if (addedTris == 0)
    return true;

  rcContext ctx(false);
  rcHeightfield *solid = rcAllocHeightfield();
  if (!solid)
    return false;
  if (!rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin,
                           cfg.bmax, cfg.cs, cfg.ch)) {
    rcFreeHeightField(solid);
    return false;
  }

  std::vector<unsigned char> areas(addedTris, RC_NULL_AREA);
  rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, tileVerts.data(),
                          addedTris * 3, tileIndices.data(), addedTris,
                          areas.data());
  if (!rcRasterizeTriangles(&ctx, tileVerts.data(), addedTris * 3,
                            tileIndices.data(), areas.data(), addedTris,
                            *solid, cfg.walkableClimb)) {
    rcFreeHeightField(solid);
    return false;
  }

  rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
  rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
  rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

  rcCompactHeightfield *chf = rcAllocCompactHeightfield();
  if (!chf) {
    rcFreeHeightField(solid);
    return false;
  }
  bool ok = rcBuildCompactHeightfield(&ctx, cfg.walkableHeight,
                                      cfg.walkableClimb, *solid, *chf);
  rcFreeHeightField(solid);
  if (!ok) {
    rcFreeCompactHeightfield(chf);
    return false;
  }
  if (chf->spanCount == 0) {
    rcFreeCompactHeightfield(chf);
    return true;
  }
  if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf)) {
    rcFreeCompactHeightfield(chf);
    return false;
  }

  rcHeightfieldLayerSet *lset = rcAllocHeightfieldLayerSet();
  if (!lset) {
    rcFreeCompactHeightfield(chf);
    return false;
  }
  ok = rcBuildHeightfieldLayers(&ctx, *chf, cfg.borderSize, cfg.walkableHeight,
                                *lset);
  rcFreeCompactHeightfield(chf);
  if (!ok) {
    rcFreeHeightfieldLayerSet(lset);
    return false;
  }

  const int layerCount = std::min(lset->nlayers, Navigation::kMaxLayersPerTile);
  for (int i = 0; i < layerCount; ++i) {
    const rcHeightfieldLayer *layer = &lset->layers[i];
    dtTileCacheLayerHeader header{};
    header.magic = DT_TILECACHE_MAGIC;
    header.version = DT_TILECACHE_VERSION;
    header.tx = tx;
    header.ty = ty;
    header.tlayer = i;
    rcVcopy(header.bmin, layer->bmin);
    rcVcopy(header.bmax, layer->bmax);
    header.width = static_cast<unsigned char>(layer->width);
    header.height = static_cast<unsigned char>(layer->height);
    header.minx = static_cast<unsigned char>(layer->minx);
    header.maxx = static_cast<unsigned char>(layer->maxx);
    header.miny = static_cast<unsigned char>(layer->miny);
    header.maxy = static_cast<unsigned char>(layer->maxy);
    header.hmin = static_cast<unsigned short>(layer->hmin);
    header.hmax = static_cast<unsigned short>(layer->hmax);

    TileLayerData tld{};
    dtStatus status = dtBuildTileCacheLayer(&comp, &header, layer->heights,
                                            layer->areas, layer->cons,
                                            &tld.data, &tld.size);
    if (dtStatusFailed(status)) {
      rcFreeHeightfieldLayerSet(lset);
      for (auto &prev : outLayers)
        dtFree(prev.data);
      outLayers.clear();
      return false;
    }
    outLayers.push_back(tld);
  }

  rcFreeHeightfieldLayerSet(lset);
  return true;
}

} // namespace

struct Navigation::Data {
  glm::dvec3 origin{};
  BuildConfig cfg{};
  LinearAllocator talloc{kLinearArenaBytes};
  PassthroughCompressor tcomp;
  MeshProcess tmproc;
  dtNavMesh *mesh = nullptr;
  dtNavMeshQuery *query = nullptr;
  dtTileCache *tileCache = nullptr;
  dtCrowd *crowd = nullptr;
  float crowdMaxRadius = 0.f;
  float searchRadius = 1.f;
  float searchHeight = 1.8f;
  std::unordered_set<dtObstacleRef> obstacles;
  std::vector<bool> activeAgents;
  std::vector<bool> agentHasTarget;

  ~Data() {
    // Destroy in strict reverse dependency order so zero dangling dtNavMesh* pointers remain.
    if (crowd) {
      dtFreeCrowd(crowd);
      crowd = nullptr;
    }
    if (tileCache) {
      dtFreeTileCache(tileCache);
      tileCache = nullptr;
    }
    if (query) {
      dtFreeNavMeshQuery(query);
      query = nullptr;
    }
    if (mesh) {
      dtFreeNavMesh(mesh);
      mesh = nullptr;
    }
  }

  bool ensureCrowd(float requiredRadius) {
    if (crowd && requiredRadius <= crowdMaxRadius + 1e-4f)
      return true;
    if (crowd) {
      // Cannot grow maxAgentRadius without re-initializing; refuse if agents active.
      for (bool a : activeAgents)
        if (a)
          return false;
      dtFreeCrowd(crowd);
      crowd = nullptr;
    }
    dtCrowd *c = dtAllocCrowd();
    if (!c)
      return false;
    const float maxR = std::max({cfg.agentRadius, requiredRadius, 0.5f});
    if (!c->init(Navigation::kMaxCrowdAgents, maxR, mesh)) {
      dtFreeCrowd(c);
      return false;
    }
    initCrowdAvoidance(*c);
    crowd = c;
    crowdMaxRadius = maxR;
    activeAgents.assign(Navigation::kMaxCrowdAgents, false);
    agentHasTarget.assign(Navigation::kMaxCrowdAgents, false);
    return true;
  }

  bool findNearest(glm::dvec3 worldPos, float *outLocal, dtPolyRef *outRef) const {
    if (!query || !isFiniteVec3(worldPos))
      return false;
    glm::vec3 local(worldPos - origin);
    for (int i = 0; i < 3; ++i)
      if (!(std::abs(local[i]) < kMaxQueryLocalCoord))
        return false;
    dtQueryFilter filter;
    const float ext[3]{searchRadius, searchHeight, searchRadius};
    dtPolyRef ref = 0;
    dtStatus st = query->findNearestPoly(&local.x, ext, &filter, &ref, outLocal);
    if (dtStatusFailed(st) || !ref)
      return false;
    if (outRef)
      *outRef = ref;
    return true;
  }

  int countNavMeshTiles() const {
    if (!mesh)
      return 0;
    int n = 0;
    const int maxT = mesh->getMaxTiles();
    for (int i = 0; i < maxT; ++i) {
      const dtMeshTile *t = const_cast<const dtNavMesh *>(mesh)->getTile(i);
      if (t && t->header)
        ++n;
    }
    return n;
  }

  void flushAllObstacles() {
    if (!tileCache || !mesh)
      return;
    bool upToDate = false;
    for (int iter = 0; iter < 4096 && !upToDate; ++iter) {
      if (dtStatusFailed(tileCache->update(0.f, mesh, &upToDate)))
        break;
    }
  }

  void revalidateCrowdAfterTileChange() {
    if (!crowd || !mesh || !query)
      return;
    for (int i = 0; i < Navigation::kMaxCrowdAgents; ++i) {
      if (!activeAgents[i])
        continue;
      dtCrowdAgent *ag = crowd->getEditableAgent(i);
      if (!ag || !ag->active)
        continue;
      const dtPolyRef curRef = ag->corridor.getFirstPoly();
      bool corridorValid = curRef && mesh->isValidPolyRef(curRef);
      if (corridorValid) {
        const dtPolyRef *pathPolys = ag->corridor.getPath();
        const int pathCount = ag->corridor.getPathCount();
        for (int pi = 1; pi < pathCount; ++pi) {
          if (!mesh->isValidPolyRef(pathPolys[pi])) {
            corridorValid = false;
            break;
          }
        }
      }
      const bool posValid = curRef && mesh->isValidPolyRef(curRef);
      const bool tgtValid = !agentHasTarget[i] ||
                            (ag->targetRef && mesh->isValidPolyRef(ag->targetRef));
      if (!posValid) {
        float nearest[3]{};
        dtPolyRef ref = 0;
        dtQueryFilter filter;
        const float ext[3]{searchRadius, searchHeight, searchRadius};
        if (dtStatusSucceed(
                query->findNearestPoly(ag->npos, ext, &filter, &ref, nearest)) &&
            ref) {
          ag->corridor.reset(ref, nearest);
          ag->boundary.reset();
        } else {
          ag->corridor.reset(0, ag->npos);
          ag->boundary.reset();
          ag->targetState = DT_CROWDAGENT_TARGET_NONE;
          ag->targetRef = 0;
          agentHasTarget[i] = false;
          continue;
        }
      }
      if (!tgtValid) {
        ag->targetState = DT_CROWDAGENT_TARGET_NONE;
        ag->targetRef = 0;
        agentHasTarget[i] = false;
      } else if (agentHasTarget[i] && ag->targetRef && !corridorValid) {
        crowd->requestMoveTarget(i, ag->targetRef, ag->targetPos);
      }
    }
  }
};

void Navigation::clear() { data.reset(); }

bool Navigation::build(glm::dvec3 origin, const std::vector<float> &triangles,
                       float radius, float height, float climb, float slope,
                       float cell, int tileSizeCells) {
  clear();
  if (!isFiniteVec3(origin) || triangles.size() < 9 ||
      !(radius >= 0.f && radius <= 10.f && height >= 0.3f && height <= 20.f &&
        climb >= 0.f && climb < height && slope >= 0.f && slope < 90.f &&
        cell >= 0.025f && cell <= 2.f && radius <= 100.f * cell))
    return false;

  const int triCount = int(triangles.size() / 9);
  const float *verts = triangles.data();

  float bmin[3], bmax[3];
  rcCalcBounds(verts, triCount * 3, bmin, bmax);

  const float ch = std::min({cell * 0.5f, height / 3.f, 0.1f});
  const int walkableHeight = int(std::ceil(height / ch));
  const int walkableClimb = int(std::floor(climb / ch));
  const int walkableRadius = int(std::ceil(radius / cell));
  const int borderSize = walkableRadius + 3;

  // Ensure tileSizeCells + 2*borderSize fits into dtTileCacheLayerHeader's unsigned char dims.
  const int maxTileCells = std::max(8, kMaxTileDimBytes - borderSize * 2);
  int effectiveTileCells = std::clamp(tileSizeCells, 8, maxTileCells);

  for (int i = 0; i < 3; ++i) {
    if (!(std::isfinite(bmin[i]) && std::isfinite(bmax[i])))
      return false;
    bmin[i] -= (i == 1 ? ch : cell);
    bmax[i] += (i == 1 ? height : cell);
    const float span = bmax[i] - bmin[i];
    if (!(span > 0.f &&
          span <= (i == 1 ? ch * float(RC_SPAN_MAX_HEIGHT) : cell * 16000.f)))
      return false;
  }

  int gw = 0, gh = 0;
  rcCalcGridSize(bmin, bmax, cell, &gw, &gh);
  if (gw <= 0 || gh <= 0 || int64_t(gw) * int64_t(gh) > 16000000)
    return false;

  int gridTilesX = (gw + effectiveTileCells - 1) / effectiveTileCells;
  int gridTilesY = (gh + effectiveTileCells - 1) / effectiveTileCells;
  if (gridTilesX <= 0 || gridTilesY <= 0)
    return false;

  // Auto-grow tile size if grid would exceed kMaxTiles.
  while (gridTilesX * gridTilesY > kMaxTiles && effectiveTileCells < maxTileCells) {
    effectiveTileCells = std::min(maxTileCells, effectiveTileCells * 2);
    gridTilesX = (gw + effectiveTileCells - 1) / effectiveTileCells;
    gridTilesY = (gh + effectiveTileCells - 1) / effectiveTileCells;
  }
  if (gridTilesX * gridTilesY > kMaxTiles)
    return false;

  auto result = std::make_shared<Data>();
  result->origin = origin;
  result->searchRadius = std::max(radius + cell * 2.f, cell * 4.f);
  result->searchHeight = std::max(height, 1.f);

  BuildConfig &bc = result->cfg;
  bc.cell = cell;
  bc.cellHeight = ch;
  bc.agentRadius = radius;
  bc.agentHeight = height;
  bc.agentClimb = climb;
  bc.walkableSlope = slope;
  bc.walkableHeight = walkableHeight;
  bc.walkableClimb = walkableClimb;
  bc.walkableRadius = walkableRadius;
  bc.borderSize = borderSize;
  bc.tileSizeCells = effectiveTileCells;
  rcVcopy(bc.gridBmin, bmin);
  rcVcopy(bc.gridBmax, bmax);
  bc.gridTilesX = gridTilesX;
  bc.gridTilesY = gridTilesY;

  const uint32_t maxTilesPow2 = uint32_t(kMaxTiles);
  const int tileBits = ilog2(nextPow2(maxTilesPow2));
  const int polyBits = std::max(1, 22 - tileBits);
  const int maxPolys = 1 << polyBits;
  const float tileWorldSize = float(effectiveTileCells) * cell;

  result->mesh = dtAllocNavMesh();
  if (!result->mesh)
    return false;
  dtNavMeshParams navParams{};
  rcVcopy(navParams.orig, bc.gridBmin);
  navParams.tileWidth = tileWorldSize;
  navParams.tileHeight = tileWorldSize;
  navParams.maxTiles = kMaxTiles;
  navParams.maxPolys = maxPolys;
  if (dtStatusFailed(result->mesh->init(&navParams)))
    return false;

  result->query = dtAllocNavMeshQuery();
  if (!result->query || dtStatusFailed(result->query->init(result->mesh, 8192)))
    return false;

  result->tileCache = dtAllocTileCache();
  if (!result->tileCache)
    return false;
  dtTileCacheParams tcParams{};
  rcVcopy(tcParams.orig, bc.gridBmin);
  tcParams.cs = cell;
  tcParams.ch = ch;
  tcParams.width = effectiveTileCells;
  tcParams.height = effectiveTileCells;
  tcParams.walkableHeight = height;
  tcParams.walkableRadius = radius;
  tcParams.walkableClimb = climb;
  tcParams.maxSimplificationError = 1.3f;
  tcParams.maxTiles = kMaxTiles;
  tcParams.maxObstacles = kMaxObstacles;
  if (dtStatusFailed(result->tileCache->init(&tcParams, &result->talloc,
                                             &result->tcomp, &result->tmproc)))
    return false;

  int builtTiles = 0;
  std::vector<TileLayerData> layers;
  for (int ty = 0; ty < gridTilesY; ++ty) {
    for (int tx = 0; tx < gridTilesX; ++tx) {
      if (!rasterizeTileLayers(bc, tx, ty, triangles, result->tcomp, layers))
        return false;
      for (const auto &ld : layers) {
        dtCompressedTileRef tcRef = 0;
        if (dtStatusFailed(result->tileCache->addTile(
                ld.data, ld.size, DT_COMPRESSEDTILE_FREE_DATA, &tcRef))) {
          dtFree(ld.data);
          continue;
        }
        if (dtStatusSucceed(
                result->tileCache->buildNavMeshTile(tcRef, result->mesh))) {
          ++builtTiles;
        }
      }
      layers.clear();
    }
  }

  if (builtTiles == 0 || result->countNavMeshTiles() == 0)
    return false;

  result->ensureCrowd(std::max(radius, 0.5f));
  data = std::move(result);
  return true;
}

bool Navigation::buildTileAt(int tx, int ty,
                             const std::vector<float> &localTriangles) {
  if (!data || !data->tileCache || !data->mesh)
    return false;

  // Keep the grid origin fixed in XZ. A new chunk can contain floors above
  // or below the height range of the original scene.
  auto &cfg = data->cfg;
  for (size_t i = 1; i < localTriangles.size(); i += 3) {
    cfg.gridBmin[1] =
        std::min(cfg.gridBmin[1], localTriangles[i] - cfg.cellHeight);
    cfg.gridBmax[1] =
        std::max(cfg.gridBmax[1], localTriangles[i] + cfg.agentHeight);
  }
  // Remove any existing layers at (tx, ty) first.
  removeTile(tx, ty);

  std::vector<TileLayerData> layers;
  if (!rasterizeTileLayers(data->cfg, tx, ty, localTriangles, data->tcomp,
                           layers))
    return false;

  bool anyAdded = false;
  for (const auto &ld : layers) {
    dtCompressedTileRef tcRef = 0;
    if (dtStatusFailed(data->tileCache->addTile(
            ld.data, ld.size, DT_COMPRESSEDTILE_FREE_DATA, &tcRef))) {
      dtFree(ld.data);
      continue;
    }
    if (dtStatusSucceed(
            data->tileCache->buildNavMeshTile(tcRef, data->mesh))) {
      anyAdded = true;
    }
  }

  // If any active dynamic obstacles overlap this tile, re-mark them cleanly.
  if (anyAdded && !data->obstacles.empty()) {
    const float tileWorld = float(data->cfg.tileSizeCells) * data->cfg.cell;
    const float tbmin[3]{
        data->cfg.gridBmin[0] + float(tx) * tileWorld,
        data->cfg.gridBmin[1],
        data->cfg.gridBmin[2] + float(ty) * tileWorld};
    const float tbmax[3]{
        tbmin[0] + tileWorld,
        data->cfg.gridBmax[1],
        tbmin[2] + tileWorld};
    dtCompressedTileRef refs[kMaxLayersPerTile * 2];
    const int nrefs = data->tileCache->getTilesAt(tx, ty, refs,
                                                  int(std::size(refs)));
    for (int i = 0; i < data->tileCache->getObstacleCount(); ++i) {
      auto *ob = const_cast<dtTileCacheObstacle *>(
          data->tileCache->getObstacle(i));
      if (!ob || ob->state == DT_OBSTACLE_EMPTY ||
          ob->state == DT_OBSTACLE_REMOVING)
        continue;
      float obmin[3], obmax[3];
      data->tileCache->getObstacleBounds(ob, obmin, obmax);
      if (!dtOverlapBounds(tbmin, tbmax, obmin, obmax))
        continue;
      for (int r = 0; r < nrefs; ++r) {
        bool found = false;
        for (int j = 0; j < int(ob->ntouched); ++j)
          if (ob->touched[j] == refs[r]) {
            found = true;
            break;
          }
        if (!found && ob->ntouched < DT_MAX_TOUCHED_TILES)
          ob->touched[ob->ntouched++] = refs[r];
      }
    }
    data->tileCache->buildNavMeshTilesAt(tx, ty, data->mesh);
  }

  data->revalidateCrowdAfterTileChange();
  return anyAdded;
}

bool Navigation::removeTile(int tx, int ty) {
  if (!data || !data->tileCache || !data->mesh)
    return false;
  dtCompressedTileRef refs[kMaxLayersPerTile * 4];
  const int nrefs =
      data->tileCache->getTilesAt(tx, ty, refs, int(std::size(refs)));
  bool removed = false;
  for (int i = 0; i < nrefs; ++i) {
    // Also remove from any obstacle's touched/pending lists.
    for (int oi = 0; oi < data->tileCache->getObstacleCount(); ++oi) {
      auto *ob = const_cast<dtTileCacheObstacle *>(
          data->tileCache->getObstacle(oi));
      if (!ob || ob->state == DT_OBSTACLE_EMPTY)
        continue;
      for (int j = 0; j < int(ob->ntouched);) {
        if (ob->touched[j] == refs[i])
          ob->touched[j] = ob->touched[--ob->ntouched];
        else
          ++j;
      }
      for (int j = 0; j < int(ob->npending);) {
        if (ob->pending[j] == refs[i])
          ob->pending[j] = ob->pending[--ob->npending];
        else
          ++j;
      }
    }
    unsigned char *rawData = nullptr;
    int rawSize = 0;
    if (dtStatusSucceed(
            data->tileCache->removeTile(refs[i], &rawData, &rawSize))) {
      // DT_COMPRESSEDTILE_FREE_DATA is freed by removeTile when outData is null;
      // since we passed outData we free it explicitly if non-null.
      if (rawData)
        dtFree(rawData);
      removed = true;
    }
  }
  for (int layer = 0; layer < kMaxLayersPerTile * 4; ++layer) {
    dtTileRef nref = data->mesh->getTileRefAt(tx, ty, layer);
    if (nref) {
      data->mesh->removeTile(nref, nullptr, nullptr);
      removed = true;
    }
  }
  if (removed)
    data->revalidateCrowdAfterTileChange();
  return removed;
}

glm::dvec3 Navigation::origin() const {
  return data ? data->origin : glm::dvec3{};
}
float Navigation::borderWidth() const {
  return data ? data->cfg.cell * data->cfg.borderSize : 0.f;
}
int Navigation::tileCount() const {
  return data ? data->countNavMeshTiles() : 0;
}

std::pair<int, int> Navigation::worldToTile(glm::dvec3 worldPos) const {
  if (!data)
    return {0, 0};
  const float tileWorld = float(data->cfg.tileSizeCells) * data->cfg.cell;
  if (!(tileWorld > 0.f))
    return {0, 0};
  const glm::vec3 local(worldPos - data->origin);
  const int tx = int(std::floor((local.x - data->cfg.gridBmin[0]) / tileWorld));
  const int ty = int(std::floor((local.z - data->cfg.gridBmin[2]) / tileWorld));
  return {tx, ty};
}

std::vector<glm::dvec3> Navigation::path(glm::dvec3 start,
                                         glm::dvec3 goal) const {
  if (!data || !data->query)
    return {};
  float a[3]{}, b[3]{};
  dtPolyRef from = 0, to = 0;
  if (!data->findNearest(start, a, &from) || !data->findNearest(goal, b, &to))
    return {};
  dtQueryFilter filter;
  dtPolyRef corridor[kMaxPolysQuery];
  int n = 0;
  dtStatus status = data->query->findPath(from, to, a, b, &filter, corridor, &n,
                                          kMaxPolysQuery);
  if (dtStatusFailed(status) || !n || corridor[n - 1] != to ||
      (status & (DT_PARTIAL_RESULT | DT_BUFFER_TOO_SMALL)))
    return {};
  float points[kMaxPolysQuery * 3];
  int count = 0;
  status = data->query->findStraightPath(a, b, corridor, n, points, nullptr,
                                         nullptr, &count, kMaxPolysQuery);
  if (dtStatusFailed(status) || (status & DT_BUFFER_TOO_SMALL))
    return {};
  std::vector<glm::dvec3> out;
  out.reserve(size_t(count));
  for (int i = 0; i < count * 3; i += 3) {
    out.push_back(data->origin +
                  glm::dvec3(points[i], points[i + 1], points[i + 2]));
  }
  return out;
}

uint32_t Navigation::addObstacleCylinder(glm::dvec3 centerBottom, float radius,
                                         float height) {
  if (!data || !data->tileCache || !isFiniteVec3(centerBottom) ||
      !(std::isfinite(radius) && radius > 0.01f && std::isfinite(height) &&
        height > 0.01f))
    return 0;
  if (data->obstacles.size() >= size_t(kMaxObstacles))
    return 0;
  const glm::vec3 local(centerBottom - data->origin);
  dtObstacleRef ref = 0;
  dtStatus st =
      data->tileCache->addObstacle(&local.x, radius, height, &ref);
  if (st == (DT_FAILURE | DT_BUFFER_TOO_SMALL)) {
    data->flushAllObstacles();
    st = data->tileCache->addObstacle(&local.x, radius, height, &ref);
  }
  if (dtStatusFailed(st) || !ref)
    return 0;
  data->obstacles.insert(ref);
  return uint32_t(ref);
}

uint32_t Navigation::addObstacleBox(glm::dvec3 center, glm::vec3 halfExtents,
                                    float yawDeg) {
  if (!data || !data->tileCache || !isFiniteVec3(center) ||
      !isFiniteVec3(halfExtents) || !std::isfinite(yawDeg) ||
      !(halfExtents.x > 0.01f && halfExtents.y > 0.01f &&
        halfExtents.z > 0.01f))
    return 0;
  if (data->obstacles.size() >= size_t(kMaxObstacles))
    return 0;
  const glm::vec3 local(center - data->origin);
  const float yawRad = yawDeg * (kPi / 180.f);
  dtObstacleRef ref = 0;
  dtStatus st = data->tileCache->addBoxObstacle(&local.x, &halfExtents.x,
                                                yawRad, &ref);
  if (st == (DT_FAILURE | DT_BUFFER_TOO_SMALL)) {
    data->flushAllObstacles();
    st = data->tileCache->addBoxObstacle(&local.x, &halfExtents.x, yawRad,
                                         &ref);
  }
  if (dtStatusFailed(st) || !ref)
    return 0;
  data->obstacles.insert(ref);
  return uint32_t(ref);
}

bool Navigation::removeObstacle(uint32_t handle) {
  if (!data || !data->tileCache || handle == 0)
    return false;
  auto it = data->obstacles.find(dtObstacleRef(handle));
  if (it == data->obstacles.end())
    return false;
  dtStatus st = data->tileCache->removeObstacle(dtObstacleRef(handle));
  if (st == (DT_FAILURE | DT_BUFFER_TOO_SMALL)) {
    data->flushAllObstacles();
    st = data->tileCache->removeObstacle(dtObstacleRef(handle));
  }
  if (dtStatusFailed(st))
    return false;
  data->obstacles.erase(it);
  return true;
}

void Navigation::clearObstacles() {
  if (!data || !data->tileCache)
    return;
  std::vector<dtObstacleRef> refs(data->obstacles.begin(),
                                  data->obstacles.end());
  for (dtObstacleRef r : refs)
    removeObstacle(uint32_t(r));
  data->flushAllObstacles();
}

int Navigation::obstacleCount() const {
  return data ? int(data->obstacles.size()) : 0;
}

void Navigation::updateObstacles(float dt, int maxUpdates) {
  if (!data || !data->tileCache || !data->mesh || maxUpdates <= 0)
    return;
  bool upToDate = false;
  for (int i = 0; i < maxUpdates && !upToDate; ++i) {
    if (dtStatusFailed(data->tileCache->update(dt, data->mesh, &upToDate)))
      break;
  }
}

void Navigation::flushObstacles() {
  if (data)
    data->flushAllObstacles();
}

int Navigation::addAgent(glm::dvec3 pos, float radius, float height,
                         float maxSpeed, float maxAccel, int avoidanceQuality) {
  if (!data || !data->mesh || !isFiniteVec3(pos) ||
      !(std::isfinite(radius) && radius > 0.01f && std::isfinite(height) &&
        height > 0.1f && std::isfinite(maxSpeed) && maxSpeed >= 0.f &&
        std::isfinite(maxAccel) && maxAccel >= 0.f))
    return -1;
  if (!data->ensureCrowd(radius))
    return -1;
  glm::vec3 local(pos - data->origin);
  dtCrowdAgentParams ap{};
  ap.radius = radius;
  ap.height = height;
  ap.maxAcceleration = maxAccel;
  ap.maxSpeed = maxSpeed;
  ap.collisionQueryRange = radius * 12.f;
  ap.pathOptimizationRange = radius * 30.f;
  ap.separationWeight = 2.0f;
  ap.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                   DT_CROWD_OPTIMIZE_TOPO | DT_CROWD_OBSTACLE_AVOIDANCE |
                   DT_CROWD_SEPARATION;
  ap.obstacleAvoidanceType =
      static_cast<unsigned char>(std::clamp(avoidanceQuality, 0, 3));
  ap.queryFilterType = 0;
  ap.userData = nullptr;

  const int idx = data->crowd->addAgent(&local.x, &ap);
  if (idx < 0 || idx >= kMaxCrowdAgents)
    return -1;
  data->activeAgents[idx] = true;
  data->agentHasTarget[idx] = false;
  return idx;
}

bool Navigation::removeAgent(int id) {
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id])
    return false;
  data->crowd->removeAgent(id);
  data->activeAgents[id] = false;
  data->agentHasTarget[id] = false;
  return true;
}

bool Navigation::setAgentTarget(int id, glm::dvec3 target) {
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id])
    return false;
  float nearest[3]{};
  dtPolyRef ref = 0;
  if (!data->findNearest(target, nearest, &ref))
    return false;
  if (!data->crowd->requestMoveTarget(id, ref, nearest))
    return false;
  data->agentHasTarget[id] = true;
  return true;
}

bool Navigation::stopAgent(int id) {
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id])
    return false;
  data->agentHasTarget[id] = false;
  return data->crowd->resetMoveTarget(id);
}

bool Navigation::setAgentParams(int id, float maxSpeed, float maxAccel) {
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id] || !std::isfinite(maxSpeed) || maxSpeed < 0.f ||
      !std::isfinite(maxAccel) || maxAccel < 0.f)
    return false;
  const dtCrowdAgent *ag = data->crowd->getAgent(id);
  if (!ag || !ag->active)
    return false;
  dtCrowdAgentParams params = ag->params;
  params.maxSpeed = maxSpeed;
  params.maxAcceleration = maxAccel;
  data->crowd->updateAgentParameters(id, &params);
  return true;
}

bool Navigation::syncAgentPosition(int id, glm::dvec3 pos) {
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id])
    return false;
  dtCrowdAgent *ag = data->crowd->getEditableAgent(id);
  if (!ag || !ag->active)
    return false;
  float nearest[3]{};
  dtPolyRef ref = 0;
  if (!data->findNearest(pos, nearest, &ref))
    return false;
  const bool hadTarget = data->agentHasTarget[id];
  dtPolyRef prevTargetRef = ag->targetRef;
  float prevTargetPos[3]{};
  rcVcopy(prevTargetPos, ag->targetPos);

  rcVcopy(ag->npos, nearest);
  ag->corridor.reset(ref, nearest);
  ag->boundary.reset();
  if (hadTarget && prevTargetRef)
    data->crowd->requestMoveTarget(id, prevTargetRef, prevTargetPos);
  return true;
}

void Navigation::stepCrowd(float dt) {
  if (!data || !data->crowd || !(std::isfinite(dt) && dt > 0.f))
    return;
  if (activeAgentCount() == 0)
    return;
  data->crowd->update(std::min(dt, 0.1f), nullptr);
}

CrowdAgentState Navigation::agentState(int id) const {
  CrowdAgentState out;
  if (!data || !data->crowd || id < 0 || id >= kMaxCrowdAgents ||
      !data->activeAgents[id])
    return out;
  const dtCrowdAgent *ag = data->crowd->getAgent(id);
  if (!ag || !ag->active)
    return out;
  out.active = true;
  out.pos = data->origin + glm::dvec3(ag->npos[0], ag->npos[1], ag->npos[2]);
  out.vel = glm::vec3(ag->vel[0], ag->vel[1], ag->vel[2]);
  out.hasTarget =
      data->agentHasTarget[id] && ag->targetState != DT_CROWDAGENT_TARGET_NONE;
  if (out.hasTarget)
    out.target = data->origin +
                 glm::dvec3(ag->targetPos[0], ag->targetPos[1], ag->targetPos[2]);
  return out;
}

int Navigation::activeAgentCount() const {
  if (!data)
    return 0;
  int n = 0;
  for (bool a : data->activeAgents)
    if (a)
      ++n;
  return n;
}

void Navigation::clearCrowd() {
  if (!data || !data->crowd)
    return;
  for (int i = 0; i < kMaxCrowdAgents; ++i) {
    if (data->activeAgents[i]) {
      data->crowd->removeAgent(i);
      data->activeAgents[i] = false;
      data->agentHasTarget[i] = false;
    }
  }
}

NavStats Navigation::stats() const {
  NavStats s;
  if (!data)
    return s;
  s.built = true;
  s.tiles = data->countNavMeshTiles();
  s.obstacles = int(data->obstacles.size());
  s.agents = activeAgentCount();
  s.cellSize = data->cfg.cell;
  s.tileSizeCells = data->cfg.tileSizeCells;
  s.origin = data->origin;
  return s;
}

} // namespace fr
