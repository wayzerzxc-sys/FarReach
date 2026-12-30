#include <FarReach.hpp>
#include <chrono>
#include <cstdio>
#include <string_view>

namespace fr {
int runEditor(int, char **);
}
int main(int argc, char **argv) try {
  const bool bench = argc == 2 && std::string_view(argv[1]) == "--bench";
  if (!bench)
    return fr::runEditor(argc, argv);
  fr::Engine engine({1280, 720, !bench});
  std::printf("FarReach 0.6 | %s | ESC to exit\n", engine.gpu().c_str());
  using Clock = std::chrono::steady_clock;
  for (int i = 0; i < 60; ++i) {
    if (!engine.poll())
      return 1;
    engine.render({}, {});
  }
  auto start = Clock::now();
  unsigned frames = 0;
  double elapsed = 0;
  while (elapsed < 4.0 && engine.poll()) {
    if (engine.render({}, {}).presented)
      ++frames;
    elapsed = std::chrono::duration<double>(Clock::now() - start).count();
  }
  if (!frames)
    return 1;
  std::printf(
      "Empty 1280x720 | %s | %u frames in %.3f s | %.1f FPS | %.3f ms/frame\n",
      engine.presentMode().c_str(), frames, elapsed, frames / elapsed,
      1000 * elapsed / frames);
} catch (const std::exception &e) {
  std::fprintf(stderr, "%s\n", e.what());
  return 1;
}
