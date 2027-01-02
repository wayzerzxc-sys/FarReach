#pragma once
#include <glm/glm.hpp>
#include <memory>
#include <vector>
namespace fr {
class Navigation {
  struct Data;
  std::shared_ptr<Data> data;

public:
  void clear() { data.reset(); }
  bool build(glm::dvec3 origin, const std::vector<float> &triangles,
             float radius, float height, float climb, float slope, float cell);
  std::vector<glm::dvec3> path(glm::dvec3 start, glm::dvec3 goal) const;
};
} // namespace fr
