#include "SubsystemTools.hpp"
#include "ComponentRegistry.hpp"
#include "EntityTools.hpp"
#include "ui_context.hpp"

namespace fr::mcp {
namespace {

Json widgetToJson(const UIWidget &w, bool detailed) {
  Json j = {{"id", w.id},
            {"type", fr::widgetTypeName(w.type)},
            {"parent", w.parentId},
            {"visible", w.visible},
            {"enabled", w.enabled},
            {"rect", {w.rect.x, w.rect.y, w.rect.w, w.rect.h}}};
  if (!w.text.empty()) j["text"] = w.text;
  if (w.type == UIWidgetType::Slider || w.type == UIWidgetType::Progress) {
    j["value"] = w.value;
    j["min"] = w.minValue;
    j["max"] = w.maxValue;
  }
  if (w.type == UIWidgetType::Checkbox || w.type == UIWidgetType::Toggle ||
      w.type == UIWidgetType::Radio)
    j["checked"] = w.checked;
  if (w.type == UIWidgetType::Dropdown || w.type == UIWidgetType::List) {
    j["selectedIndex"] = w.selectedIndex;
    j["items"] = w.items;
  }
  if (w.type == UIWidgetType::Tabs) {
    j["activeTab"] = w.selectedIndex;
    j["items"] = w.items;
  }
  if (detailed) {
    j["children"] = w.children;
    j["opacity"] = w.animOpacity;
    j["zOrder"] = w.zIndex;
    j["dropdownOpen"] = w.dropdownOpen;
    j["modal"] = (w.type == UIWidgetType::Modal);
  }
  return j;
}

Json storyValueToJson(const StoryValue &v) {
  if (auto *b = std::get_if<bool>(&v)) return *b;
  if (auto *d = std::get_if<double>(&v)) return *d;
  if (auto *s = std::get_if<std::string>(&v)) return *s;
  return nullptr;
}

} // namespace

Json handleSystemList(McpHost &, const Json &req) {
  bool detailed = req.value("detailed", false);
  Json arr = Json::array();
  for (const auto *s : ReflectionRegistry::instance().systems())
    arr.push_back(systemDescToJson(*s, detailed));
  return {{"systems", std::move(arr)}};
}

Json handleSystemGet(McpHost &host, const Json &req) {
  std::string name = req.at("name").get<std::string>();
  const auto *desc = ReflectionRegistry::instance().findSystem(name);
  if (!desc)
    throw McpError("unknown_system", "Unknown system: " + name, "name");
  Json out = systemDescToJson(*desc, req.value("schema", false));
  if (name == "environment") {
    out["properties"] = projectFields(serializeEnvironment(host.doc()),
                                      req.value("fields", Json()));
  } else if (name == "render") {
    auto [ew, eh] = host.extent();
    auto ms = host.memoryStats();
    out["properties"] = {{"vsync", host.vsync()},
                         {"fpsLimit", host.prefs().fpsLimit},
                         {"bgFpsLimit", host.prefs().bgFpsLimit},
                         {"presentMode", host.presentMode()},
                         {"gpu", host.gpuName()},
                         {"extent", {ew, eh}},
                         {"vramUsed", ms.used},
                         {"vramBudget", ms.budget},
                         {"vramAllocated", ms.allocated}};
  } else if (name == "audio" && host.liveGame()) {
    out["properties"] = {{"volume", host.liveGame()->audioVolume()}};
  } else if (name == "physics" && host.liveGame()) {
    auto ps = host.liveGame()->physicsStats();
    out["properties"] = {{"staticBodies", ps.staticBodies},
                         {"dynamicBodies", ps.dynamicBodies},
                         {"characters", ps.characters},
                         {"activeContacts", ps.activeContacts},
                         {"steps", ps.steps}};
  } else if (name == "story" && host.liveGame()) {
    Json flags = Json::object();
    for (const auto &[k, v] : host.liveGame()->story())
      flags[k] = storyValueToJson(v);
    out["properties"] = {{"flags", std::move(flags)}};
  } else if (name == "ui" && host.liveGame()) {
    const auto &u = host.liveGame()->ui();
    out["properties"] = {{"theme", u.theme().name},
                         {"blocksInput", u.blocksInput()},
                         {"wantsCursorUnlock", u.wantsCursorUnlock()},
                         {"hasActiveModal", u.hasActiveModal()},
                         {"focusedId", u.focusedId()},
                         {"widgetCount", u.widgets().size()}};
  }
  return out;
}

Json handleSystemSet(McpHost &host, const Json &req) {
  std::string name = req.at("name").get<std::string>();
  Json props = req.value("properties", Json::object());
  if (name == "environment") {
    if (host.isPlaying())
      throw McpError("wrong_mode", "Stop Play Mode before editing environment");
    ReflectError err;
    if (!applyReflectToProjectEnv(host.doc(), jsonToReflectMap(props), err))
      throwReflectError(err, "system.set");
    host.markDirty();
    host.events().push("environment_changed", props, host.now());
    return {{"system", name}, {"updated", true}};
  }
  if (name == "render") {
    if (props.contains("vsync")) host.setVsync(props.at("vsync").get<bool>());
    if (props.contains("fpsLimit")) host.prefs().fpsLimit = std::max(0, props.at("fpsLimit").get<int>());
    if (props.contains("bgFpsLimit")) host.prefs().bgFpsLimit = std::max(0, props.at("bgFpsLimit").get<int>());
    return {{"system", name}, {"updated", true}};
  }
  if (name == "audio") {
    if (!host.liveGame())
      throw McpError("wrong_mode", "Audio system requires Play Mode");
    if (props.contains("volume"))
      host.liveGame()->setAudioVolume(props.at("volume").get<float>());
    return {{"system", name}, {"volume", host.liveGame()->audioVolume()}};
  }
  throw McpError("unsupported", "System properties are not writable: " + name, "name");
}

Json handleSystemInvoke(McpHost &host, const Json &req) {
  std::string name = req.at("name").get<std::string>();
  std::string action = req.at("action").get<std::string>();
  Json args = req.value("arguments", Json::object());

  if (name == "environment") {
    if (action == "list_presets") {
      return {{"presets", host.listPresets()}, {"active", host.doc().preset}};
    }
    if (action == "apply_preset") {
      if (host.isPlaying()) throw McpError("wrong_mode", "Stop Play Mode first");
      host.applyPreset(args.at("name").get<std::string>());
      host.markDirty();
      return {{"applied", host.doc().preset}};
    }
    if (action == "save_preset") {
      host.savePreset(args.at("name").get<std::string>());
      return {{"saved", args.at("name").get<std::string>()}};
    }
  } else if (name == "physics") {
    if (!host.isPlaying() || !host.liveGame())
      throw McpError("wrong_mode", "Physics actions require Play Mode");
    auto *g = host.liveGame();
    if (action == "stats") {
      auto ps = g->physicsStats();
      return {{"staticBodies", ps.staticBodies}, {"dynamicBodies", ps.dynamicBodies},
              {"characters", ps.characters}, {"activeContacts", ps.activeContacts},
              {"steps", ps.steps}};
    }
    if (action == "raycast") {
      glm::dvec3 orig = parseDVec3(args.at("origin"), "origin");
      glm::vec3 delta = parseVec3(args.at("delta"), "delta");
      entt::entity ignore = entt::null;
      if (args.contains("ignoreGuid") && !args.at("ignoreGuid").get<std::string>().empty())
        ignore = resolveEntity(host, args.at("ignoreGuid")).runtime;
      auto res = g->raycastFull(orig, delta, ignore);
      if (!res.hit) return {{"hit", false}};
      return {{"hit", true}, {"distance", res.distance},
              {"point", xyz(res.point)}, {"normal", xyz(res.normal)}};
    }
    if (action == "impulse") {
      auto re = resolveEntity(host, args.at("entity"));
      g->applyImpulse(re.runtime, parseVec3(args.at("vector"), "vector"));
      return true;
    }
    if (action == "set_velocity") {
      auto re = resolveEntity(host, args.at("entity"));
      g->setVelocity(re.runtime, parseVec3(args.at("velocity"), "velocity"));
      return true;
    }
    if (action == "move_character") {
      auto re = resolveEntity(host, args.at("entity"));
      g->moveCharacter(re.runtime, parseVec3(args.at("drive"), "drive"));
      return true;
    }
    if (action == "contacts") {
      auto re = resolveEntity(host, args.at("entity"));
      Json arr = Json::array();
      for (auto [other, sensor] : g->contacts(re.runtime)) {
        std::string gd;
        if (auto *id = g->registry().try_get<Identity>(other)) gd = id->guid;
        arr.push_back({{"guid", gd}, {"sensor", sensor}});
      }
      return arr;
    }
    if (action == "set_player") {
      if (!args.contains("entity") || args.at("entity").get<std::string>().empty())
        g->setPlayerEntity(entt::null);
      else
        g->setPlayerEntity(resolveEntity(host, args.at("entity")).runtime);
      return true;
    }
  } else if (name == "animation") {
    auto re = resolveEntity(host, args.at("entity"));
    if (action == "skeleton") {
      const Rig *rig = nullptr;
      if (host.isPlaying() && host.liveGame()) {
        if (auto *rt = host.liveGame()->animationRuntime(re.runtime); rt && rt->skin)
          rig = rt->skin->rig.get();
      } else if (re.editIndex >= 0) {
        for (auto m : host.doc().objects[re.editIndex].meshes) {
          if (const Rig *r = host.rig(m)) { rig = r; break; }
        }
      }
      if (!rig) return {{"hasRig", false}, {"bones", Json::array()}, {"clips", Json::array()}};
      return {{"hasRig", true},
              {"bones", AnimationSystem::listBones(*rig)},
              {"clips", AnimationSystem::listClips(*rig)}};
    }
    if (action == "play") {
      std::string clip = args.at("clip").get<std::string>();
      bool loop = args.value("loop", true);
      float fade = args.value("fade", 0.15f);
      if (host.isPlaying() && host.liveGame())
        host.liveGame()->mutableRegistry().get_or_emplace<Animator>(re.runtime).play(clip, loop, fade);
      else {
        host.doc().objects[re.editIndex].animation.play(clip, loop, fade);
        host.markDirty();
      }
      return true;
    }
    if (action == "stop") {
      float fade = args.value("fade", 0.15f);
      if (host.isPlaying() && host.liveGame()) {
        if (auto *a = host.liveGame()->mutableRegistry().try_get<Animator>(re.runtime)) a->stop(fade);
      } else {
        host.doc().objects[re.editIndex].animation.stop(fade);
        host.markDirty();
      }
      return true;
    }
    if (action == "seek") {
      float t = args.at("time").get<float>();
      if (host.isPlaying() && host.liveGame()) {
        if (auto *a = host.liveGame()->mutableRegistry().try_get<Animator>(re.runtime)) a->seek(t);
      } else {
        host.doc().objects[re.editIndex].animation.seek(t);
      }
      return true;
    }
    if (action == "bone_transform") {
      if (!host.isPlaying() || !host.liveGame())
        throw McpError("wrong_mode", "bone_transform requires Play Mode");
      auto *g = host.liveGame();
      auto *rt = g->animationRuntime(re.runtime);
      auto *tr = g->registry().try_get<Transform>(re.runtime);
      if (!rt || !tr) throw McpError("not_found", "Entity has no active animation runtime");
      glm::dvec3 bp{}; glm::quat br{1, 0, 0, 0};
      if (!AnimationSystem::getBoneWorldTransform(*rt, args.at("bone").get<std::string>(),
                                                  tr->position, glm::quat(glm::radians(tr->angles)),
                                                  tr->scale.y, bp, br))
        throw McpError("not_found", "Bone not found");
      return {{"position", xyz(bp)}, {"rotation", xyz(glm::degrees(glm::eulerAngles(br)))}};
    }
    if (action == "socket_transform") {
      if (!host.isPlaying() || !host.liveGame())
        throw McpError("wrong_mode", "socket_transform requires Play Mode");
      auto *rt = host.liveGame()->animationRuntime(re.runtime);
      if (!rt) throw McpError("not_found", "No animation runtime");
      std::string sn = args.at("socket").get<std::string>();
      for (const auto &sp : rt->socketPoses) {
        if (sp.name == sn && sp.valid)
          return {{"position", xyz(sp.position)},
                  {"rotation", xyz(glm::degrees(glm::eulerAngles(sp.rotation)))}};
      }
      throw McpError("not_found", "Socket not found: " + sn);
    }
    if (action == "root_delta") {
      if (!host.isPlaying() || !host.liveGame())
        throw McpError("wrong_mode", "root_delta requires Play Mode");
      auto d = host.liveGame()->rootMotionDelta(re.runtime);
      return {{"valid", d.valid}, {"translation", xyz(d.translation)}, {"yawDegrees", d.yawDegrees}};
    }
    if (action == "auto_map") {
      bool overwrite = args.value("overwrite", false);
      const Rig *rig = nullptr;
      BoneMapping *bm = nullptr;
      if (host.isPlaying() && host.liveGame()) {
        if (auto *rt = host.liveGame()->animationRuntime(re.runtime); rt && rt->skin)
          rig = rt->skin->rig.get();
        bm = &host.liveGame()->mutableRegistry().get_or_emplace<AnimationConfig>(re.runtime).boneMapping;
      } else {
        for (auto m : host.doc().objects[re.editIndex].meshes)
          if (const Rig *r = host.rig(m)) { rig = r; break; }
        bm = &host.doc().objects[re.editIndex].animConfig.boneMapping;
        host.markDirty();
      }
      if (!rig) throw McpError("not_found", "Entity has no skeleton rig");
      bm->autoMap(*rig, overwrite);
      Json out = Json::object();
      for (size_t i = 0; i < size_t(HumanoidBone::Count); ++i)
        if (!bm->names[i].empty())
          out[humanoidBoneKey(HumanoidBone(i))] = bm->names[i];
      return out;
    }
  } else if (name == "story") {
    if (!host.isPlaying() || !host.liveGame())
      throw McpError("wrong_mode", "Story actions require Play Mode");
    auto *g = host.liveGame();
    if (action == "all") {
      Json flags = Json::object();
      for (const auto &[k, v] : g->story()) flags[k] = storyValueToJson(v);
      return flags;
    }
    if (action == "get") {
      auto key = args.at("key").get<std::string>();
      auto it = g->story().find(key);
      if (it == g->story().end()) return nullptr;
      return storyValueToJson(it->second);
    }
    if (action == "set") {
      auto key = args.at("key").get<std::string>();
      const auto &val = args.at("value");
      if (val.is_boolean()) g->setStoryValue(key, val.get<bool>());
      else if (val.is_number()) g->setStoryValue(key, val.get<double>());
      else if (val.is_string()) g->setStoryValue(key, val.get<std::string>());
      else if (val.is_null()) g->eraseStoryValue(key);
      return true;
    }
    if (action == "delete") { g->eraseStoryValue(args.at("key").get<std::string>()); return true; }
    if (action == "clear") { g->clearStory(); return true; }
    if (action == "save") return g->saveStory();
    if (action == "load") return g->loadStory();
    if (action == "hud") {
      const auto &h = g->hud();
      Json texts = Json::object();
      for (const auto &[id, t] : h.texts)
        texts[id] = {{"text", t.text}, {"x", t.x}, {"y", t.y}};
      Json bars = Json::object();
      for (const auto &[id, b] : h.bars)
        bars[id] = {{"value", b.value}, {"x", b.x}, {"y", b.y}, {"w", b.w}, {"h", b.h}};
      return {{"prompt", h.prompt},
              {"subtitle", {{"speaker", h.subtitle.speaker}, {"text", h.subtitle.text}, {"remaining", h.subtitle.remaining}}},
              {"choice", {{"active", h.choice.active}, {"title", h.choice.title},
                          {"options", h.choice.options}, {"highlighted", h.choice.highlighted}}},
              {"texts", std::move(texts)},
              {"bars", std::move(bars)}};
    }
    if (action == "select_choice") {
      g->selectChoice(args.at("index").get<int>());
      return true;
    }
    if (action == "camera_set") {
      g->setCameraOverride(parseDVec3(args.at("position"), "position"),
                           args.at("yaw").get<float>(), args.at("pitch").get<float>(),
                           args.value("roll", 0.f));
      return true;
    }
    if (action == "camera_look_at") { g->cameraLookAt(parseDVec3(args.at("target"), "target")); return true; }
    if (action == "camera_shake") { g->cameraShake(args.at("intensity").get<float>(), args.value("duration", 0.3f)); return true; }
    if (action == "camera_release") { g->releaseCameraOverride(); return true; }
    if (action == "set_subtitle") {
      g->setSubtitle(args.at("text").get<std::string>(), args.value("speaker", std::string{}),
                     args.value("duration", 0.f));
      return true;
    }
    if (action == "set_prompt") { g->setPrompt(args.at("text").get<std::string>()); return true; }
  } else if (name == "ui") {
    if (!host.isPlaying() || !host.liveGame())
      throw McpError("wrong_mode", "UI actions require Play Mode");
    auto *g = host.liveGame();
    auto &u = g->ui();
    if (action == "state") {
      Json modals = Json::array();
      for (const auto &[id, w] : u.widgets())
        if (w.type == UIWidgetType::Modal && w.visible)
          modals.push_back(id);
      return {{"theme", u.theme().name},
              {"blocksInput", u.blocksInput()},
              {"hasActiveModal", u.hasActiveModal()},
              {"activeModals", std::move(modals)},
              {"focusedId", u.focusedId()},
              {"uiScale", u.uiScale()},
              {"virtualWidth", u.virtualWidth()},
              {"virtualHeight", u.virtualHeight()},
              {"widgetCount", u.widgets().size()}};
    }
    if (action == "tree") {
      Json arr = Json::array();
      bool detailed = args.value("detailed", false);
      for (const auto &id : u.drawOrder())
        if (auto *w = u.find(id))
          arr.push_back(widgetToJson(*w, detailed));
      return paginateArray(arr, args, 100);
    }
    if (action == "get") {
      auto id = args.at("id").get<std::string>();
      auto *w = u.find(id);
      if (!w) throw McpError("not_found", "Widget not found: " + id, "id");
      return widgetToJson(*w, true);
    }
    if (action == "stop_anim") {
      u.stopAnimations(args.at("id").get<std::string>());
      return true;
    }
    if (action == "switch_theme") {
      return u.switchTheme(args.at("name").get<std::string>());
    }
    std::string id = action == "blur" ? "" : args.at("id").get<std::string>();
    ReflectValue rv;
    if (args.contains("value"))
      rv = jsonToReflect(args.at("value"));
    std::string err;
    if (!g->injectUiEvent(id, action, rv, err))
      throw McpError("ui_error", err, "id");
    return true;
  } else if (name == "audio") {
    if (!host.isPlaying() || !host.liveGame())
      throw McpError("wrong_mode", "Audio actions require Play Mode");
    auto *g = host.liveGame();
    if (action == "play") {
      auto p = resolveInsideProject(host.projectRoot(), args.at("path").get<std::string>(), true, false);
      return g->audioPlay(p, args.value("volume", 1.f), args.value("loop", false));
    }
    if (action == "play_3d") {
      auto p = resolveInsideProject(host.projectRoot(), args.at("path").get<std::string>(), true, false);
      return g->audioPlay3D(p, parseDVec3(args.at("position"), "position"),
                            args.value("volume", 1.f), args.value("maxDist", 25.f),
                            args.value("loop", false));
    }
    if (action == "stop") { g->audioStop(args.at("handle").get<uint32_t>()); return true; }
    if (action == "stop_all") { g->audioStopAll(); return true; }
  }
  throw McpError("unknown_action", "Unknown action '" + action + "' on system '" + name + "'");
}

} // namespace fr::mcp
