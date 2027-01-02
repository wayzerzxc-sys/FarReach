#include "navigation.hpp"
#include <Recast.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <algorithm>
#include <numeric>

namespace fr {
struct Navigation::Data {
  glm::dvec3 origin;
  dtNavMesh mesh;
  dtNavMeshQuery query;
  float radius, height;
};

bool Navigation::build(glm::dvec3 origin, const std::vector<float> &triangles,
                       float radius, float height, float climb, float slope,
                       float cell) {
  clear();
  if (triangles.empty() ||
      !(radius >= 0 && radius <= 10 && height >= .3f && height <= 20 &&
        climb >= 0 && climb < height && slope >= 0 && slope < 90 &&
        cell >= .025f && cell <= 2 && radius <= 100 * cell))
    return false;
  const int count = int(triangles.size() / 9);
  const float *verts = triangles.data();
  rcContext ctx(false);
  rcConfig c{};
  c.cs = cell;
  c.ch = std::min({cell * .5f, height / 3, .1f});
  c.walkableSlopeAngle = slope;
  c.walkableHeight = int(std::ceil(height / c.ch));
  c.walkableClimb = int(std::floor(climb / c.ch));
  c.walkableRadius = int(std::ceil(radius / c.cs));
  c.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
  c.maxSimplificationError = 1.f;
  rcCalcBounds(verts, count * 3, c.bmin, c.bmax);
  for (int i = 0; i < 3; ++i) {
    c.bmin[i] -= i == 1 ? c.ch : cell;
    c.bmax[i] += i == 1 ? height : cell;
    if (!(c.bmax[i] - c.bmin[i] <=
          (i == 1 ? c.ch * RC_SPAN_MAX_HEIGHT : cell * 16000)))
      return false;
  }
  rcCalcGridSize(c.bmin, c.bmax, c.cs, &c.width, &c.height);
  if (c.width <= 0 || c.height <= 0 || c.width * c.height > 4000000)
    return false;
  rcHeightfield field;
  if (!rcCreateHeightfield(&ctx, field, c.width, c.height, c.bmin, c.bmax, c.cs,
                           c.ch))
    return false;
  std::vector<int> indices(count * 3);
  std::iota(indices.begin(), indices.end(), 0);
  std::vector<unsigned char> areas(count, RC_NULL_AREA);
  rcMarkWalkableTriangles(&ctx, c.walkableSlopeAngle, verts, count * 3,
                          indices.data(), count, areas.data());
  if (!rcRasterizeTriangles(&ctx, verts, areas.data(), count, field,
                            c.walkableClimb))
    return false;
  rcFilterLowHangingWalkableObstacles(&ctx, c.walkableClimb, field);
  rcFilterLedgeSpans(&ctx, c.walkableHeight, c.walkableClimb, field);
  rcFilterWalkableLowHeightSpans(&ctx, c.walkableHeight, field);
  rcCompactHeightfield compact;
  rcContourSet contours;
  rcPolyMesh poly;
  rcPolyMeshDetail detail;
  if (!rcBuildCompactHeightfield(&ctx, c.walkableHeight, c.walkableClimb, field,
                                 compact) ||
      !compact.spanCount ||
      !rcErodeWalkableArea(&ctx, c.walkableRadius, compact) ||
      !rcBuildRegionsMonotone(&ctx, compact, 0, 0, 16) ||
      !rcBuildContours(&ctx, compact, c.maxSimplificationError, 12, contours) ||
      !rcBuildPolyMesh(&ctx, contours, c.maxVertsPerPoly, poly) ||
      !poly.npolys ||
      !rcBuildPolyMeshDetail(&ctx, poly, compact, 6 * cell, c.ch, detail))
    return false;
  std::fill_n(poly.flags, poly.npolys, 1);
  dtNavMeshCreateParams params{};
  params.verts = poly.verts;
  params.vertCount = poly.nverts;
  params.polys = poly.polys;
  params.polyCount = poly.npolys;
  params.nvp = poly.nvp;
  params.polyAreas = poly.areas;
  params.polyFlags = poly.flags;
  params.detailMeshes = detail.meshes;
  params.detailVerts = detail.verts;
  params.detailVertsCount = detail.nverts;
  params.detailTris = detail.tris;
  params.detailTriCount = detail.ntris;
  params.walkableHeight = height;
  params.walkableRadius = radius;
  params.walkableClimb = climb;
  rcVcopy(params.bmin, poly.bmin);
  rcVcopy(params.bmax, poly.bmax);
  params.cs = cell;
  params.ch = c.ch;
  params.buildBvTree = true;
  auto result = std::make_shared<Data>();
  unsigned char *bytes = nullptr;
  int size = 0;
  if (!dtCreateNavMeshData(&params, &bytes, &size))
    return false;
  if (dtStatusFailed(result->mesh.init(bytes, size, DT_TILE_FREE_DATA))) {
    dtFree(bytes);
    return false;
  }
  if (dtStatusFailed(result->query.init(&result->mesh, 8192)))
    return false;
  result->origin = origin;
  result->radius = radius + cell * 2;
  result->height = height;
  data = std::move(result);
  return true;
}

std::vector<glm::dvec3> Navigation::path(glm::dvec3 start,
                                         glm::dvec3 goal) const {
  if (!data)
    return {};
  dtQueryFilter filter;
  const float extent[]{data->radius, data->height, data->radius};
  auto nearest = [&](glm::dvec3 point, float *out) {
    glm::vec3 local(point - data->origin);
    dtPolyRef ref = 0;
    for (int i = 0; i < 3; ++i)
      if (!(std::abs(local[i]) < 100000.f))
        return dtPolyRef(0);
    if (dtStatusFailed(
            data->query.findNearestPoly(&local.x, extent, &filter, &ref, out)))
      return dtPolyRef(0);
    return ref;
  };
  float a[3], b[3];
  auto from = nearest(start, a), to = nearest(goal, b);
  if (!from || !to)
    return {};
  constexpr int limit = 2048;
  dtPolyRef corridor[limit];
  int n = 0;
  auto status =
      data->query.findPath(from, to, a, b, &filter, corridor, &n, limit);
  if (dtStatusFailed(status) || !n || corridor[n - 1] != to ||
      (status & (DT_PARTIAL_RESULT | DT_BUFFER_TOO_SMALL)))
    return {};
  float points[limit * 3];
  int count = 0;
  status = data->query.findStraightPath(a, b, corridor, n, points, nullptr,
                                        nullptr, &count, limit);
  if (dtStatusFailed(status) || (status & DT_BUFFER_TOO_SMALL))
    return {};
  std::vector<glm::dvec3> path;
  for (int i = 0; i < count * 3; i += 3)
    path.push_back(data->origin +
                   glm::dvec3(points[i], points[i + 1], points[i + 2]));
  return path;
}
} // namespace fr
