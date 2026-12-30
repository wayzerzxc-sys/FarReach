#include <Runtime.hpp>
#include <algorithm>
namespace fr {
Jobs::Jobs(unsigned count) {
  if (!count)
    count = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
  for (unsigned i = 0; i < count; ++i)
    workers.emplace_back([this](std::stop_token stop) { run(stop); });
}
Jobs::~Jobs() {
  for (auto &worker : workers)
    worker.request_stop();
  wake.notify_all();
}
void Jobs::run(std::stop_token stop) {
  for (;;) {
    std::move_only_function<void()> task;
    {
      std::unique_lock lock(mutex);
      wake.wait(lock, stop, [this] { return !queue.empty(); });
      if (queue.empty())
        return;
      task = std::move(queue.front());
      queue.pop_front();
    }
    task();
  }
}
std::future<Mesh> MeshStream::load(std::filesystem::path path,
                                   MeshLoader loader, bool retain) {
  auto data = jobs.submit([file = std::move(path), decode = std::move(loader)] {
    return decode(file);
  });
  auto &req =
      pending.emplace_back(std::move(data), std::promise<Mesh>{}, retain);
  return req.result.get_future();
}
unsigned MeshStream::pump(Engine &engine, unsigned budget) {
  unsigned done = 0;
  for (auto i = pending.begin(); i != pending.end() && done < budget;) {
    if (i->data.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready) {
      ++i;
      continue;
    }
    try {
      auto data = i->data.get();
      i->result.set_value(engine.upload(data, i->retain));
    } catch (...) {
      i->result.set_exception(std::current_exception());
    }
    i = pending.erase(i);
    ++done;
  }
  return done;
}
} // namespace fr
