#include "editor.hpp"
#include <json.hpp>
#include <windows.h>
#include <fstream>
#include <stb_image_write.h>

namespace fr {
namespace {
using Json = nlohmann::json;
void reply(const fs::path &request, const Json &response) {
  auto temp = request;
  temp += ".tmp";
  std::ofstream out(temp, std::ios::binary);
  out << response.dump(-1, ' ', false, Json::error_handler_t::replace);
  out.close();
  auto path = request;
  path.replace_extension(".reply");
  fs::rename(temp, path);
  std::error_code ec;
  fs::remove(request, ec);
}
template <class V> Json xyz(const V &v) { return {v.x, v.y, v.z}; }
Json describe(const Object &o, size_t i) {
  return {{"id", i},
          {"guid", o.guid},
          {"parent", o.parentGuid},
          {"name", o.name},
          {"tag", o.tag},
          {"position", xyz(o.pos)},
          {"rotation", xyz(o.angles)},
          {"scale", o.scale},
          {"body", int(o.body)},
          {"trigger", o.trigger},
          {"size", xyz(o.size)},
          {"enabled", o.enabled},
          {"script", utf(o.script)},
          {"model", utf(o.source)},
          {"params", o.parameters},
          {"light", o.light},
          {"power", o.power},
          {"color", xyz(o.color)},
          {"follow", o.follow}};
}
glm::vec3 v3(const Json &j) {
  if (!j.is_array() || j.size() != 3)
    throw std::runtime_error("Expected three numbers");
  return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()};
}
glm::dvec3 d3(const Json &j) {
  if (!j.is_array() || j.size() != 3)
    throw std::runtime_error("Expected three numbers");
  return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}
void patch(Object &o, const Json &changes, const fs::path &base) {
  for (auto &[k, v] : changes.items()) {
    if (k == "name")
      o.name = v.get<std::string>();
    else if (k == "tag")
      o.tag = v.get<std::string>();
    else if (k == "parent")
      o.parentGuid = v.get<std::string>();
    else if (k == "position")
      o.pos = d3(v);
    else if (k == "rotation")
      o.angles = v3(v);
    else if (k == "size")
      o.size = glm::max(v3(v), glm::vec3(.02f));
    else if (k == "offset")
      o.offset = v3(v);
    else if (k == "color")
      o.color = v3(v);
    else if (k == "scale")
      o.scale = std::max(.02f, v.get<float>());
    else if (k == "mass")
      o.mass = std::max(.01f, v.get<float>());
    else if (k == "light")
      o.light = v.get<bool>();
    else if (k == "power")
      o.power = v.get<float>();
    else if (k == "spin")
      o.spin = v.get<float>();
    else if (k == "follow")
      o.follow = std::max(0.f, v.get<float>());
    else if (k == "enabled")
      o.enabled = v.get<bool>();
    else if (k == "trigger")
      o.trigger = v.get<bool>();
    else if (k == "params")
      o.parameters = v.get<std::map<std::string, double>>();
    else if (k == "script") {
      auto file = fs::u8path(v.get<std::string>());
      if (file.empty()) {
        o.script.clear();
        continue;
      }
      auto path = fs::canonical(base / file);
      auto rel = fs::relative(path, base);
      if (rel.empty() || *rel.begin() == ".." || path.extension() != ".lua")
        throw std::runtime_error("Expected Lua file inside project");
      o.script = path;
    } else if (k == "body") {
      int type = v.get<int>();
      if (type < 0 || type > 3)
        throw std::runtime_error("Bad body type");
      o.body = Body(type);
    } else
      throw std::runtime_error("Unsupported field: " + k);
  }
}
} // namespace

void Editor::connectBridge() {
  bridge =
      fs::path(_wgetenv(L"LOCALAPPDATA")) / "FarReach" / "Bridge" /
      ("FarReach-" + std::to_string(GetCurrentProcessId()) + "-" + newGuid());
  fs::create_directories(bridge);
  notify("MCP подключён (PID " + std::to_string(GetCurrentProcessId()) + ")");
}

void Editor::serviceBridge() {
  if (bridge.empty() || !shotRequest.empty() || glfwGetTime() < nextBridge)
    return;
  nextBridge = glfwGetTime() + .045;
  std::error_code ec;
  for (auto &entry : fs::directory_iterator(bridge, ec)) {
    auto file = entry.path();
    if (file.extension() != ".request")
      continue;
    Json result;
    try {
      std::ifstream in(file);
      auto req = Json::parse(in);
      in.close();
      auto op = req.at("op").get<std::string>();
      if (op == "shot") {
        shotRequest = file;
        return;
      }
      if (op == "state") {
        auto list = playState.active ? exportScene(playState.game->scene())
                                     : doc.objects;
        result = {{"project", utf(current)},
                  {"dirty", dirty},
                  {"playing", playState.active},
                  {"paused", playState.paused},
                  {"loading", assets.queue.size()},
                  {"fps", ImGui::GetIO().Framerate},
                  {"presentMode", engine.presentMode()},
                  {"selected", selection.primary},
                  {"objects", Json::array()},
                  {"camera", xyz(doc.camera.position)}};
        for (size_t i = 0; i < list.size(); i++)
          result["objects"].push_back(describe(list[i], i));
      } else if (op == "logs")
        result = log;
      else if (op == "control") {
        auto action = req.at("action").get<std::string>();
        if (action == "play" && !playState.active)
          play(true);
        else if (action == "stop" && playState.active)
          play(false);
        else if (action == "pause" && playState.active)
          playState.paused = true;
        else if (action == "resume" && playState.active)
          playState.paused = false;
        else if (action == "step" && playState.active) {
          playState.paused = true;
          playState.singleFrame = true;
        }
        if (action == "play" && !playState.active)
          throw std::runtime_error(status);
        result = {{"playing", playState.active}, {"paused", playState.paused}};
      } else {
        if (playState.active || !assets.queue.empty())
          throw std::runtime_error("Stop Play and wait for pending assets");
        auto path = fs::u8path(req.value("path", std::string{}));
        if (op == "open" || op == "new") {
          if (dirty && !req.value("replace", false))
            throw std::runtime_error(
                "Save before switching, then specify replace");
          if (!path.is_absolute())
            throw std::runtime_error("Absolute path required");
          if (op == "open") {
            if (path.extension() != ".frproj")
              throw std::runtime_error("Expected .frproj");
            openProject(path, true);
          } else
            createProject(path);
          result = utf(current);
        } else if (op == "save") {
          if (path.empty())
            path = current;
          if (!path.is_absolute() || path.extension() != ".frproj" ||
              (fs::exists(path) && path != current))
            throw std::runtime_error("Save to current or a new .frproj");
          persist(path);
          result = utf(current);
        } else if (op == "build") {
          if (!path.is_absolute() || fs::exists(path))
            throw std::runtime_error("New absolute build folder required");
          build(path);
          if (!fs::exists(path / "Game.exe"))
            throw std::runtime_error(status);
          result = status;
        } else if (op == "import") {
          if (!path.is_absolute() ||
              (path.extension() != ".glb" && path.extension() != ".gltf"))
            throw std::runtime_error("Expected model path");
          import(path);
          result = "queued";
        } else if (op == "object") {
          auto action = req.at("action").get<std::string>();
          int id = req.value("id", -1);
          bool create = action == "create";
          if (!create && (id < 0 || id >= int(doc.objects.size())))
            throw std::runtime_error("Invalid object ID");
          if (action == "delete") {
            deleteObject(id);
            result = "removed";
          } else {
            Object before = create ? Object{} : doc.objects[id];
            Object o = before;
            patch(o, req.at("fields"),
                  current.empty() ? assets.root : current.parent_path());
            if (create) {
              id = createObject(std::move(o));
            } else {
              doc.objects[id] = std::move(o);
              undo.recordModify(before, doc.objects[id], id, "MCP: изменение",
                                "", glfwGetTime());
              markDirty();
              selectObject(id);
            }
            result = describe(doc.objects[id], id);
          }
        } else
          throw std::runtime_error("Unknown tool");
      }
      reply(file, {{"result", result}});
    } catch (const std::exception &e) {
      reply(file, {{"error", e.what()}});
    }
    break;
  }
}

void Editor::finishCapture(const std::vector<uint8_t> &pixels) {
  auto name = shotRequest;
  name.replace_extension(".png");
  std::ofstream stream(name, std::ios::binary);
  auto write = [](void *ctx, void *data, int count) {
    static_cast<std::ofstream *>(ctx)->write(static_cast<char *>(data), count);
  };
  auto [ew, eh] = engine.extent();
  bool ok = !pixels.empty() &&
            stbi_write_png_to_func(write, &stream, ew, eh, 4, pixels.data(), 0);
  stream.close();
  ok = ok && stream.good();
  reply(shotRequest,
        ok ? Json{{"result", true}} : Json{{"error", "Readback failed"}});
  shotRequest.clear();
}

} // namespace fr
