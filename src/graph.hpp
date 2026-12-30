#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>
namespace fr {
// Passes declare their input edges. Only dependencies of the requested sink
// execute.
enum class Pass : unsigned {
  Upload,
  Shadow,
  Opaque,
  Bloom,
  Adapt,
  Post,
  Overlay,
  Readback,
  Present,
  Count
};
class RenderGraph {
  static constexpr unsigned size = unsigned(Pass::Count);
  std::array<unsigned, size> deps{};
  std::array<Pass, size> order{};
  unsigned count = 0, visited = 0;
  void visit(Pass pass, unsigned path) {
    auto i = unsigned(pass), bit = 1u << i;
    if (visited & bit)
      return;
    if (path & bit)
      throw std::logic_error("Render graph cycle");
    for (unsigned j = 0; j < size; ++j)
      if (deps[i] & (1u << j))
        visit(Pass(j), path | bit);
    order[count++] = pass;
    visited |= bit;
  }

  void after(Pass pass, Pass input) {
    deps[unsigned(pass)] |= 1u << unsigned(input);
  }

public:
  explicit RenderGraph(bool read) {
    after(Pass::Shadow, Pass::Upload);
    after(Pass::Opaque, Pass::Shadow);
    after(Pass::Bloom, Pass::Opaque);
    after(Pass::Adapt, Pass::Opaque);
    after(Pass::Post, Pass::Bloom);
    after(Pass::Post, Pass::Adapt);
    after(Pass::Overlay, Pass::Post);
    after(Pass::Readback, Pass::Overlay);
    after(Pass::Present, read ? Pass::Readback : Pass::Overlay);
    visit(Pass::Present, 0);
  }
  template <class F> void execute(F &&record) const {
    for (unsigned i = 0; i < count; ++i)
      record(order[i]);
  }
};
} // namespace fr
