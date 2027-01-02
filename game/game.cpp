#include "audio.hpp"
#include "internal.hpp"
#include "reflect_json.hpp"
#include "save_store.hpp"
#include "world_runtime.hpp"
#include <AssetLoader.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <json.hpp>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <windows.h>
namespace fr {
glm::quat orientation(float yaw, float pitch, float roll) {
  return glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) *
         glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0)) *
         glm::angleAxis(glm::radians(roll), glm::vec3(0, 0, 1));
}
fs::path resolveProjectPath(const fs::path &root, const fs::path &baseDir,
                            std::string_view raw) {
  if (raw.empty() || raw.find('\0') != std::string_view::npos)
    return {};
  fs::path relPath = fs::u8path(std::string(raw));
  if (relPath.is_absolute() || relPath.has_root_name() ||
      relPath.has_root_directory())
    return {};
  std::error_code ec;
  fs::path allowed = root.empty() ? baseDir : root;
  if (allowed.empty())
    return {};
  allowed = fs::weakly_canonical(allowed, ec);
  if (ec)
    return {};
  auto inside = [&](const fs::path &cand) -> fs::path {
    std::error_code e2;
    auto canon = fs::weakly_canonical(cand, e2);
    if (e2 || !fs::is_regular_file(canon, e2))
      return {};
    auto r = fs::relative(canon, allowed, e2);
    if (e2 || r.empty() || r.is_absolute() || *r.begin() == "..")
      return {};
    return canon;
  };
  std::vector<fs::path> bases;
  if (!baseDir.empty())
    bases.push_back(baseDir);
  if (!root.empty()) {
    bases.push_back(root);
    bases.push_back(root / "Data");
    bases.push_back(root / "Assets");
  }
  for (auto &b : bases)
    if (auto ok = inside(b / relPath); !ok.empty())
      return ok;
  return {};
}
void sunlight(Lighting &l, float az, float el, float strength, bool shadows,
              glm::vec3 sunColor) {
  float a = glm::radians(az), e = glm::radians(el);
  l.sun = strength * sunColor;
  l.toSun = {sin(a) * cos(e), sin(e), cos(a) * cos(e)};
  l.shadowRadius = shadows ? 45 : 0;
}
namespace {
fs::path presetsDirectory() {
  wchar_t exe[32768]{};
  GetModuleFileNameW(nullptr, exe, 32768);
  fs::path dir = fs::path(exe).parent_path();
  for (auto candidate : {dir / "presets", dir / ".." / "presets",
                         fs::current_path() / "presets"}) {
    std::error_code ec;
    if (fs::is_directory(candidate, ec))
      return candidate;
  }
  return {};
}
} // namespace
const std::vector<StylePreset> &stylePresets() {
  static const std::vector<StylePreset> list = [] {
    auto loaded = loadStylePresets(presetsDirectory());
    if (!loaded.empty())
      return loaded;
    Environment e;
    e.bloom = true;
    e.bloomThreshold = 1.25f;
    e.bloomIntensity = .14f;
    e.bloomScatter = .72f;
    loaded.push_back({"Чистый день", -177, 14, 4.5f, 1.f, false, e});
    return loaded;
  }();
  return list;
}
const StylePreset *findStylePreset(const std::string &name) {
  for (auto &p : stylePresets())
    if (name == p.name)
      return &p;
  return nullptr;
}
bool readExtensionMap(const Object &o, const std::string &compName,
                      ReflectMap &out) {
  auto it = o.extensions.find(compName);
  if (it == o.extensions.end() || !it->second.isMap())
    return false;
  out = std::get<ReflectMap>(it->second.data);
  return true;
}
void writeExtensionMap(Object &o, const std::string &compName,
                       const ReflectMap &data) {
  o.extensions[compName] = ReflectValue::makeStruct(data);
}
bool removeExtensionMap(Object &o, const std::string &compName) {
  return o.extensions.erase(compName) > 0;
}
bool hasExtensionMap(const Object &o, const std::string &compName) {
  return o.extensions.contains(compName);
}
namespace {
ReflectMap materialOverrideToMap(const MaterialOverride &ov) {
  static const char *alphaNames[] = {"Opaque", "Mask", "Blend"};
  int am = std::clamp(int(ov.alphaMode), 0, 2);
  ReflectMap m{
      {"slot", int64_t(ov.slot)},
      {"enabled", ov.enabled},
      {"hasBaseColor", ov.hasBaseColor},
      {"baseColor", ReflectValue::makeColor(ov.baseColor)},
      {"hasOpacity", ov.hasOpacity},
      {"opacity", ov.opacity},
      {"hasEmission", ov.hasEmission},
      {"emission", ReflectValue::makeColor(ov.emission)},
      {"hasMetallic", ov.hasMetallic},
      {"metallic", ov.metallic},
      {"hasRoughness", ov.hasRoughness},
      {"roughness", ov.roughness},
      {"hasNormalScale", ov.hasNormalScale},
      {"normalScale", ov.normalScale},
      {"hasOcclusionStrength", ov.hasOcclusionStrength},
      {"occlusionStrength", ov.occlusionStrength},
      {"hasAlphaMode", ov.hasAlphaMode},
      {"alphaMode", ReflectValue::makeEnum(alphaNames[am])},
      {"hasAlphaCutoff", ov.hasAlphaCutoff},
      {"alphaCutoff", ov.alphaCutoff},
      {"hasDoubleSided", ov.hasDoubleSided},
      {"doubleSided", ov.doubleSided},
      {"hasUvScale", ov.hasUvScale},
      {"uvScale", ov.uvScale},
      {"hasUvOffset", ov.hasUvOffset},
      {"uvOffset", ov.uvOffset},
      {"hasDetailTiling", ov.hasDetailTiling},
      {"detailTiling", ov.detailTiling},
      {"hasDetailStrength", ov.hasDetailStrength},
      {"detailStrength", ov.detailStrength},
      {"hasDetailFadeDistance", ov.hasDetailFadeDistance},
      {"detailFadeDistance", ov.detailFadeDistance},
      {"hasDetailNormalAttenuation", ov.hasDetailNormalAttenuation},
      {"detailNormalAttenuation", ov.detailNormalAttenuation},
      {"hasDetailRoughness", ov.hasDetailRoughness},
      {"detailRoughness", ov.detailRoughness},
      {"hasDetailAlbedo", ov.hasDetailAlbedo},
      {"detailAlbedo", ov.detailAlbedo},
      {"hasSss", ov.hasSss},
      {"sss", ov.sss},
      {"albedo", ReflectValue::makeAsset(ov.albedoPath)},
      {"normal", ReflectValue::makeAsset(ov.normalPath)},
      {"metalRough", ReflectValue::makeAsset(ov.metalRoughPath)},
      {"occlusion", ReflectValue::makeAsset(ov.occlusionPath)},
      {"emissive", ReflectValue::makeAsset(ov.emissivePath)},
      {"detailNormal", ReflectValue::makeAsset(ov.detailNormalPath)}};
  if (!ov.slots.empty()) {
    ReflectArray arr;
    arr.reserve(ov.slots.size());
    for (const auto &s : ov.slots)
      arr.emplace_back(materialOverrideToMap(s));
    m.emplace("slots", std::move(arr));
  }
  return m;
}
glm::vec3 rvToVec3(const ReflectValue &v, glm::vec3 fallback) {
  if (auto *p = std::get_if<glm::vec3>(&v.data))
    return *p;
  if (auto *a = std::get_if<ReflectArray>(&v.data); a && a->size() >= 3)
    return {float((*a)[0].asDouble(fallback.x)),
            float((*a)[1].asDouble(fallback.y)),
            float((*a)[2].asDouble(fallback.z))};
  return fallback;
}
glm::vec2 rvToVec2(const ReflectValue &v, glm::vec2 fallback) {
  if (auto *p = std::get_if<glm::vec2>(&v.data))
    return *p;
  if (auto *a = std::get_if<ReflectArray>(&v.data); a && a->size() >= 2)
    return {float((*a)[0].asDouble(fallback.x)),
            float((*a)[1].asDouble(fallback.y))};
  return fallback;
}
bool materialOverrideFromMap(MaterialOverride &ov, const ReflectMap &m,
                             ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "slot")
      ov.slot = int(v.asInt(ov.slot));
    else if (k == "enabled")
      ov.enabled = v.asBool(ov.enabled);
    else if (k == "hasBaseColor")
      ov.hasBaseColor = v.asBool(ov.hasBaseColor);
    else if (k == "baseColor") {
      ov.baseColor = rvToVec3(v, ov.baseColor);
      if (!m.contains("hasBaseColor"))
        ov.hasBaseColor = true;
    } else if (k == "hasOpacity")
      ov.hasOpacity = v.asBool(ov.hasOpacity);
    else if (k == "opacity") {
      ov.opacity = std::clamp(float(v.asDouble(ov.opacity)), 0.f, 1.f);
      if (!m.contains("hasOpacity"))
        ov.hasOpacity = true;
    } else if (k == "hasEmission")
      ov.hasEmission = v.asBool(ov.hasEmission);
    else if (k == "emission") {
      ov.emission = rvToVec3(v, ov.emission);
      if (!m.contains("hasEmission"))
        ov.hasEmission = true;
    } else if (k == "hasMetallic")
      ov.hasMetallic = v.asBool(ov.hasMetallic);
    else if (k == "metallic") {
      ov.metallic = std::clamp(float(v.asDouble(ov.metallic)), 0.f, 1.f);
      if (!m.contains("hasMetallic"))
        ov.hasMetallic = true;
    } else if (k == "hasRoughness")
      ov.hasRoughness = v.asBool(ov.hasRoughness);
    else if (k == "roughness") {
      ov.roughness = std::clamp(float(v.asDouble(ov.roughness)), 0.05f, 1.f);
      if (!m.contains("hasRoughness"))
        ov.hasRoughness = true;
    } else if (k == "hasNormalScale")
      ov.hasNormalScale = v.asBool(ov.hasNormalScale);
    else if (k == "normalScale") {
      ov.normalScale = float(v.asDouble(ov.normalScale));
      if (!m.contains("hasNormalScale"))
        ov.hasNormalScale = true;
    } else if (k == "hasOcclusionStrength")
      ov.hasOcclusionStrength = v.asBool(ov.hasOcclusionStrength);
    else if (k == "occlusionStrength") {
      ov.occlusionStrength =
          std::clamp(float(v.asDouble(ov.occlusionStrength)), 0.f, 1.f);
      if (!m.contains("hasOcclusionStrength"))
        ov.hasOcclusionStrength = true;
    } else if (k == "hasAlphaMode")
      ov.hasAlphaMode = v.asBool(ov.hasAlphaMode);
    else if (k == "alphaMode") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Mask" || s == "MASK")
          ov.alphaMode = AlphaMode::Mask;
        else if (s == "Blend" || s == "BLEND")
          ov.alphaMode = AlphaMode::Blend;
        else
          ov.alphaMode = AlphaMode::Opaque;
      } else {
        ov.alphaMode = AlphaMode(std::clamp<int>(int(v.asInt()), 0, 2));
      }
      if (!m.contains("hasAlphaMode"))
        ov.hasAlphaMode = true;
    } else if (k == "hasAlphaCutoff")
      ov.hasAlphaCutoff = v.asBool(ov.hasAlphaCutoff);
    else if (k == "alphaCutoff") {
      ov.alphaCutoff = std::clamp(float(v.asDouble(ov.alphaCutoff)), 0.f, 1.f);
      if (!m.contains("hasAlphaCutoff"))
        ov.hasAlphaCutoff = true;
    } else if (k == "hasDoubleSided")
      ov.hasDoubleSided = v.asBool(ov.hasDoubleSided);
    else if (k == "doubleSided") {
      ov.doubleSided = v.asBool(ov.doubleSided);
      if (!m.contains("hasDoubleSided"))
        ov.hasDoubleSided = true;
    } else if (k == "hasUvScale")
      ov.hasUvScale = v.asBool(ov.hasUvScale);
    else if (k == "uvScale") {
      ov.uvScale = rvToVec2(v, ov.uvScale);
      if (!m.contains("hasUvScale"))
        ov.hasUvScale = true;
    } else if (k == "hasUvOffset")
      ov.hasUvOffset = v.asBool(ov.hasUvOffset);
    else if (k == "uvOffset") {
      ov.uvOffset = rvToVec2(v, ov.uvOffset);
      if (!m.contains("hasUvOffset"))
        ov.hasUvOffset = true;
    } else if (k == "albedo") {
      ov.albedoPath = v.asString();
      ov.albedoTex.reset();
    } else if (k == "normal") {
      ov.normalPath = v.asString();
      ov.normalTex.reset();
    } else if (k == "metalRough") {
      ov.metalRoughPath = v.asString();
      ov.metalRoughTex.reset();
    } else if (k == "occlusion") {
      ov.occlusionPath = v.asString();
      ov.occlusionTex.reset();
    } else if (k == "hasDetailTiling")
      ov.hasDetailTiling = v.asBool(ov.hasDetailTiling);
    else if (k == "detailTiling") {
      ov.detailTiling =
          std::clamp(float(v.asDouble(ov.detailTiling)), 0.01f, 256.f);
      if (!m.contains("hasDetailTiling"))
        ov.hasDetailTiling = true;
    } else if (k == "hasDetailStrength")
      ov.hasDetailStrength = v.asBool(ov.hasDetailStrength);
    else if (k == "detailStrength") {
      ov.detailStrength =
          std::clamp(float(v.asDouble(ov.detailStrength)), 0.f, 4.f);
      if (!m.contains("hasDetailStrength"))
        ov.hasDetailStrength = true;
    } else if (k == "hasDetailFadeDistance")
      ov.hasDetailFadeDistance = v.asBool(ov.hasDetailFadeDistance);
    else if (k == "detailFadeDistance") {
      ov.detailFadeDistance =
          std::clamp(float(v.asDouble(ov.detailFadeDistance)), 0.f, 500.f);
      if (!m.contains("hasDetailFadeDistance"))
        ov.hasDetailFadeDistance = true;
    } else if (k == "hasDetailNormalAttenuation")
      ov.hasDetailNormalAttenuation = v.asBool(ov.hasDetailNormalAttenuation);
    else if (k == "detailNormalAttenuation") {
      ov.detailNormalAttenuation =
          std::clamp(float(v.asDouble(ov.detailNormalAttenuation)), 0.f, 1.f);
      if (!m.contains("hasDetailNormalAttenuation"))
        ov.hasDetailNormalAttenuation = true;
    } else if (k == "hasDetailRoughness")
      ov.hasDetailRoughness = v.asBool(ov.hasDetailRoughness);
    else if (k == "detailRoughness") {
      ov.detailRoughness =
          std::clamp(float(v.asDouble(ov.detailRoughness)), 0.f, 2.f);
      if (!m.contains("hasDetailRoughness"))
        ov.hasDetailRoughness = true;
    } else if (k == "hasDetailAlbedo")
      ov.hasDetailAlbedo = v.asBool(ov.hasDetailAlbedo);
    else if (k == "detailAlbedo") {
      ov.detailAlbedo =
          std::clamp(float(v.asDouble(ov.detailAlbedo)), 0.f, 2.f);
      if (!m.contains("hasDetailAlbedo"))
        ov.hasDetailAlbedo = true;
    } else if (k == "hasSss")
      ov.hasSss = v.asBool(ov.hasSss);
    else if (k == "sss") {
      ov.sss = std::clamp(float(v.asDouble(ov.sss)), 0.f, 1.f);
      if (!m.contains("hasSss"))
        ov.hasSss = true;
    } else if (k == "slots" && v.isArray()) {
      ov.slots.clear();
      for (const auto &item : std::get<ReflectArray>(v.data)) {
        if (!item.isMap())
          continue;
        MaterialOverride sub{};
        ReflectError subErr;
        if (materialOverrideFromMap(sub, std::get<ReflectMap>(item.data),
                                    subErr))
          ov.slots.push_back(std::move(sub));
      }
    } else if (k == "emissive") {
      ov.emissivePath = v.asString();
      ov.emissiveTex.reset();
    } else if (k == "detailNormal") {
      ov.detailNormalPath = v.asString();
      ov.detailNormalTex.reset();
    }
  }
  return true;
}
void hydrateOverrideTextures(MaterialOverride &ov) {
  auto load = [](const std::string &path, Texture &tex) {
    if (path.empty()) {
      tex.reset();
      return;
    }
    if (tex)
      return;
    try {
      fs::path p = fs::u8path(path);
      std::error_code ec;
      if (fs::is_regular_file(p, ec))
        tex = loadTexture(p);
    } catch (...) {
      tex.reset();
    }
  };
  load(ov.albedoPath, ov.albedoTex);
  load(ov.normalPath, ov.normalTex);
  load(ov.metalRoughPath, ov.metalRoughTex);
  load(ov.occlusionPath, ov.occlusionTex);
  load(ov.emissivePath, ov.emissiveTex);
  load(ov.detailNormalPath, ov.detailNormalTex);
  for (auto &sub : ov.slots)
    if (sub.enabled)
      hydrateOverrideTextures(sub);
}
} // namespace
bool readMaterialOverride(const Object &o, MaterialOverride &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "MaterialOverride", map))
    return false;
  out = {};
  ReflectError err;
  return materialOverrideFromMap(out, map, err);
}
void writeMaterialOverride(Object &o, const MaterialOverride &ov) {
  writeExtensionMap(o, "MaterialOverride", materialOverrideToMap(ov));
}
void removeMaterialOverride(Object &o) {
  removeExtensionMap(o, "MaterialOverride");
}
namespace {
ReflectMap decalToMap(const Decal &d) {
  return {{"enabled", d.enabled},
          {"texture", ReflectValue::makeAsset(d.texturePath)},
          {"normal", ReflectValue::makeAsset(d.normalPath)},
          {"color", ReflectValue::makeColor(d.color)},
          {"opacity", d.opacity},
          {"roughness", d.roughness},
          {"normalStrength", d.normalStrength},
          {"size", d.size},
          {"fadeDistance", d.fadeDistance},
          {"layer", int64_t(d.layer)}};
}
bool decalFromMap(Decal &d, const ReflectMap &m, ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "enabled")
      d.enabled = v.asBool(d.enabled);
    else if (k == "texture") {
      d.texturePath = v.asString();
      d.albedoTex.reset();
    } else if (k == "normal") {
      d.normalPath = v.asString();
      d.normalTex.reset();
    } else if (k == "color")
      d.color = rvToVec3(v, d.color);
    else if (k == "opacity")
      d.opacity = std::clamp(float(v.asDouble(d.opacity)), 0.f, 1.f);
    else if (k == "roughness")
      d.roughness = std::clamp(float(v.asDouble(d.roughness)), 0.05f, 1.f);
    else if (k == "normalStrength")
      d.normalStrength = std::clamp(float(v.asDouble(d.normalStrength)), 0.f, 4.f);
    else if (k == "size")
      d.size = glm::max(rvToVec3(v, d.size), glm::vec3(0.01f));
    else if (k == "fadeDistance")
      d.fadeDistance = std::max(0.f, float(v.asDouble(d.fadeDistance)));
    else if (k == "layer")
      d.layer = int(v.asInt(d.layer));
  }
  return true;
}
void hydrateDecalTextures(Decal &d) {
  auto load = [](const std::string &path, Texture &tex) {
    if (path.empty()) {
      tex.reset();
      return;
    }
    if (tex)
      return;
    try {
      fs::path p = fs::u8path(path);
      std::error_code ec;
      if (fs::is_regular_file(p, ec))
        tex = loadTexture(p);
    } catch (...) {
      tex.reset();
    }
  };
  load(d.texturePath, d.albedoTex);
  load(d.normalPath, d.normalTex);
}
} // namespace
bool readDecal(const Object &o, Decal &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "Decal", map))
    return false;
  out = {};
  ReflectError err;
  return decalFromMap(out, map, err);
}
void writeDecal(Object &o, const Decal &d) {
  writeExtensionMap(o, "Decal", decalToMap(d));
}
void removeDecal(Object &o) { removeExtensionMap(o, "Decal"); }
namespace {
ReflectMap waterSurfaceToMap(const WaterSurface &w) {
  return {
      {"enabled", w.enabled},
      {"size", w.size},
      {"waveAmplitude", w.waveAmplitude},
      {"waveLength", w.waveLength},
      {"waveSpeed", w.waveSpeed},
      {"waveSteepness", w.waveSteepness},
      {"windDir", w.windDir},
      {"shallowColor", ReflectValue::makeColor(w.shallowColor)},
      {"deepColor", ReflectValue::makeColor(w.deepColor)},
      {"depthAbsorption", w.depthAbsorption},
      {"foamDistance", w.foamDistance},
      {"foamStrength", w.foamStrength},
      {"refractionStrength", w.refractionStrength},
      {"reflectivity", w.reflectivity},
      {"roughness", w.roughness},
      {"buoyancy", w.buoyancy},
      {"drag", w.drag},
      {"flowDir", w.flowDir},
      {"flowSpeed", w.flowSpeed},
      {"ripplesEnabled", w.ripplesEnabled},
      {"rippleRadius", w.rippleRadius},
      {"rippleStrength", w.rippleStrength},
      {"dyeDecay", w.dyeDecay}};
}
bool waterSurfaceFromMap(WaterSurface &w, const ReflectMap &m, ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "enabled")
      w.enabled = v.asBool(w.enabled);
    else if (k == "size")
      w.size = glm::max(rvToVec2(v, w.size), glm::vec2(0.5f));
    else if (k == "waveAmplitude")
      w.waveAmplitude = std::clamp(float(v.asDouble(w.waveAmplitude)), 0.f, 4.f);
    else if (k == "waveLength")
      w.waveLength = std::clamp(float(v.asDouble(w.waveLength)), 0.25f, 100.f);
    else if (k == "waveSpeed")
      w.waveSpeed = std::clamp(float(v.asDouble(w.waveSpeed)), -10.f, 10.f);
    else if (k == "waveSteepness")
      w.waveSteepness = std::clamp(float(v.asDouble(w.waveSteepness)), 0.f, 0.95f);
    else if (k == "windDir")
      w.windDir = rvToVec2(v, w.windDir);
    else if (k == "shallowColor")
      w.shallowColor = rvToVec3(v, w.shallowColor);
    else if (k == "deepColor")
      w.deepColor = rvToVec3(v, w.deepColor);
    else if (k == "depthAbsorption")
      w.depthAbsorption = std::clamp(float(v.asDouble(w.depthAbsorption)), 0.02f, 10.f);
    else if (k == "foamDistance")
      w.foamDistance = std::clamp(float(v.asDouble(w.foamDistance)), 0.01f, 10.f);
    else if (k == "foamStrength")
      w.foamStrength = std::clamp(float(v.asDouble(w.foamStrength)), 0.f, 2.f);
    else if (k == "refractionStrength")
      w.refractionStrength = std::clamp(float(v.asDouble(w.refractionStrength)), 0.f, 0.25f);
    else if (k == "reflectivity")
      w.reflectivity = std::clamp(float(v.asDouble(w.reflectivity)), 0.f, 2.f);
    else if (k == "roughness")
      w.roughness = std::clamp(float(v.asDouble(w.roughness)), 0.02f, 1.f);
    else if (k == "buoyancy")
      w.buoyancy = std::clamp(float(v.asDouble(w.buoyancy)), 0.f, 10.f);
    else if (k == "drag")
      w.drag = std::clamp(float(v.asDouble(w.drag)), 0.f, 20.f);
    else if (k == "flowDir")
      w.flowDir = rvToVec2(v, w.flowDir);
    else if (k == "flowSpeed")
      w.flowSpeed = std::clamp(float(v.asDouble(w.flowSpeed)), -20.f, 20.f);
    else if (k == "ripplesEnabled")
      w.ripplesEnabled = v.asBool(w.ripplesEnabled);
    else if (k == "rippleRadius")
      w.rippleRadius = std::clamp(float(v.asDouble(w.rippleRadius)), 2.f, 120.f);
    else if (k == "rippleStrength")
      w.rippleStrength = std::clamp(float(v.asDouble(w.rippleStrength)), 0.f, 4.f);
    else if (k == "dyeDecay")
      w.dyeDecay = std::clamp(float(v.asDouble(w.dyeDecay)), 0.f, 2.f);
  }
  return true;
}
} // namespace
bool readWaterSurface(const Object &o, WaterSurface &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "WaterSurface", map))
    return false;
  out = {};
  ReflectError err;
  return waterSurfaceFromMap(out, map, err);
}
void writeWaterSurface(Object &o, const WaterSurface &w) {
  writeExtensionMap(o, "WaterSurface", waterSurfaceToMap(w));
}
void removeWaterSurface(Object &o) { removeExtensionMap(o, "WaterSurface"); }
namespace {
ReflectMap fluidEmitterToMap(const FluidEmitter &f) {
  static const char *modeNames[] = {"Stream", "Spray", "Rain", "Burst"};
  int m = std::clamp(f.mode, 0, 3);
  return {
      {"enabled", f.enabled},
      {"rate", f.rate},
      {"speed", f.speed},
      {"spread", f.spread},
      {"radius", f.radius},
      {"particleRadius", f.particleRadius},
      {"density", f.density},
      {"viscosity", f.viscosity},
      {"color", ReflectValue::makeColor(f.color)},
      {"opacity", f.opacity},
      {"lifetime", f.lifetime},
      {"gravityScale", f.gravityScale},
      {"dyeStrength", f.dyeStrength},
      {"splashStrength", f.splashStrength},
      {"mode", ReflectValue::makeEnum(modeNames[m])},
      {"localOffset", f.localOffset},
      {"direction", f.direction},
      {"maxParticles", int64_t(f.maxParticles)}};
}
bool fluidEmitterFromMap(FluidEmitter &f, const ReflectMap &m, ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "enabled")
      f.enabled = v.asBool(f.enabled);
    else if (k == "rate")
      f.rate = std::clamp(float(v.asDouble(f.rate)), 0.f, 2000.f);
    else if (k == "speed")
      f.speed = std::clamp(float(v.asDouble(f.speed)), 0.f, 40.f);
    else if (k == "spread")
      f.spread = std::clamp(float(v.asDouble(f.spread)), 0.f, 85.f);
    else if (k == "radius")
      f.radius = std::clamp(float(v.asDouble(f.radius)), 0.005f, 10.f);
    else if (k == "particleRadius")
      f.particleRadius = std::clamp(float(v.asDouble(f.particleRadius)), 0.02f, 0.35f);
    else if (k == "density")
      f.density = std::clamp(float(v.asDouble(f.density)), 100.f, 4000.f);
    else if (k == "viscosity")
      f.viscosity = std::clamp(float(v.asDouble(f.viscosity)), 0.f, 1.f);
    else if (k == "color")
      f.color = rvToVec3(v, f.color);
    else if (k == "opacity")
      f.opacity = std::clamp(float(v.asDouble(f.opacity)), 0.f, 1.f);
    else if (k == "lifetime")
      f.lifetime = std::clamp(float(v.asDouble(f.lifetime)), 0.2f, 60.f);
    else if (k == "gravityScale")
      f.gravityScale = std::clamp(float(v.asDouble(f.gravityScale)), -2.f, 4.f);
    else if (k == "dyeStrength")
      f.dyeStrength = std::clamp(float(v.asDouble(f.dyeStrength)), 0.f, 2.f);
    else if (k == "splashStrength")
      f.splashStrength = std::clamp(float(v.asDouble(f.splashStrength)), 0.f, 2.f);
    else if (k == "mode") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Spray") f.mode = 1;
        else if (s == "Rain") f.mode = 2;
        else if (s == "Burst") f.mode = 3;
        else f.mode = 0;
      } else {
        f.mode = std::clamp(int(v.asInt(f.mode)), 0, 3);
      }
    } else if (k == "localOffset")
      f.localOffset = rvToVec3(v, f.localOffset);
    else if (k == "direction")
      f.direction = rvToVec3(v, f.direction);
    else if (k == "maxParticles")
      f.maxParticles = std::clamp(int(v.asInt(f.maxParticles)), 10, 4096);
  }
  return true;
}
} // namespace
bool readFluidEmitter(const Object &o, FluidEmitter &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "FluidEmitter", map))
    return false;
  out = {};
  ReflectError err;
  return fluidEmitterFromMap(out, map, err);
}
void writeFluidEmitter(Object &o, const FluidEmitter &f) {
  writeExtensionMap(o, "FluidEmitter", fluidEmitterToMap(f));
}
void removeFluidEmitter(Object &o) { removeExtensionMap(o, "FluidEmitter"); }
namespace {
ReflectMap particleEmitterToMap(const ParticleEmitter &e) {
  static const char *shapeNames[] = {"Point", "Sphere", "Box", "Cone", "Circle",
                                     "MeshSurface"};
  static const char *blendNames[] = {"Alpha", "Additive", "Distort"};
  static const char *alignNames[] = {"Billboard", "Stretched", "Horizontal"};
  static const char *procNames[] = {"SoftCircle", "Smoke", "Spark", "Ring",
                                    "Flame", "Drop", "HeatNoise",
                                    "Rain", "Snow", "Leaf", "Bubble", "Star", "Confetti"};
  return {
      {"enabled", e.enabled},
      {"playOnAwake", e.playOnAwake},
      {"loop", e.loop},
      {"prewarm", e.prewarm},
      {"worldSpace", e.worldSpace},
      {"duration", e.duration},
      {"maxParticles", int64_t(e.maxParticles)},
      {"shape", ReflectValue::makeEnum(shapeNames[std::clamp(int(e.shape), 0, 5)])},
      {"shapeSize", e.shapeSize},
      {"localOffset", e.localOffset},
      {"direction", e.direction},
      {"emitFromEdge", e.emitFromEdge},
      {"rate", e.rate},
      {"burstCount", int64_t(e.burstCount)},
      {"burstInterval", e.burstInterval},
      {"delay", e.delay},
      {"speedMin", e.speedMin},
      {"speedMax", e.speedMax},
      {"spread", e.spread},
      {"gravityScale", e.gravityScale},
      {"drag", e.drag},
      {"wind", e.wind},
      {"turbulenceStrength", e.turbulenceStrength},
      {"turbulenceFreq", e.turbulenceFreq},
      {"turbulenceSpeed", e.turbulenceSpeed},
      {"radialForce", e.radialForce},
      {"floorCollision", e.floorCollision},
      {"floorY", e.floorY},
      {"bounce", e.bounce},
      {"friction", e.friction},
      {"killOnHit", e.killOnHit},
      {"worldCollision", e.worldCollision},
      {"blendMode", ReflectValue::makeEnum(blendNames[std::clamp(int(e.blendMode), 0, 2)])},
      {"alignMode", ReflectValue::makeEnum(alignNames[std::clamp(int(e.alignMode), 0, 2)])},
      {"proceduralTex", ReflectValue::makeEnum(procNames[std::clamp(int(e.proceduralTex), 0, 12)])},
      {"texture", ReflectValue::makeAsset(e.texture)},
      {"flipbookCols", int64_t(e.flipbookCols)},
      {"flipbookRows", int64_t(e.flipbookRows)},
      {"softness", e.softness},
      {"receiveLighting", e.receiveLighting},
      {"stretchFactor", e.stretchFactor},
      {"hdrIntensity", e.hdrIntensity},
      {"distortionStrength", e.distortionStrength},
      {"colorStart", ReflectValue::makeColor(e.colorStart)},
      {"colorMid", ReflectValue::makeColor(e.colorMid)},
      {"colorEnd", ReflectValue::makeColor(e.colorEnd)},
      {"colorMidTime", e.colorMidTime},
      {"alpha", e.alpha},
      {"fadeIn", e.fadeIn},
      {"fadeOut", e.fadeOut},
      {"sizeStart", e.sizeStart},
      {"sizeMid", e.sizeMid},
      {"sizeEnd", e.sizeEnd},
      {"sizeMidTime", e.sizeMidTime},
      {"rotStartMin", e.rotStartMin},
      {"rotStartMax", e.rotStartMax},
      {"rotSpeedMin", e.rotSpeedMin},
      {"rotSpeedMax", e.rotSpeedMax},
      {"lifetimeMin", e.lifetimeMin},
      {"lifetimeMax", e.lifetimeMax},
      {"surfaceFilter", int64_t(e.surfaceFilter)},
      {"targetEntity", e.targetEntity},
      {"surfaceOffset", e.surfaceOffset},
      {"inheritSurfaceNormal", e.inheritSurfaceNormal},
      {"ignitionSpreadSpeed", e.ignitionSpreadSpeed},
      {"ignitionRadius", e.ignitionRadius}};
}
bool particleEmitterFromMap(ParticleEmitter &e, const ReflectMap &m,
                            ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "enabled") e.enabled = v.asBool(e.enabled);
    else if (k == "playOnAwake") e.playOnAwake = v.asBool(e.playOnAwake);
    else if (k == "loop") e.loop = v.asBool(e.loop);
    else if (k == "prewarm") e.prewarm = v.asBool(e.prewarm);
    else if (k == "worldSpace") e.worldSpace = v.asBool(e.worldSpace);
    else if (k == "duration") e.duration = std::clamp(float(v.asDouble(e.duration)), 0.f, 3600.f);
    else if (k == "maxParticles") e.maxParticles = std::clamp(int(v.asInt(e.maxParticles)), 1, 16384);
    else if (k == "shape") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Point") e.shape = ParticleShape::Point;
        else if (s == "Sphere") e.shape = ParticleShape::Sphere;
        else if (s == "Box") e.shape = ParticleShape::Box;
        else if (s == "Circle") e.shape = ParticleShape::Circle;
        else if (s == "MeshSurface") e.shape = ParticleShape::MeshSurface;
        else e.shape = ParticleShape::Cone;
      } else e.shape = ParticleShape(std::clamp(int(v.asInt(int(e.shape))), 0, 5));
    } else if (k == "shapeSize") e.shapeSize = rvToVec3(v, e.shapeSize);
    else if (k == "localOffset") e.localOffset = rvToVec3(v, e.localOffset);
    else if (k == "direction") e.direction = rvToVec3(v, e.direction);
    else if (k == "emitFromEdge") e.emitFromEdge = v.asBool(e.emitFromEdge);
    else if (k == "rate") e.rate = std::clamp(float(v.asDouble(e.rate)), 0.f, 10000.f);
    else if (k == "burstCount") e.burstCount = std::clamp(int(v.asInt(e.burstCount)), 0, 4096);
    else if (k == "burstInterval") e.burstInterval = std::clamp(float(v.asDouble(e.burstInterval)), 0.f, 300.f);
    else if (k == "delay") e.delay = std::clamp(float(v.asDouble(e.delay)), 0.f, 300.f);
    else if (k == "speedMin") e.speedMin = std::clamp(float(v.asDouble(e.speedMin)), 0.f, 200.f);
    else if (k == "speedMax") e.speedMax = std::clamp(float(v.asDouble(e.speedMax)), 0.f, 200.f);
    else if (k == "spread") e.spread = std::clamp(float(v.asDouble(e.spread)), 0.f, 180.f);
    else if (k == "gravityScale") e.gravityScale = std::clamp(float(v.asDouble(e.gravityScale)), -10.f, 10.f);
    else if (k == "drag") e.drag = std::clamp(float(v.asDouble(e.drag)), 0.f, 30.f);
    else if (k == "wind") e.wind = rvToVec3(v, e.wind);
    else if (k == "turbulenceStrength") e.turbulenceStrength = std::clamp(float(v.asDouble(e.turbulenceStrength)), 0.f, 50.f);
    else if (k == "turbulenceFreq") e.turbulenceFreq = std::clamp(float(v.asDouble(e.turbulenceFreq)), 0.05f, 20.f);
    else if (k == "turbulenceSpeed") e.turbulenceSpeed = std::clamp(float(v.asDouble(e.turbulenceSpeed)), -20.f, 20.f);
    else if (k == "radialForce") e.radialForce = std::clamp(float(v.asDouble(e.radialForce)), -100.f, 100.f);
    else if (k == "floorCollision") e.floorCollision = v.asBool(e.floorCollision);
    else if (k == "floorY") e.floorY = float(v.asDouble(e.floorY));
    else if (k == "bounce") e.bounce = std::clamp(float(v.asDouble(e.bounce)), 0.f, 1.f);
    else if (k == "friction") e.friction = std::clamp(float(v.asDouble(e.friction)), 0.f, 1.f);
    else if (k == "killOnHit") e.killOnHit = v.asBool(e.killOnHit);
    else if (k == "worldCollision") e.worldCollision = v.asBool(e.worldCollision);
    else if (k == "blendMode") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Additive") e.blendMode = ParticleBlend::Additive;
        else if (s == "Distort") e.blendMode = ParticleBlend::Distort;
        else e.blendMode = ParticleBlend::Alpha;
      } else e.blendMode = ParticleBlend(std::clamp(int(v.asInt(int(e.blendMode))), 0, 2));
    } else if (k == "alignMode") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Stretched") e.alignMode = ParticleAlign::Stretched;
        else if (s == "Horizontal") e.alignMode = ParticleAlign::Horizontal;
        else e.alignMode = ParticleAlign::Billboard;
      } else e.alignMode = ParticleAlign(std::clamp(int(v.asInt(int(e.alignMode))), 0, 2));
    } else if (k == "proceduralTex") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "SoftCircle") e.proceduralTex = ParticleProcedural::SoftCircle;
        else if (s == "Spark") e.proceduralTex = ParticleProcedural::Spark;
        else if (s == "Ring") e.proceduralTex = ParticleProcedural::Ring;
        else if (s == "Flame") e.proceduralTex = ParticleProcedural::Flame;
        else if (s == "Drop") e.proceduralTex = ParticleProcedural::Drop;
        else if (s == "HeatNoise") e.proceduralTex = ParticleProcedural::HeatNoise;
        else if (s == "Rain") e.proceduralTex = ParticleProcedural::Rain;
        else if (s == "Snow") e.proceduralTex = ParticleProcedural::Snow;
        else if (s == "Leaf") e.proceduralTex = ParticleProcedural::Leaf;
        else if (s == "Bubble") e.proceduralTex = ParticleProcedural::Bubble;
        else if (s == "Star") e.proceduralTex = ParticleProcedural::Star;
        else if (s == "Confetti") e.proceduralTex = ParticleProcedural::Confetti;
        else e.proceduralTex = ParticleProcedural::Smoke;
      } else e.proceduralTex = ParticleProcedural(std::clamp(int(v.asInt(int(e.proceduralTex))), 0, 12));
    } else if (k == "texture") e.texture = v.asString();
    else if (k == "flipbookCols") e.flipbookCols = std::clamp(int(v.asInt(e.flipbookCols)), 1, 64);
    else if (k == "flipbookRows") e.flipbookRows = std::clamp(int(v.asInt(e.flipbookRows)), 1, 64);
    else if (k == "softness") e.softness = std::clamp(float(v.asDouble(e.softness)), 0.f, 20.f);
    else if (k == "receiveLighting") e.receiveLighting = std::clamp(float(v.asDouble(e.receiveLighting)), 0.f, 1.f);
    else if (k == "stretchFactor") e.stretchFactor = std::clamp(float(v.asDouble(e.stretchFactor)), 0.f, 20.f);
    else if (k == "hdrIntensity") e.hdrIntensity = std::clamp(float(v.asDouble(e.hdrIntensity)), 0.f, 50.f);
    else if (k == "distortionStrength") e.distortionStrength = std::clamp(float(v.asDouble(e.distortionStrength)), 0.f, 0.25f);
    else if (k == "colorStart") e.colorStart = rvToVec3(v, e.colorStart);
    else if (k == "colorMid") e.colorMid = rvToVec3(v, e.colorMid);
    else if (k == "colorEnd") e.colorEnd = rvToVec3(v, e.colorEnd);
    else if (k == "colorMidTime") e.colorMidTime = std::clamp(float(v.asDouble(e.colorMidTime)), 0.01f, 0.99f);
    else if (k == "alpha") e.alpha = std::clamp(float(v.asDouble(e.alpha)), 0.f, 1.f);
    else if (k == "fadeIn") e.fadeIn = std::clamp(float(v.asDouble(e.fadeIn)), 0.f, 1.f);
    else if (k == "fadeOut") e.fadeOut = std::clamp(float(v.asDouble(e.fadeOut)), 0.f, 1.f);
    else if (k == "sizeStart") e.sizeStart = std::clamp(float(v.asDouble(e.sizeStart)), 0.001f, 100.f);
    else if (k == "sizeMid") e.sizeMid = std::clamp(float(v.asDouble(e.sizeMid)), 0.001f, 100.f);
    else if (k == "sizeEnd") e.sizeEnd = std::clamp(float(v.asDouble(e.sizeEnd)), 0.001f, 100.f);
    else if (k == "sizeMidTime") e.sizeMidTime = std::clamp(float(v.asDouble(e.sizeMidTime)), 0.01f, 0.99f);
    else if (k == "rotStartMin") e.rotStartMin = float(v.asDouble(e.rotStartMin));
    else if (k == "rotStartMax") e.rotStartMax = float(v.asDouble(e.rotStartMax));
    else if (k == "rotSpeedMin") e.rotSpeedMin = float(v.asDouble(e.rotSpeedMin));
    else if (k == "rotSpeedMax") e.rotSpeedMax = float(v.asDouble(e.rotSpeedMax));
    else if (k == "lifetimeMin") e.lifetimeMin = std::clamp(float(v.asDouble(e.lifetimeMin)), 0.02f, 120.f);
    else if (k == "lifetimeMax") e.lifetimeMax = std::clamp(float(v.asDouble(e.lifetimeMax)), 0.02f, 120.f);
    else if (k == "surfaceFilter") {
      if (v.isString()) {
        std::string s = v.asString();
        if (s == "Leaves" || s == "AlphaMask" || s == "Mask") e.surfaceFilter = 1;
        else if (s == "Branches" || s == "Opaque" || s == "Wood") e.surfaceFilter = 2;
        else e.surfaceFilter = 0;
      } else e.surfaceFilter = std::clamp(int(v.asInt(e.surfaceFilter)), 0, 2);
    } else if (k == "targetEntity") e.targetEntity = v.asString();
    else if (k == "surfaceOffset") e.surfaceOffset = std::clamp(float(v.asDouble(e.surfaceOffset)), -1.f, 2.f);
    else if (k == "inheritSurfaceNormal") e.inheritSurfaceNormal = v.asBool(e.inheritSurfaceNormal);
    else if (k == "ignitionSpreadSpeed") e.ignitionSpreadSpeed = std::clamp(float(v.asDouble(e.ignitionSpreadSpeed)), 0.f, 50.f);
    else if (k == "ignitionRadius") e.ignitionRadius = std::clamp(float(v.asDouble(e.ignitionRadius)), 0.f, 100.f);
  }
  return true;
}
} // namespace
bool readParticleEmitter(const Object &o, ParticleEmitter &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "ParticleEmitter", map))
    return false;
  out = {};
  ReflectError err;
  return particleEmitterFromMap(out, map, err);
}
void writeParticleEmitter(Object &o, const ParticleEmitter &e) {
  writeExtensionMap(o, "ParticleEmitter", particleEmitterToMap(e));
}
void removeParticleEmitter(Object &o) {
  removeExtensionMap(o, "ParticleEmitter");
}
namespace {
ReflectMap vehicleWheelToMap(const VehicleWheel &w) {
  return {
      {"position", w.position},
      {"radius", w.radius},
      {"width", w.width},
      {"suspensionMin", w.suspensionMin},
      {"suspensionMax", w.suspensionMax},
      {"suspensionFrequency", w.suspensionFrequency},
      {"suspensionDamping", w.suspensionDamping},
      {"maxSteerAngle", w.maxSteerAngle},
      {"driven", w.driven},
      {"handBrake", w.handBrake},
      {"frictionLongitudinal", w.frictionLongitudinal},
      {"frictionLateral", w.frictionLateral},
      {"visualEntity", w.visualEntity},
      {"visualRotationOffset", w.visualRotationOffset}};
}
bool vehicleWheelFromMap(VehicleWheel &w, const ReflectMap &m) {
  for (const auto &[k, v] : m) {
    if (k == "position" || k == "pos")
      w.position = rvToVec3(v, w.position);
    else if (k == "radius")
      w.radius = std::clamp(float(v.asDouble(w.radius)), 0.03f, 5.f);
    else if (k == "width")
      w.width = std::clamp(float(v.asDouble(w.width)), 0.01f, 3.f);
    else if (k == "suspensionMin" || k == "suspension_min")
      w.suspensionMin = std::clamp(float(v.asDouble(w.suspensionMin)), 0.005f, 3.f);
    else if (k == "suspensionMax" || k == "suspension_max")
      w.suspensionMax = std::clamp(float(v.asDouble(w.suspensionMax)), 0.01f, 4.f);
    else if (k == "suspensionFrequency" || k == "suspension_frequency" || k == "frequency")
      w.suspensionFrequency =
          std::clamp(float(v.asDouble(w.suspensionFrequency)), 0.2f, 20.f);
    else if (k == "suspensionDamping" || k == "suspension_damping" || k == "damping")
      w.suspensionDamping =
          std::clamp(float(v.asDouble(w.suspensionDamping)), 0.05f, 4.f);
    else if (k == "maxSteerAngle" || k == "max_steer" || k == "max_steer_angle")
      w.maxSteerAngle = std::clamp(float(v.asDouble(w.maxSteerAngle)), 0.f, 80.f);
    else if (k == "driven")
      w.driven = v.asBool(w.driven);
    else if (k == "handBrake" || k == "handbrake")
      w.handBrake = v.asBool(w.handBrake);
    else if (k == "frictionLongitudinal" || k == "friction_long" || k == "friction_longitudinal")
      w.frictionLongitudinal =
          std::clamp(float(v.asDouble(w.frictionLongitudinal)), 0.05f, 5.f);
    else if (k == "frictionLateral" || k == "friction_lat" || k == "friction_lateral")
      w.frictionLateral =
          std::clamp(float(v.asDouble(w.frictionLateral)), 0.05f, 5.f);
    else if (k == "visualEntity" || k == "visual_entity" || k == "visual")
      w.visualEntity = v.asString(w.visualEntity);
    else if (k == "visualRotationOffset" || k == "visual_rotation")
      w.visualRotationOffset = rvToVec3(v, w.visualRotationOffset);
  }
  if (w.suspensionMax <= w.suspensionMin + 0.005f)
    w.suspensionMax = w.suspensionMin + 0.02f;
  return true;
}
ReflectMap vehicleToMap(const Vehicle &veh) {
  ReflectArray wheelsArr;
  wheelsArr.reserve(veh.wheels.size());
  for (const auto &w : veh.wheels)
    wheelsArr.push_back(ReflectValue::makeStruct(vehicleWheelToMap(w)));
  ReflectArray gearsArr;
  gearsArr.reserve(veh.gearRatios.size());
  for (float g : veh.gearRatios)
    gearsArr.emplace_back(double(g));
  ReflectArray revArr;
  revArr.reserve(veh.reverseGearRatios.size());
  for (float g : veh.reverseGearRatios)
    revArr.emplace_back(double(g));
  return {
      {"enabled", veh.enabled},
      {"chassisSize", veh.chassisSize},
      {"chassisOffset", veh.chassisOffset},
      {"centerOfMassOffset", veh.centerOfMassOffset},
      {"mass", veh.mass},
      {"forward", veh.forward},
      {"maxPitchRollAngle", veh.maxPitchRollAngle},
      {"maxTorque", veh.maxTorque},
      {"minRpm", veh.minRpm},
      {"maxRpm", veh.maxRpm},
      {"shiftUpRpm", veh.shiftUpRpm},
      {"shiftDownRpm", veh.shiftDownRpm},
      {"differentialRatio", veh.differentialRatio},
      {"gearRatios", std::move(gearsArr)},
      {"reverseGearRatios", std::move(revArr)},
      {"automaticTransmission", veh.automaticTransmission},
      {"maxBrakeTorque", veh.maxBrakeTorque},
      {"maxHandBrakeTorque", veh.maxHandBrakeTorque},
      {"antiRollStiffness", veh.antiRollStiffness},
      {"steeringSpeed", veh.steeringSpeed},
      {"steeringHighSpeedFactor", veh.steeringHighSpeedFactor},
      {"yawTorque", veh.yawTorque},
      {"linearDamping", veh.linearDamping},
      {"angularDamping", veh.angularDamping},
      {"playerControlled", veh.playerControlled},
      {"autoCamera", veh.autoCamera},
      {"cameraDistance", veh.cameraDistance},
      {"cameraHeight", veh.cameraHeight},
      {"wheels", std::move(wheelsArr)}};
}
bool vehicleFromMap(Vehicle &veh, const ReflectMap &m, ReflectError &) {
  for (const auto &[k, v] : m) {
    if (k == "enabled")
      veh.enabled = v.asBool(veh.enabled);
    else if (k == "chassisSize" || k == "chassis_size")
      veh.chassisSize = glm::max(rvToVec3(v, veh.chassisSize), glm::vec3(0.05f));
    else if (k == "chassisOffset" || k == "chassis_offset")
      veh.chassisOffset = rvToVec3(v, veh.chassisOffset);
    else if (k == "centerOfMassOffset" || k == "com_offset")
      veh.centerOfMassOffset = rvToVec3(v, veh.centerOfMassOffset);
    else if (k == "mass")
      veh.mass = std::clamp(float(v.asDouble(veh.mass)), 1.f, 100000.f);
    else if (k == "forward") {
      glm::vec3 f = rvToVec3(v, veh.forward);
      if (glm::length(f) > 1e-4f)
        veh.forward = glm::normalize(f);
    } else if (k == "maxPitchRollAngle" || k == "max_pitch_roll")
      veh.maxPitchRollAngle =
          std::clamp(float(v.asDouble(veh.maxPitchRollAngle)), 2.f, 180.f);
    else if (k == "maxTorque" || k == "max_torque")
      veh.maxTorque = std::clamp(float(v.asDouble(veh.maxTorque)), 1.f, 20000.f);
    else if (k == "minRpm" || k == "min_rpm")
      veh.minRpm = std::clamp(float(v.asDouble(veh.minRpm)), 100.f, 5000.f);
    else if (k == "maxRpm" || k == "max_rpm")
      veh.maxRpm = std::clamp(float(v.asDouble(veh.maxRpm)), 500.f, 25000.f);
    else if (k == "shiftUpRpm" || k == "shift_up_rpm")
      veh.shiftUpRpm =
          std::clamp(float(v.asDouble(veh.shiftUpRpm)), 300.f, 24000.f);
    else if (k == "shiftDownRpm" || k == "shift_down_rpm")
      veh.shiftDownRpm =
          std::clamp(float(v.asDouble(veh.shiftDownRpm)), 100.f, 20000.f);
    else if (k == "differentialRatio" || k == "differential_ratio")
      veh.differentialRatio =
          std::clamp(float(v.asDouble(veh.differentialRatio)), 0.1f, 25.f);
    else if ((k == "gearRatios" || k == "gear_ratios") && v.isArray()) {
      std::vector<float> ratios;
      for (const auto &it : std::get<ReflectArray>(v.data)) {
        float g = float(it.asDouble(0.0));
        if (std::isfinite(g) && g > 0.05f && g < 30.f)
          ratios.push_back(g);
      }
      if (!ratios.empty())
        veh.gearRatios = std::move(ratios);
    } else if ((k == "reverseGearRatios" || k == "reverse_gear_ratios") && v.isArray()) {
      std::vector<float> ratios;
      for (const auto &it : std::get<ReflectArray>(v.data)) {
        float g = float(it.asDouble(0.0));
        if (std::isfinite(g) && std::abs(g) > 0.05f && std::abs(g) < 30.f)
          ratios.push_back(-std::abs(g));
      }
      if (!ratios.empty())
        veh.reverseGearRatios = std::move(ratios);
    } else if (k == "automaticTransmission" || k == "automatic_transmission")
      veh.automaticTransmission = v.asBool(veh.automaticTransmission);
    else if (k == "maxBrakeTorque" || k == "max_brake_torque")
      veh.maxBrakeTorque =
          std::clamp(float(v.asDouble(veh.maxBrakeTorque)), 0.f, 50000.f);
    else if (k == "maxHandBrakeTorque" || k == "max_handbrake_torque")
      veh.maxHandBrakeTorque =
          std::clamp(float(v.asDouble(veh.maxHandBrakeTorque)), 0.f, 50000.f);
    else if (k == "antiRollStiffness" || k == "anti_roll")
      veh.antiRollStiffness =
          std::clamp(float(v.asDouble(veh.antiRollStiffness)), 0.f, 50000.f);
    else if (k == "steeringSpeed" || k == "steering_speed")
      veh.steeringSpeed =
          std::clamp(float(v.asDouble(veh.steeringSpeed)), 0.5f, 40.f);
    else if (k == "steeringHighSpeedFactor" || k == "steering_high_speed")
      veh.steeringHighSpeedFactor =
          std::clamp(float(v.asDouble(veh.steeringHighSpeedFactor)), 0.05f, 1.f);
    else if (k == "yawTorque" || k == "yaw_torque")
      veh.yawTorque =
          std::clamp(float(v.asDouble(veh.yawTorque)), 0.f, 50000.f);
    else if (k == "linearDamping" || k == "linear_damping")
      veh.linearDamping =
          std::clamp(float(v.asDouble(veh.linearDamping)), 0.f, 10.f);
    else if (k == "angularDamping" || k == "angular_damping")
      veh.angularDamping =
          std::clamp(float(v.asDouble(veh.angularDamping)), 0.f, 10.f);
    else if (k == "playerControlled" || k == "player_controlled")
      veh.playerControlled = v.asBool(veh.playerControlled);
    else if (k == "autoCamera" || k == "auto_camera")
      veh.autoCamera = v.asBool(veh.autoCamera);
    else if (k == "cameraDistance" || k == "camera_distance")
      veh.cameraDistance =
          std::clamp(float(v.asDouble(veh.cameraDistance)), 0.5f, 50.f);
    else if (k == "cameraHeight" || k == "camera_height")
      veh.cameraHeight =
          std::clamp(float(v.asDouble(veh.cameraHeight)), 0.1f, 25.f);
    else if (k == "wheels" && v.isArray()) {
      const auto &arr = std::get<ReflectArray>(v.data);
      veh.wheels.clear();
      veh.wheels.reserve(std::min<size_t>(arr.size(), 16));
      for (const auto &item : arr) {
        if (!item.isMap() || veh.wheels.size() >= 16)
          continue;
        VehicleWheel w{};
        vehicleWheelFromMap(w, std::get<ReflectMap>(item.data));
        veh.wheels.push_back(std::move(w));
      }
    }
  }
  if (veh.maxRpm <= veh.minRpm + 100.f)
    veh.maxRpm = veh.minRpm + 500.f;
  if (veh.gearRatios.empty())
    veh.gearRatios = {2.5f};
  if (veh.reverseGearRatios.empty())
    veh.reverseGearRatios = {-2.5f};
  return true;
}
} // namespace
bool readVehicle(const Object &o, Vehicle &out) {
  ReflectMap map;
  if (!readExtensionMap(o, "Vehicle", map))
    return false;
  out = {};
  ReflectError err;
  return vehicleFromMap(out, map, err);
}
void writeVehicle(Object &o, const Vehicle &v) {
  writeExtensionMap(o, "Vehicle", vehicleToMap(v));
}
void removeVehicle(Object &o) { removeExtensionMap(o, "Vehicle"); }
bool loadVehicleFromJsonFile(const fs::path &path, Vehicle &out,
                             std::string *outError) {
  try {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      if (outError)
        *outError = "Cannot open vehicle JSON file";
      return false;
    }
    nlohmann::json j = nlohmann::json::parse(in);
    if (!j.is_object()) {
      if (outError)
        *outError = "Vehicle JSON root must be an object";
      return false;
    }
    ReflectMap map = jsonToReflectMap(j);
    ReflectError err;
    return vehicleFromMap(out, map, err);
  } catch (const std::exception &ex) {
    if (outError)
      *outError = ex.what();
    return false;
  }
}
void registerEngineExtensionComponents() {
  static bool registered = false;
  if (registered)
    return;
  registered = true;
  auto &reg = ReflectionRegistry::instance();
  if (!reg.findComponent("MaterialOverride")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "MaterialOverride";
    d.category = "Rendering";
    d.description = "Per-entity material instance override (colors, PBR factors, alpha mode, UVs, textures) without duplicating meshes.";
    d.notifySubsystems = {"render"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    addF("slot", FieldType::Int, "Submesh slot (-1 = all).", int64_t(-1));
    addF("enabled", FieldType::Bool, "Enable material override.", true);
    addF("baseColor", FieldType::Color, "Base color RGB multiplier.",
         ReflectValue::makeColor(glm::vec3(1.f)));
    addF("opacity", FieldType::Float, "Opacity factor (0..1).", 1.f);
    addF("emission", FieldType::Color, "Emissive RGB color.",
         ReflectValue::makeColor(glm::vec3(0.f)));
    addF("metallic", FieldType::Float, "Metallic factor (0..1).", 0.f);
    addF("roughness", FieldType::Float, "Roughness factor (0.05..1).", 0.8f);
    addF("normalScale", FieldType::Float, "Normal map scale.", 1.f);
    addF("occlusionStrength", FieldType::Float, "AO map strength (0..1).", 1.f);
    {
      FieldDesc f;
      f.name = "alphaMode";
      f.label = "alphaMode";
      f.type = FieldType::Enum;
      f.description = "Alpha mode (Opaque, Mask, Blend).";
      f.defaultValue = ReflectValue::makeEnum("Opaque");
      f.enumValues = {{0, "Opaque", "Opaque"},
                      {1, "Mask", "Mask"},
                      {2, "Blend", "Blend"}};
      d.fields.push_back(std::move(f));
    }
    addF("alphaCutoff", FieldType::Float, "Alpha mask cutoff (0..1).", 0.5f);
    addF("doubleSided", FieldType::Bool, "Disable back-face culling.", false);
    addF("uvScale", FieldType::Vec2, "UV tiling scale.", glm::vec2(1.f));
    addF("uvOffset", FieldType::Vec2, "UV offset.", glm::vec2(0.f));
    addF("albedo", FieldType::Asset, "Override albedo texture path.",
         ReflectValue::makeAsset(""));
    addF("normal", FieldType::Asset, "Override normal texture path.",
         ReflectValue::makeAsset(""));
    addF("metalRough", FieldType::Asset, "Override metallic-roughness texture.",
         ReflectValue::makeAsset(""));
    addF("occlusion", FieldType::Asset, "Override AO texture path.",
         ReflectValue::makeAsset(""));
    addF("emissive", FieldType::Asset, "Override emissive texture path.",
         ReflectValue::makeAsset(""));
    addF("detailNormal", FieldType::Asset,
         "Tiling micro-detail normal map path.", ReflectValue::makeAsset(""));
    auto addFRange = [&](const char *name, const char *desc, float def,
                         double lo, double hi) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = FieldType::Float;
      f.description = desc;
      f.defaultValue = def;
      f.hasMin = true;
      f.min = lo;
      f.hasMax = true;
      f.max = hi;
      d.fields.push_back(std::move(f));
    };
    addFRange("detailTiling", "Detail normal UV tiling scale.", 1.f, 0.01,
              256.0);
    addFRange("detailStrength", "Detail normal blend strength (0 = off).", 0.f,
              0.0, 4.0);
    addFRange("detailFadeDistance",
              "Distance fade for detail normal (0 = no fade).", 0.f, 0.0,
              500.0);
    addFRange("detailNormalAttenuation",
              "Optional distance attenuation of base normal scale when detail is active (0 = off, 1 = 0.44x at distance).",
              0.f, 0.0, 1.0);
    addFRange("detailRoughness",
              "Micro-roughness increase from detail normal slopes (0 = off).",
              0.f, 0.0, 2.0);
    addFRange("detailAlbedo",
              "Subtle micro-albedo variation from broad detail octave (0 = off).",
              0.f, 0.0, 2.0);
    addFRange("sss",
              "Subsurface scattering / warm skin wrap (0 = off, 1 = full).",
              0.f, 0.0, 1.0);
    addF("slots", FieldType::Array,
         "Optional per-submesh MaterialOverride entries (takes precedence by matching slot index).",
         ReflectValue(ReflectArray{}));
    ReflectionRegistry::bindCustomStorage<MaterialOverride>(
        d, materialOverrideToMap, materialOverrideFromMap);
    reg.registerComponent(std::move(d));
  }
  if (!reg.findComponent("Decal")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "Decal";
    d.category = "Rendering";
    d.description = "Projected screen-space decal box (forward HDR blended, zero cost when none exist).";
    d.notifySubsystems = {"render"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    addF("enabled", FieldType::Bool, "Enable decal projection.", true);
    addF("texture", FieldType::Asset, "Albedo RGBA decal texture path.",
         ReflectValue::makeAsset(""));
    addF("normal", FieldType::Asset, "Optional normal map texture path.",
         ReflectValue::makeAsset(""));
    addF("color", FieldType::Color, "Tint color multiplier.",
         ReflectValue::makeColor(glm::vec3(1.f)));
    addF("opacity", FieldType::Float, "Decal opacity (0..1).", 1.f);
    addF("roughness", FieldType::Float, "Decal surface roughness.", 0.7f);
    addF("normalStrength", FieldType::Float, "Normal map strength.", 0.f);
    addF("size", FieldType::Vec3, "Projection box extents [x, y, z] in meters.",
         glm::vec3(1.f));
    addF("fadeDistance", FieldType::Float, "Camera fade-out distance (m, 0 = infinite).", 40.f);
    addF("layer", FieldType::Int, "Sort order (lower draws first).", int64_t(0));
    ReflectionRegistry::bindCustomStorage<Decal>(d, decalToMap, decalFromMap);
    reg.registerComponent(std::move(d));
  }
  if (!reg.findComponent("WaterSurface")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "WaterSurface";
    d.category = "Rendering";
    d.description = "Animated Gerstner water surface with Beer-Lambert depth absorption, refraction, shoreline foam, IBL reflections, CSM shadows, interactive ripples, and Jolt buoyancy.";
    d.notifySubsystems = {"render", "physics"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    auto addFR = [&](const char *name, const char *desc, float def, double lo,
                     double hi, double step = 0.05) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = FieldType::Float;
      f.description = desc;
      f.defaultValue = def;
      f.hasMin = true;
      f.min = lo;
      f.hasMax = true;
      f.max = hi;
      f.step = step;
      d.fields.push_back(std::move(f));
    };
    addF("enabled", FieldType::Bool, "Enable water surface rendering and buoyancy.", true);
    addF("size", FieldType::Vec2, "World X/Z extent in meters.", glm::vec2(40.f, 40.f));
    addFR("waveAmplitude", "Gerstner wave amplitude (m).", 0.14f, 0.0, 4.0, 0.01);
    addFR("waveLength", "Dominant wave length (m).", 6.5f, 0.25, 100.0, 0.25);
    addFR("waveSpeed", "Wave phase speed multiplier.", 1.0f, -10.0, 10.0, 0.05);
    addFR("waveSteepness", "Gerstner wave steepness (0..0.95).", 0.45f, 0.0, 0.95, 0.02);
    addF("windDir", FieldType::Vec2, "Dominant wind direction (XZ).", glm::vec2(0.8f, 0.6f));
    addF("shallowColor", FieldType::Color, "Shallow water scattering color.",
         ReflectValue::makeColor(glm::vec3(0.14f, 0.56f, 0.58f)));
    addF("deepColor", FieldType::Color, "Deep water scattering color.",
         ReflectValue::makeColor(glm::vec3(0.02f, 0.14f, 0.28f)));
    addFR("depthAbsorption", "Beer-Lambert depth extinction factor.", 0.75f, 0.02, 10.0, 0.05);
    addFR("foamDistance", "Shoreline foam depth band (m).", 0.65f, 0.01, 10.0, 0.05);
    addFR("foamStrength", "Shoreline and crest foam intensity.", 0.85f, 0.0, 2.0, 0.05);
    addFR("refractionStrength", "Screen-space refraction distortion strength.", 0.035f, 0.0, 0.25, 0.002);
    addFR("reflectivity", "Fresnel reflection multiplier.", 0.85f, 0.0, 2.0, 0.05);
    addFR("roughness", "Water specular roughness.", 0.06f, 0.02, 1.0, 0.01);
    addFR("buoyancy", "Archimedes buoyancy multiplier (1.0 = half-submerged equilibrium).", 1.0f, 0.0, 10.0, 0.05);
    addFR("drag", "Water linear/angular drag factor.", 2.2f, 0.0, 20.0, 0.1);
    addF("flowDir", FieldType::Vec2, "Current flow direction (XZ).", glm::vec2(0.f, 0.f));
    addFR("flowSpeed", "Current flow speed (m/s).", 0.f, -20.0, 20.0, 0.1);
    addF("ripplesEnabled", FieldType::Bool, "Enable interactive wake/splash ripple simulation.", true);
    addFR("rippleRadius", "Half-extent of interactive ripple grid (m).", 18.f, 2.0, 120.0, 0.5);
    addFR("rippleStrength", "Interactive ripple normal/displacement strength.", 1.0f, 0.0, 4.0, 0.05);
    addFR("dyeDecay", "Exponential decay rate (1/s) for mixed liquid dye.", 0.025f, 0.0, 2.0, 0.005);
    ReflectionRegistry::bindCustomStorage<WaterSurface>(d, waterSurfaceToMap,
                                                        waterSurfaceFromMap);
    reg.registerComponent(std::move(d));
  }
  if (!reg.findComponent("FluidEmitter")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "FluidEmitter";
    d.category = "Physics";
    d.description = "CPU multi-species PBF fluid particle emitter with Jolt collisions, WaterSurface splash/dye mixing, and glossy ellipsoid rendering.";
    d.notifySubsystems = {"render", "physics"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    auto addFR = [&](const char *name, const char *desc, float def, double lo,
                     double hi, double step = 0.05) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = FieldType::Float;
      f.description = desc;
      f.defaultValue = def;
      f.hasMin = true;
      f.min = lo;
      f.hasMax = true;
      f.max = hi;
      f.step = step;
      d.fields.push_back(std::move(f));
    };
    addF("enabled", FieldType::Bool, "Enable fluid emission.", true);
    addFR("rate", "Emission rate (particles/sec or burst count).", 120.f, 0.0, 2000.0, 5.0);
    addFR("speed", "Initial stream speed (m/s).", 4.5f, 0.0, 40.0, 0.1);
    addFR("spread", "Cone half-angle (degrees).", 6.0f, 0.0, 85.0, 0.5);
    addFR("radius", "Nozzle radius (m).", 0.03f, 0.005, 10.0, 0.01);
    addFR("particleRadius", "Particle radius (m).", 0.065f, 0.02, 0.35, 0.005);
    addFR("density", "Rest density kg/m^3 (lighter floats, heavier sinks).", 1000.f, 100.0, 4000.0, 25.0);
    addFR("viscosity", "XSPH viscosity (0 = watery, 1 = thick honey).", 0.08f, 0.0, 1.0, 0.01);
    addF("color", FieldType::Color, "Liquid linear RGB color.",
         ReflectValue::makeColor(glm::vec3(0.25f, 0.72f, 0.95f)));
    addFR("opacity", "Liquid opacity (0..1).", 0.75f, 0.0, 1.0, 0.02);
    addFR("lifetime", "Particle lifetime (seconds).", 6.0f, 0.2, 60.0, 0.2);
    addFR("gravityScale", "Gravity multiplier.", 1.0f, -2.0, 4.0, 0.05);
    addFR("dyeStrength", "WaterSurface dye staining strength (0..2).", 0.65f, 0.0, 2.0, 0.05);
    addFR("splashStrength", "WaterSurface ripple splash impulse (0..2).", 0.65f, 0.0, 2.0, 0.05);
    {
      FieldDesc f;
      f.name = "mode";
      f.label = "mode";
      f.type = FieldType::Enum;
      f.description = "Emission mode (Stream, Spray, Rain, Burst).";
      f.defaultValue = ReflectValue::makeEnum("Stream");
      f.enumValues = {{0, "Stream", "Stream"},
                      {1, "Spray", "Spray"},
                      {2, "Rain", "Rain"},
                      {3, "Burst", "Burst"}};
      d.fields.push_back(std::move(f));
    }
    addF("localOffset", FieldType::Vec3, "Local nozzle offset (m).", glm::vec3(0.f));
    addF("direction", FieldType::Vec3, "Local emission direction.", glm::vec3(0.f, 0.f, 1.f));
    addF("maxParticles", FieldType::Int, "Per-emitter particle cap (10..4096).", int64_t(1500));
    ReflectionRegistry::bindCustomStorage<FluidEmitter>(d, fluidEmitterToMap,
                                                        fluidEmitterFromMap);
    reg.registerComponent(std::move(d));
  }
  if (!reg.findComponent("ParticleEmitter")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "ParticleEmitter";
    d.category = "Rendering";
    d.description = "Realistic HDR particle emitter (fire, smoke, sparks, heat haze distortion, shockwaves, rain, mist, leaves, dust, fireflies) with optional custom flipbook textures and Lua one-shot FX.";
    d.notifySubsystems = {"render"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    auto addE = [&](const char *name, const char *desc, const char *def,
                    std::vector<EnumOption> vals) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = FieldType::Enum;
      f.description = desc;
      f.defaultValue = ReflectValue::makeEnum(def);
      f.enumValues = std::move(vals);
      d.fields.push_back(std::move(f));
    };
    addF("enabled", FieldType::Bool, "Enable emitter.", true);
    addF("playOnAwake", FieldType::Bool, "Start emitting automatically.", true);
    addF("loop", FieldType::Bool, "Loop emission.", true);
    addF("prewarm", FieldType::Bool, "Simulate initial warm-up on start.", false);
    addF("worldSpace", FieldType::Bool, "Simulate in world space.", true);
    addF("duration", FieldType::Float, "Non-looping duration (s).", 5.f);
    addF("maxParticles", FieldType::Int, "Per-emitter particle cap.", int64_t(512));
    addE("shape", "Emitter volume shape.", "Cone",
         {{0, "Point", "Point"}, {1, "Sphere", "Sphere"}, {2, "Box", "Box"},
          {3, "Cone", "Cone"}, {4, "Circle", "Circle"},
          {5, "MeshSurface", "MeshSurface"}});
    addF("shapeSize", FieldType::Vec3, "Shape dimensions (m).", glm::vec3(0.25f));
    addF("localOffset", FieldType::Vec3, "Local offset (m).", glm::vec3(0.f));
    addF("direction", FieldType::Vec3, "Local emission direction.", glm::vec3(0.f, 1.f, 0.f));
    addF("emitFromEdge", FieldType::Bool, "Spawn on shape shell/edge only.", false);
    addF("rate", FieldType::Float, "Continuous emission rate (particles/s).", 40.f);
    addF("burstCount", FieldType::Int, "Particles per burst.", int64_t(0));
    addF("burstInterval", FieldType::Float, "Repeat burst interval (s, 0=once).", 0.f);
    addF("delay", FieldType::Float, "Start delay (s).", 0.f);
    addF("speedMin", FieldType::Float, "Min initial speed (m/s).", 1.f);
    addF("speedMax", FieldType::Float, "Max initial speed (m/s).", 3.f);
    addF("spread", FieldType::Float, "Cone half-angle (degrees).", 18.f);
    addF("gravityScale", FieldType::Float, "Gravity multiplier.", 0.f);
    addF("drag", FieldType::Float, "Linear aerodynamic drag.", 0.5f);
    addF("wind", FieldType::Vec3, "Constant wind velocity (m/s).", glm::vec3(0.f));
    addF("turbulenceStrength", FieldType::Float, "Curl turbulence strength.", 0.5f);
    addF("turbulenceFreq", FieldType::Float, "Curl turbulence frequency.", 0.6f);
    addF("turbulenceSpeed", FieldType::Float, "Curl turbulence animation speed.", 0.8f);
    addF("radialForce", FieldType::Float, "Radial push/pull from origin.", 0.f);
    addF("floorCollision", FieldType::Bool, "Collide against flat floorY.", false);
    addF("floorY", FieldType::Float, "Floor plane Y coordinate.", 0.f);
    addF("bounce", FieldType::Float, "Bounce restitution (0..1).", 0.35f);
    addF("friction", FieldType::Float, "Contact friction (0..1).", 0.3f);
    addF("killOnHit", FieldType::Bool, "Kill particle on collision.", false);
    addF("worldCollision", FieldType::Bool, "Optional Jolt sphere collision.", false);
    addE("blendMode", "Blend mode.", "Alpha",
         {{0, "Alpha", "Alpha"}, {1, "Additive", "Additive"}, {2, "Distort", "Distort"}});
    addE("alignMode", "Quad alignment.", "Billboard",
         {{0, "Billboard", "Billboard"}, {1, "Stretched", "Stretched"},
          {2, "Horizontal", "Horizontal"}});
    addE("proceduralTex", "Built-in procedural shape.", "Smoke",
         {{0, "SoftCircle", "SoftCircle"}, {1, "Smoke", "Smoke"}, {2, "Spark", "Spark"},
          {3, "Ring", "Ring"}, {4, "Flame", "Flame"}, {5, "Drop", "Drop"},
          {6, "HeatNoise", "HeatNoise"},
          {7, "Rain", "Rain"},
          {8, "Snow", "Snow"},
          {9, "Leaf", "Leaf"},
          {10, "Bubble", "Bubble"},
          {11, "Star", "Star"},
          {12, "Confetti", "Confetti"}});
    addF("texture", FieldType::Asset, "Optional custom RGBA texture path.", ReflectValue::makeAsset(""));
    addF("flipbookCols", FieldType::Int, "Flipbook grid columns.", int64_t(1));
    addF("flipbookRows", FieldType::Int, "Flipbook grid rows.", int64_t(1));
    addF("softness", FieldType::Float, "Soft-particle depth fade distance (m).", 0.35f);
    addF("receiveLighting", FieldType::Float, "Sun/hemisphere lighting mix (0..1).", 0.85f);
    addF("stretchFactor", FieldType::Float, "Velocity stretch multiplier.", 0.4f);
    addF("hdrIntensity", FieldType::Float, "HDR emission multiplier (bloom).", 1.f);
    addF("distortionStrength", FieldType::Float, "Screen refraction strength.", 0.015f);
    addF("colorStart", FieldType::Color, "Start color.", ReflectValue::makeColor(glm::vec3(1.f)));
    addF("colorMid", FieldType::Color, "Middle color.", ReflectValue::makeColor(glm::vec3(0.8f)));
    addF("colorEnd", FieldType::Color, "End color.", ReflectValue::makeColor(glm::vec3(0.4f)));
    addF("colorMidTime", FieldType::Float, "Middle color normalized time.", 0.5f);
    addF("alpha", FieldType::Float, "Base opacity (0..1).", 0.85f);
    addF("fadeIn", FieldType::Float, "Fade-in fraction.", 0.12f);
    addF("fadeOut", FieldType::Float, "Fade-out fraction.", 0.35f);
    addF("sizeStart", FieldType::Float, "Start size (m).", 0.3f);
    addF("sizeMid", FieldType::Float, "Middle size (m).", 0.6f);
    addF("sizeEnd", FieldType::Float, "End size (m).", 0.9f);
    addF("sizeMidTime", FieldType::Float, "Middle size normalized time.", 0.5f);
    addF("rotStartMin", FieldType::Float, "Min initial roll (deg).", 0.f);
    addF("rotStartMax", FieldType::Float, "Max initial roll (deg).", 360.f);
    addF("rotSpeedMin", FieldType::Float, "Min roll speed (deg/s).", -25.f);
    addF("rotSpeedMax", FieldType::Float, "Max roll speed (deg/s).", 25.f);
    addF("lifetimeMin", FieldType::Float, "Min lifetime (s).", 1.f);
    addF("lifetimeMax", FieldType::Float, "Max lifetime (s).", 2.f);
    addF("surfaceFilter", FieldType::Int, "MeshSurface filter (0=All, 1=AlphaMask/Leaves, 2=Opaque/Branches).", int64_t(0));
    addF("targetEntity", FieldType::String, "Optional target entity GUID/name for MeshSurface sampling.", std::string(""));
    addF("surfaceOffset", FieldType::Float, "Offset along triangle normal (m).", 0.02f);
    addF("inheritSurfaceNormal", FieldType::Bool, "Bias launch velocity along triangle normal.", false);
    addF("ignitionSpreadSpeed", FieldType::Float, "Progressive ignition spread speed (m/s, 0=immediate).", 0.f);
    addF("ignitionRadius", FieldType::Float, "Starting ignition radius (m).", 0.f);
    ReflectionRegistry::bindCustomStorage<ParticleEmitter>(
        d, particleEmitterToMap, particleEmitterFromMap);
    reg.registerComponent(std::move(d));
  }
  if (!reg.findComponent("Vehicle")) {
    ComponentDesc d;
    d.persistable = true;
    d.name = "Vehicle";
    d.category = "Physics";
    d.description = "Jolt WheeledVehicle physics controller with 4+ wheel suspension, steering, automatic/manual transmission, differentials, anti-roll bars, visual wheel sync, and optional player driving + chase camera.";
    d.notifySubsystems = {"physics"};
    auto addF = [&](const char *name, FieldType t, const char *desc,
                    ReflectValue def) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = t;
      f.description = desc;
      f.defaultValue = std::move(def);
      d.fields.push_back(std::move(f));
    };
    auto addFR = [&](const char *name, const char *desc, float def, double lo,
                     double hi, double step = 0.1) {
      FieldDesc f;
      f.name = name;
      f.label = name;
      f.type = FieldType::Float;
      f.description = desc;
      f.defaultValue = def;
      f.hasMin = true;
      f.min = lo;
      f.hasMax = true;
      f.max = hi;
      f.step = step;
      d.fields.push_back(std::move(f));
    };
    addF("enabled", FieldType::Bool, "Enable vehicle simulation.", true);
    addF("chassisSize", FieldType::Vec3, "Chassis box extents [x, y, z] in meters.",
         glm::vec3(1.8f, 0.7f, 4.2f));
    addF("chassisOffset", FieldType::Vec3, "Chassis box center offset (m).",
         glm::vec3(0.f, 0.65f, 0.f));
    addF("centerOfMassOffset", FieldType::Vec3,
         "Center of mass offset from chassis center (negative Y improves stability).",
         glm::vec3(0.f, -0.32f, 0.f));
    addFR("mass", "Vehicle chassis mass (kg).", 1200.f, 1.0, 100000.0, 5.0);
    addF("forward", FieldType::Vec3, "Local forward axis (+Z default).",
         glm::vec3(0.f, 0.f, 1.f));
    addFR("maxPitchRollAngle",
          "Pitch/roll stabilization cone angle (deg; 180 = off, 10..25 = self-balancing bike/gyroscooter).",
          72.f, 2.0, 180.0, 1.0);
    addFR("maxTorque", "Peak engine/motor torque (N*m).", 450.f, 1.0, 20000.0, 10.0);
    addFR("minRpm", "Idle RPM.", 1000.f, 100.0, 5000.0, 50.0);
    addFR("maxRpm", "Redline RPM.", 6500.f, 500.0, 25000.0, 100.0);
    addFR("shiftUpRpm", "Automatic shift-up RPM.", 5200.f, 300.0, 24000.0, 100.0);
    addFR("shiftDownRpm", "Automatic shift-down RPM.", 2200.f, 100.0, 20000.0, 100.0);
    addFR("differentialRatio", "Final drive ratio.", 3.42f, 0.1, 25.0, 0.05);
    addF("gearRatios", FieldType::Array, "Forward gear ratios array.",
         ReflectValue(ReflectArray{2.66, 1.78, 1.3, 1.0, 0.74}));
    addF("reverseGearRatios", FieldType::Array, "Reverse gear ratios array (negative).",
         ReflectValue(ReflectArray{-2.9}));
    addF("automaticTransmission", FieldType::Bool,
         "Automatic gear shifting (false = manual via Lua).", true);
    addFR("maxBrakeTorque", "Foot brake torque per wheel (N*m).", 2200.f, 0.0,
          50000.0, 50.0);
    addFR("maxHandBrakeTorque", "Handbrake torque per marked wheel (N*m).", 4500.f,
          0.0, 50000.0, 50.0);
    addFR("antiRollStiffness", "Anti-roll bar stiffness for opposite-side axle pairs (N/m).",
          1500.f, 0.0, 50000.0, 50.0);
    addFR("steeringSpeed", "Steering input smoothing rate (1/s).", 4.5f, 0.5, 40.0,
          0.2);
    addFR("steeringHighSpeedFactor",
          "Steering angle fraction retained at high speed.", 0.35f, 0.05, 1.0, 0.02);
    addFR("yawTorque",
          "Optional direct yaw torque (N*m; 0 = wheel steering only, >0 enables in-place turn like gyroscooter).",
          0.f, 0.0, 50000.0, 10.0);
    addFR("linearDamping", "Aerodynamic linear damping.", 0.04f, 0.0, 10.0, 0.01);
    addFR("angularDamping", "Chassis angular damping.", 0.08f, 0.0, 10.0, 0.01);
    addF("playerControlled", FieldType::Bool,
         "Drive directly with WASD and Space (handbrake).", false);
    addF("autoCamera", FieldType::Bool,
         "Enable automatic chase camera while playerControlled is true.", false);
    addFR("cameraDistance", "Chase camera follow distance (m).", 6.0f, 0.5, 50.0, 0.2);
    addFR("cameraHeight", "Chase camera height offset (m).", 2.0f, 0.1, 25.0, 0.1);
    {
      Vehicle defVeh{};
      ReflectArray defWheels;
      for (const auto &w : defVeh.wheels)
        defWheels.push_back(ReflectValue::makeStruct(vehicleWheelToMap(w)));
      addF("wheels", FieldType::Array,
           "Wheel definitions (position, radius, width, suspension, steer, driven, handBrake, grip, visualEntity).",
           ReflectValue(std::move(defWheels)));
    }
    ReflectionRegistry::bindCustomStorage<Vehicle>(d, vehicleToMap, vehicleFromMap);
    // Mark physics rebuild when modified in Play Mode via MCP.
    auto prevSet = std::move(d.set);
    d.set = [prevSet = std::move(prevSet)](
                ComponentTarget &t, const ReflectMap &props,
                std::vector<std::string> &notify, ReflectError &err) -> bool {
      if (!prevSet(t, props, notify, err))
        return false;
      if (t.registry && t.entity != entt::null && t.registry->valid(t.entity))
        ensureMotion(*t.registry, t.entity).rebuild = true;
      return true;
    };
    reg.registerComponent(std::move(d));
  }
}
entt::entity spawnObject(entt::registry &reg, const Object &o) {
  registerEngineExtensionComponents();
  auto e = reg.create();
  reg.emplace<Identity>(e, Identity{o.name, o.tag, o.guid, o.enabled});
  reg.emplace<Transform>(e, Transform{o.pos, o.angles, o.scale, o.spin});
  if (!o.animation.current.clip.empty()) {
    auto &anim = reg.emplace<Animator>(e, o.animation);
    anim.current.time = 0;
    anim.paused = false;
  }
  if (!o.animConfig.isDefault()) {
    reg.emplace<AnimationConfig>(e, o.animConfig);
    if (!o.animConfig.attachTargetGuid.empty() &&
        !o.animConfig.attachSocketName.empty()) {
      reg.emplace<SocketAttachment>(
          e, SocketAttachment{entt::null, o.animConfig.attachTargetGuid,
                              o.animConfig.attachSocketName});
    }
  }
  if (!o.source.empty() || !o.meshes.empty())
    reg.emplace<AssetRef>(e, AssetRef{o.source, o.meshes});
  if (o.light)
    reg.emplace<Light>(e, Light{o.color, o.power, o.radius, o.lightType,
                                o.innerCone, o.outerCone, o.castShadows});
  if (o.body != Body::None)
    reg.emplace<PhysicsBody>(
        e, PhysicsBody{o.body, o.size, o.offset, o.mass, o.trigger, o.collider,
                       o.compoundShapes});
  if (o.body == Body::Character)
    reg.emplace<Character>(
        e, Character{o.speed, o.jump, o.height, o.width, o.follow});
  if (!o.script.empty() || !o.parameters.empty())
    reg.emplace<Script>(e, Script{o.script, o.parameters});
  if (!o.extensions.empty()) {
    auto &registry = ReflectionRegistry::instance();
    for (const auto &[name, val] : o.extensions) {
      if (const auto *desc = registry.findComponent(name); desc && desc->onSpawn)
        desc->onSpawn(val, reg, e);
    }
  }
  return e;
}
Object exportObject(const entt::registry &reg, entt::entity e) {
  Object o;
  if (auto *anim = reg.try_get<Animator>(e)) o.animation = *anim;
  if (auto *ac = reg.try_get<AnimationConfig>(e)) o.animConfig = *ac;
  if (auto *id = reg.try_get<Identity>(e)) {
    o.name = id->name;
    o.tag = id->tag;
    o.guid = id->guid;
    o.enabled = id->enabled;
  }
  if (auto *tr = reg.try_get<Transform>(e)) {
    o.pos = tr->position;
    o.angles = tr->angles;
    o.scale = tr->scale;
    o.spin = tr->spin;
  }
  if (auto *asset = reg.try_get<AssetRef>(e)) {
    o.source = asset->source;
    o.meshes = asset->meshes;
  }
  if (auto *light = reg.try_get<Light>(e)) {
    o.light = true;
    o.color = light->color;
    o.power = light->power;
    o.radius = light->radius;
    o.lightType = light->type;
    o.innerCone = light->innerCone;
    o.outerCone = light->outerCone;
    o.castShadows = light->castShadows;
  }
  if (auto *body = reg.try_get<PhysicsBody>(e)) {
    o.body = body->type;
    o.size = body->size;
    o.offset = body->offset;
    o.mass = body->mass;
    o.trigger = body->trigger;
    o.collider = body->collider;
    o.compoundShapes = body->compoundShapes;
  }
  if (auto *ch = reg.try_get<Character>(e)) {
    o.speed = ch->speed;
    o.jump = ch->jump;
    o.height = ch->height;
    o.width = ch->width;
    o.follow = ch->follow;
  }
  if (auto *sc = reg.try_get<Script>(e)) {
    o.script = sc->path;
    o.parameters = sc->parameters;
  }
  for (const auto *desc : ReflectionRegistry::instance().components()) {
    if (!desc->onExport)
      continue;
    ReflectValue out;
    if (desc->onExport(reg, e, out))
      o.extensions[desc->name] = std::move(out);
  }
  return o;
}
void populateScene(Scene &scene, const std::vector<Object> &objects) {
  scene.entities.clear();
  for (auto &o : objects)
    spawnObject(scene.entities, o);
}
std::vector<Object> exportScene(const Scene &scene) {
  std::vector<Object> out;
  auto view = scene.entities.view<Identity>();
  out.reserve(view.size());
  for (auto e : view)
    if (!scene.entities.all_of<PendingDestroy>(e))
      out.push_back(exportObject(scene.entities, e));
  return out;
}
namespace {
struct ActiveViewInfo {
  entt::entity player = entt::null;
  bool cameraOverride = false;
};
} // namespace
void submitWorld(Engine &engine, const Scene &scene, Lighting &lighting,
                 std::vector<Draw> &draws) {
  registerEngineExtensionComponents();
  lighting.points.clear();
  draws.clear();
  static std::vector<DecalDraw> decalList;
  decalList.clear();
  static std::vector<WaterDraw> waterList;
  waterList.clear();
  const auto *waterState = scene.entities.ctx().find<WaterSimState>();
  static const auto kEditStart = std::chrono::steady_clock::now();
  const double fallbackTime =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - kEditStart)
          .count();
  const double wTime = waterState ? waterState->simTime : fallbackTime;
  const auto *viewInfo = scene.entities.ctx().find<ActiveViewInfo>();
  auto view = scene.entities.view<Identity, Transform>();
  for (auto e : view) {
    if (scene.entities.all_of<PendingDestroy>(e))
      continue;
    auto &id = view.get<Identity>(e);
    if (!id.enabled)
      continue;
    auto *ch = scene.entities.try_get<Character>(e);
    bool hideFirstPersonMesh =
        ch && ch->follow == 0 && viewInfo && e == viewInfo->player &&
        !viewInfo->cameraOverride;
    auto &tr = view.get<Transform>(e);
    const auto *pose = scene.entities.try_get<RenderMotion>(e);
    const auto &position = pose ? pose->position : tr.position;
    const auto rot = pose ? pose->rotation : glm::quat(glm::radians(tr.angles));
    if (auto *light = scene.entities.try_get<Light>(e);
        light && lighting.points.size() < 128) {
      glm::vec3 dir = rot * glm::vec3(0.f, 0.f, -1.f);
      float innerC = std::cos(glm::radians(std::clamp(light->innerCone, 1.f, 89.f)));
      float outerC = std::cos(glm::radians(std::clamp(
          std::max(light->outerCone, light->innerCone + 0.5f), 1.5f, 89.5f)));
      lighting.points.push_back({position, light->color * light->power,
                                 light->radius, light->type, dir, innerC,
                                 outerC, light->castShadows});
    }
    if (auto *dec = scene.entities.try_get<Decal>(e); dec && dec->enabled) {
      hydrateDecalTextures(*const_cast<Decal *>(dec));
      decalList.push_back({position, rot,
                           dec->size * tr.scale, dec->color, dec->opacity,
                           dec->roughness, dec->normalStrength,
                           dec->fadeDistance, dec->layer, dec->albedoTex,
                           dec->normalTex});
    }
    if (auto *ws = scene.entities.try_get<WaterSurface>(e); ws && ws->enabled) {
      WaterSurface eff = *ws;
      eff.size *= glm::vec2(tr.scale.x, tr.scale.z);
      WaterDraw wd{};
      wd.id = uint64_t(entt::to_integral(e)) + 0x517cc1b727220a95ULL;
      wd.position = position;
      wd.surface = eff;
      wd.time = wTime;
      if (waterState && eff.ripplesEnabled) {
        auto rit = waterState->ripples.find(e);
        if (rit != waterState->ripples.end()) {
          wd.rippleHeights = rit->second.data();
          wd.rippleRes = rit->second.resolution();
          wd.rippleVersion = rit->second.version();
          wd.rippleActive = rit->second.active();
          wd.rippleCenter = rit->second.center();
          wd.rippleWorldSize = rit->second.worldSize();
        }
      }
      if (waterState) {
        auto dit = waterState->dyes.find(e);
        if (dit != waterState->dyes.end() && dit->second.active()) {
          wd.dyeRgba = dit->second.data();
          wd.dyeRes = dit->second.resolution();
          wd.dyeVersion = dit->second.version();
          wd.dyeActive = true;
          wd.dyeCenter = dit->second.center();
          wd.dyeWorldSize = dit->second.worldSize();
        }
      }
      waterList.push_back(wd);
    }
    if (auto *asset = scene.entities.try_get<AssetRef>(e);
        asset && !hideFirstPersonMesh) {
      auto *anim = scene.entities.try_get<Animator>(e);
      auto *rt = scene.entities.try_get<AnimationRuntime>(e);
      auto *ov = scene.entities.try_get<MaterialOverride>(e);
      auto *ds = scene.entities.try_get<DeformState>(e);
      const ProceduralDeform *deformPtr =
          (ds && ds->deform.isActive()) ? &ds->deform : nullptr;
      if (ov && ov->enabled)
        hydrateOverrideTextures(*const_cast<MaterialOverride *>(ov));
      for (size_t mi = 0; mi < asset->meshes.size(); ++mi) {
        auto mesh = asset->meshes[mi];
        const Skin *palSkin = nullptr;
        std::span<const glm::mat4> palette{};
        if (rt)
          palette = rt->paletteForMesh(mesh, &palSkin);
        const MaterialOverride *matOv = ov ? ov->forSlot(int(mi)) : nullptr;
        draws.push_back({mesh, position, rot, tr.scale, {}, false, anim,
                         palette, palSkin, matOv, deformPtr});
      }
    }
  }
  engine.setDecals(decalList);
  engine.setWaters(waterList);
  if (auto *fluidState = scene.entities.ctx().find<FluidSimState>();
      fluidState && fluidState->system.activeCount() > 0) {
    glm::dvec3 camPos{};
    if (const auto *camPtr = scene.entities.ctx().find<Camera>())
      camPos = camPtr->position;
    engine.setFluids(fluidState->system.buildInstances(camPos));
  } else {
    engine.setFluids({});
  }
  if (auto *pState = scene.entities.ctx().find<ParticleSimState>();
      pState && pState->system.activeCount() > 0) {
    glm::dvec3 camPos{};
    if (const auto *camPtr = scene.entities.ctx().find<Camera>())
      camPos = camPtr->position;
    auto built = pState->system.buildInstances(camPos);
    pState->resolvedTextures.clear();
    pState->resolvedTextures.reserve(built.texturePaths.size());
    for (const auto &path : built.texturePaths) {
      auto it = pState->textureCache.find(path);
      if (it == pState->textureCache.end()) {
        Texture loaded;
        try {
          fs::path fp = fs::u8path(path);
          std::error_code ec;
          if (!path.empty() && fs::is_regular_file(fp, ec))
            loaded = loadTexture(fp);
        } catch (...) {
          loaded.reset();
        }
        it = pState->textureCache.emplace(path, std::move(loaded)).first;
      }
      pState->resolvedTextures.push_back(it->second);
    }
    engine.setParticles(built.instances, pState->resolvedTextures);
  } else {
    engine.setParticles({});
  }
  engine.setLighting(lighting);
}
void submitWorld(Engine &engine, const std::vector<Object> &objects,
                 Lighting &lighting, std::vector<Draw> &draws) {
  registerEngineExtensionComponents();
  lighting.points.clear();
  draws.clear();
  static std::vector<MaterialOverride> editOverrides, prevEditOverrides;
  prevEditOverrides.swap(editOverrides);
  editOverrides.clear();
  editOverrides.reserve(objects.size());
  static std::vector<DecalDraw> decalList, prevDecalList;
  prevDecalList.swap(decalList);
  decalList.clear();
  static std::vector<WaterDraw> waterList;
  waterList.clear();
  static const auto kEditWaterStart = std::chrono::steady_clock::now();
  const double editWaterTime =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - kEditWaterStart)
          .count();
  for (auto &o : objects)
    if (o.enabled) {
      if (o.light && lighting.points.size() < 128) {
        glm::quat rot(glm::radians(o.angles));
        glm::vec3 dir = rot * glm::vec3(0.f, 0.f, -1.f);
        float innerC = std::cos(glm::radians(std::clamp(o.innerCone, 1.f, 89.f)));
        float outerC = std::cos(glm::radians(std::clamp(
            std::max(o.outerCone, o.innerCone + 0.5f), 1.5f, 89.5f)));
        lighting.points.push_back({o.pos, o.color * o.power, o.radius,
                                   o.lightType, dir, innerC, outerC,
                                   o.castShadows});
      }
      Decal dec{};
      if (readDecal(o, dec) && dec.enabled) {
        hydrateDecalTextures(dec);
        decalList.push_back({o.pos, glm::quat(glm::radians(o.angles)),
                             dec.size * o.scale, dec.color, dec.opacity,
                             dec.roughness, dec.normalStrength,
                             dec.fadeDistance, dec.layer, dec.albedoTex,
                             dec.normalTex});
      }
      WaterSurface ws{};
      if (readWaterSurface(o, ws) && ws.enabled) {
        ws.size *= glm::vec2(o.scale.x, o.scale.z);
        WaterDraw wd{};
        wd.id = std::hash<std::string>{}(o.guid) | 1ULL;
        wd.position = o.pos;
        wd.surface = ws;
        wd.time = editWaterTime;
        waterList.push_back(wd);
      }
      const MaterialOverride *ovPtr = nullptr;
      MaterialOverride parsed{};
      if (readMaterialOverride(o, parsed) && parsed.enabled &&
          parsed.hasAnyOverride()) {
        hydrateOverrideTextures(parsed);
        editOverrides.push_back(std::move(parsed));
        ovPtr = &editOverrides.back();
      }
      for (size_t mi = 0; mi < o.meshes.size(); ++mi) {
        const MaterialOverride *matOv =
            ovPtr ? ovPtr->forSlot(int(mi)) : nullptr;
        draws.push_back({o.meshes[mi], o.pos, glm::quat(glm::radians(o.angles)),
                         o.scale, {}, false, &o.animation, {}, nullptr, matOv});
      }
    }
  prevEditOverrides.clear();
  prevDecalList.clear();
  engine.setDecals(decalList);
  engine.setWaters(waterList);
  engine.setFluids({});
  engine.setParticles({});
  engine.setLighting(lighting);
}
struct AsyncSceneJob {
  std::atomic<bool> cancelled{false};
  std::atomic<bool> finished{false};
  std::atomic<float> progress{0.f};
  std::mutex mtx;
  std::string status;
  std::string error;
  fs::path resolved;
  Project project;
  std::vector<std::pair<size_t, std::vector<MeshData>>> decoded;
  size_t uploadCursor = 0;
  std::vector<Mesh> uploadedMeshes;
  std::function<void(Mesh)> releaseMesh;
  std::future<void> worker;

  ~AsyncSceneJob() {
    cancelled = true;
    if (worker.valid())
      worker.wait();
    if (releaseMesh) {
      for (auto mesh : uploadedMeshes)
        releaseMesh(mesh);
    }
    uploadedMeshes.clear();
  }
};
struct Game::Impl {
  Scene world;
  Camera view;
  SharedState shared;
  AudioEngine audio;
  Physics physics;
  Scripts scripts;
  WorldRuntime runtime;
  std::unique_ptr<AsyncSceneJob> asyncJob;
  float accumulated = 0, yaw = 0, pitch = 0, shakeClock = 0;
  bool pendingJump = false;
  entt::entity player = entt::null;
  SkinResolver skinResolver;
  std::unordered_map<Mesh, std::shared_ptr<const Skin>> registeredSkins;
  std::vector<entt::entity> dirtyAssetQueue;
  std::unordered_set<entt::entity> dirtyAssetSet;
  ProbeVolumeData probeData;
  ProbeVolumeStats probeStats;

  void onAssetChanged(entt::registry &, entt::entity e) {
    if (dirtyAssetSet.insert(e).second)
      dirtyAssetQueue.push_back(e);
  }
  void onAssetDestroyed(entt::registry &reg, entt::entity e) {
    dirtyAssetSet.erase(e);
    if (reg.valid(e) && reg.all_of<AnimationRuntime>(e))
      (void)reg.remove<AnimationRuntime>(e);
  }
  std::shared_ptr<const Skin> resolveMeshSkin(Mesh mesh) const {
    if (auto it = registeredSkins.find(mesh); it != registeredSkins.end())
      return it->second;
    if (skinResolver)
      return skinResolver(mesh);
    return {};
  }
  void resolveEntitySkins(entt::entity e) {
    auto &reg = world.entities;
    if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
      return;
    auto *asset = reg.try_get<AssetRef>(e);
    if (!asset) {
      if (auto *rt = reg.try_get<AnimationRuntime>(e); rt && rt->managedByResolver)
        (void)reg.remove<AnimationRuntime>(e);
      return;
    }
    std::vector<std::pair<uint64_t, std::shared_ptr<const Skin>>> bindings;
    for (auto mesh : asset->meshes) {
      if (auto sk = resolveMeshSkin(mesh))
        bindings.emplace_back(mesh, std::move(sk));
    }
    if (bindings.empty()) {
      if (auto *rt = reg.try_get<AnimationRuntime>(e); rt && rt->managedByResolver)
        (void)reg.remove<AnimationRuntime>(e);
      return;
    }
    auto &rt = reg.get_or_emplace<AnimationRuntime>(e);
    rt.managedByResolver = true;
    rt.setSkins(bindings);
    reg.get_or_emplace<Animator>(e);
    if (auto *cfg = reg.try_get<AnimationConfig>(e)) {
      if (!cfg->boneMapping.hasAny() && rt.skin && rt.skin->rig)
        cfg->boneMapping.autoMap(*rt.skin->rig, false);
    }
  }
  void flushDirtyAssets() {
    if (dirtyAssetQueue.empty())
      return;
    std::vector<entt::entity> batch;
    batch.swap(dirtyAssetQueue);
    dirtyAssetSet.clear();
    for (auto e : batch)
      resolveEntitySkins(e);
  }
  void queueAllAssetEntities() {
    for (auto e : world.entities.view<AssetRef>())
      onAssetChanged(world.entities, e);
  }
  void syncActivePlayer() {
    if (!shared.playerChanged)
      return;
    shared.playerChanged = false;
    entt::entity next = shared.activePlayer;
    if (next != entt::null &&
        (!world.entities.valid(next) || world.entities.all_of<PendingDestroy>(next) ||
         !world.entities.all_of<Character>(next)))
      next = entt::null;
    player = next;
    shared.activePlayer = next;
    if (player != entt::null) {
      auto &tr = world.entities.get<Transform>(player);
      yaw = tr.angles.y;
      shared.camera.viewYaw = yaw;
      shared.camera.syncRotation();
    }
  }

  static Scene buildScene(const std::vector<Object> &data) {
    Scene s;
    populateScene(s, data);
    return s;
  }
  static SharedState initShared(Logger log, fs::path storage,
                                fs::path projectRoot, StoryMap initialStory,
                                const Camera &c, bool allowUnsafeLua) {
    SharedState sh;
    static std::atomic<uint64_t> nextSessionId{1};
    sh.sessionId = nextSessionId.fetch_add(1, std::memory_order_relaxed);
    sh.allowUnsafeLua = allowUnsafeLua;
    sh.log = std::move(log);
    sh.storage = std::move(storage);
    sh.projectRoot = std::move(projectRoot);
    sh.story = std::move(initialStory);
    sh.camera.baseFov = c.verticalFov;
    sh.camera.baseNearPlane = c.nearPlane;
    sh.camera.viewPosition = c.position;
    sh.camera.viewRotation = c.rotation;
    return sh;
  }
  static SharedState &linkAudio(SharedState &sh, AudioEngine &a) {
    sh.audio = &a;
    return sh;
  }
  Impl(std::vector<Object> data, Camera c, Logger log, fs::path storage,
       bool hotReload, fs::path projectRoot, StoryMap initialStory,
       bool allowUnsafeLua)
      : world(buildScene(data)), view(c),
        shared(initShared(log, storage, std::move(projectRoot),
                          std::move(initialStory), c, allowUnsafeLua)),
        audio(log), physics(world),
        scripts(world, log, physics, std::move(storage),
                linkAudio(shared, audio), hotReload),
        runtime(world, shared, scripts, physics, std::move(data), [this] { reap(); }) {
    auto chView = world.entities.view<Identity, Transform, Character>();
    entt::entity bestChar = entt::null;
    bool bestIsFps = false;
    for (auto e : chView) {
      if (!chView.get<Identity>(e).enabled)
        continue;
      bool isFps = (chView.get<Character>(e).follow == 0);
      if (bestChar == entt::null || (isFps && !bestIsFps) ||
          (isFps == bestIsFps && entt::to_integral(e) < entt::to_integral(bestChar))) {
        bestChar = e;
        bestIsFps = isFps;
      }
    }
    // Lua start() has already run. An explicit nil requests a script-driven controller.
    if (bestChar != entt::null && !shared.playerChanged) {
      player = bestChar;
      shared.activePlayer = bestChar;
    }
    // Subscribe to ECS AssetRef lifecycle events for automatic skeleton binding & cleanup.
    world.entities.on_construct<AssetRef>().connect<&Impl::onAssetChanged>(this);
    world.entities.on_update<AssetRef>().connect<&Impl::onAssetChanged>(this);
    world.entities.on_destroy<AssetRef>().connect<&Impl::onAssetDestroyed>(this);
    queueAllAssetEntities();
    shared.onEntitySpawned = [this](entt::entity spawned) {
      resolveEntitySkins(spawned);
    };
    shared.onTriggerAutosave = [this]() { return triggerAutosave(); };
    auto f = c.rotation * glm::vec3(0, 0, -1);
    yaw = glm::degrees(atan2(-f.x, -f.z));
    pitch = glm::degrees(asin(std::clamp(f.y, -1.f, 1.f)));
    shared.camera.viewYaw = yaw;
    shared.camera.viewPitch = pitch;
    syncActivePlayer();
    world.entities.ctx().insert_or_assign<ActiveViewInfo>(
        ActiveViewInfo{player, shared.camera.overrideActive});
    shared.camera.viewRoll = 0.f;
    shared.camera.viewPosition = view.position;
    shared.camera.syncRotation();
  }
  ~Impl() {
    if (shared.mutableEngine) {
      for (const auto &rt : shared.camera.ownedTargets)
        shared.mutableEngine->destroyRenderTarget(rt.id);
    }
    shared.camera.ownedTargets.clear();
    shared.camera.targetUiTex.clear();
    shared.camera.pendingTargetRenders.clear();
    shared.onEntitySpawned = {};
    shared.onTriggerAutosave = {};
    shared.onApplyFullEnv = {};
    shared.engine = nullptr;
    shared.mutableEngine = nullptr;
    world.entities.on_construct<AssetRef>().disconnect(this);
    world.entities.on_update<AssetRef>().disconnect(this);
    world.entities.on_destroy<AssetRef>().disconnect(this);
    asyncJob.reset();
    shared.audio = nullptr;
  }
  void reap() {
    std::vector<entt::entity> dead;
    for (auto e : world.entities.view<PendingDestroy>())
      dead.push_back(e);
    for (auto e : dead) {
      scripts.detach(e);
      physics.remove(e);
      if (e == player) {
        player = entt::null;
        shared.activePlayer = entt::null;
      }
      dirtyAssetSet.erase(e);
      world.entities.destroy(e);
    }
  }
  void handleChoiceInput(const Actions &a) {
    auto &ch = shared.hud.choice;
    if (!ch.active || ch.options.empty())
      return;
    const int n = int(ch.options.size());
    for (int i = 0; i < n && i < 9; ++i) {
      int bit = keyBit(std::to_string(i + 1));
      if (bit >= 0 && (a.keysPressed & (uint64_t(1) << bit))) {
        selectChoice(i + 1);
        return;
      }
    }
    int upBit = keyBit("up");
    int downBit = keyBit("down");
    int enterBit = keyBit("enter");
    if (upBit >= 0 && (a.keysPressed & (uint64_t(1) << upBit)))
      ch.highlighted = (ch.highlighted + n - 1) % n;
    if (downBit >= 0 && (a.keysPressed & (uint64_t(1) << downBit)))
      ch.highlighted = (ch.highlighted + 1) % n;
    if (enterBit >= 0 && (a.keysPressed & (uint64_t(1) << enterBit)))
      selectChoice(ch.highlighted + 1);
  }
  void selectChoice(int indexOneBased) {
    auto &ch = shared.hud.choice;
    if (!ch.active || indexOneBased < 1 ||
        indexOneBased > int(ch.options.size()))
      return;
    std::string label = ch.options[size_t(indexOneBased - 1)];
    entt::entity owner = shared.choiceOwner;
    ch = {};
    shared.choiceOwner = entt::null;
    shared.choiceQueue.push_back({owner, indexOneBased, std::move(label)});
  }
  void stepProceduralDeforms(float stepDt) {
    auto &reg = world.entities;
    auto view = reg.view<Identity, DeformState>(entt::exclude<PendingDestroy>);
    for (auto e : view) {
      if (!view.get<Identity>(e).enabled)
        continue;
      view.get<DeformState>(e).step(stepDt);
    }
  }
  void stepAnimationsAndRootMotion(float stepDt) {
    auto &reg = world.entities;
    auto view = reg.view<Identity, Transform, Animator>(entt::exclude<PendingDestroy>);
    for (auto e : view) {
      if (!view.get<Identity>(e).enabled)
        continue;
      auto *rt = reg.try_get<AnimationRuntime>(e);
      if (physics.hasRagdoll(e)) continue;
      if (!rt || !rt->skin || !rt->skin->rig) {
        view.get<Animator>(e).advance(stepDt);
        continue;
      }
      auto &anim = view.get<Animator>(e);
      auto &tr = view.get<Transform>(e);
      auto *cfg = reg.try_get<AnimationConfig>(e);
      static const AnimationConfig kEmptyCfg{};
      const AnimationConfig &ac = cfg ? *cfg : kEmptyCfg;

      RootMotionDelta d = AnimationSystem::updatePoseAndRootMotion(
          anim, *rt, ac.rootMotion, ac.events, stepDt, tr.scale.y, true);

      // Dispatch any animation events triggered during this fixed step.
      for (const auto &ev : rt->eventState.fired)
        scripts.dispatchAnimationEvent(e, ev);

      if (ac.rootMotion.enabled && d.valid) {
        glm::quat entityRot(glm::radians(tr.angles));
        glm::vec3 worldDelta = entityRot * d.translation;
        auto *pb = reg.try_get<PhysicsBody>(e);
        const bool isCharacter = pb && pb->type == Body::Character;
        if (ac.rootMotion.mode == RootMotionMode::ApplyToCharacter ||
            (ac.rootMotion.mode == RootMotionMode::ApplyToTransform && isCharacter)) {
          if (isCharacter) {
            auto &m = ensureMotion(reg, e);
            m.rootMotionDeltaWorld += worldDelta;
            m.hasRootMotion = true;
            if (ac.rootMotion.extractRotation) {
              m.rootMotionYawDelta += d.yawDegrees;
              m.hasRootYaw = true;
            }
          } else {
            tr.position += glm::dvec3(worldDelta);
            if (ac.rootMotion.extractRotation)
              tr.angles.y += d.yawDegrees;
          }
        } else if (ac.rootMotion.mode == RootMotionMode::ApplyToTransform) {
          tr.position += glm::dvec3(worldDelta);
          if (ac.rootMotion.extractRotation)
            tr.angles.y += d.yawDegrees;
        }
      }
    }
  }
  void snapshotMotion() {
    auto &reg = world.entities;
    auto bodies = reg.view<PhysicsBody, Transform, Identity>(entt::exclude<PendingDestroy>);
    for (auto e : bodies) {
      if (physics.hasRagdoll(e)) continue;
      auto type = bodies.get<PhysicsBody>(e).type;
      if ((type != Body::Character && type != Body::Dynamic) ||
          !bodies.get<Identity>(e).enabled)
        continue;
      auto &pose = reg.get_or_emplace<RenderMotion>(e);
      const auto &tr = bodies.get<Transform>(e);
      pose.previous = tr.position;
      pose.previousRotation = glm::quat(glm::radians(tr.angles));
    }
    auto vehicles = reg.view<Vehicle, Transform, Identity>(entt::exclude<PendingDestroy>);
    for (auto e : vehicles) {
      if (!vehicles.get<Identity>(e).enabled || !vehicles.get<Vehicle>(e).enabled)
        continue;
      auto &pose = reg.get_or_emplace<RenderMotion>(e);
      const auto &tr = vehicles.get<Transform>(e);
      pose.previous = tr.position;
      pose.previousRotation = glm::quat(glm::radians(tr.angles));
    }
    if (const auto *vs = reg.ctx().find<VehicleSimState>()) {
      for (auto e : vs->syncedVisuals) {
        if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
          continue;
        auto *tr = reg.try_get<Transform>(e);
        if (!tr)
          continue;
        auto &pose = reg.get_or_emplace<RenderMotion>(e);
        pose.previous = tr->position;
        pose.previousRotation = glm::quat(glm::radians(tr->angles));
      }
    }
  }
  void presentMotion(float alpha) {
    auto &reg = world.entities;
    const auto *vs = reg.ctx().find<VehicleSimState>();
    auto poses = reg.view<RenderMotion, Transform>();
    for (auto e : poses) {
      auto &pose = poses.get<RenderMotion>(e);
      const auto &tr = poses.get<Transform>(e);
      auto *pb = reg.try_get<PhysicsBody>(e);
      auto *veh = reg.try_get<Vehicle>(e);
      auto *m = reg.try_get<Motion>(e);
      const bool isPhys = pb && (pb->type == Body::Character || pb->type == Body::Dynamic);
      const bool isVeh = veh && veh->enabled;
      const bool isWheelVis = vs && vs->syncedVisuals.contains(e);
      if ((!isPhys && !isVeh && !isWheelVis) ||
          (m && (m->teleport || m->rebuild))) {
        reg.remove<RenderMotion>(e);
        continue;
      }
      pose.position = glm::mix(pose.previous, tr.position, double(alpha));
      pose.rotation = glm::slerp(pose.previousRotation,
                                glm::quat(glm::radians(tr.angles)), alpha);
    }
  }
  void finalizeAnimationsAndIK(float simDt, float alpha) {
    auto &reg = world.entities;
    auto resolver = [&](const IKConstraintDesc &desc, glm::dvec3 &outPos,
                        glm::quat &outRot) -> bool {
      entt::entity target = entt::null;
      if (desc.hasTargetEntityRaw) {
        auto cand = static_cast<entt::entity>(desc.targetEntityRaw);
        if (reg.valid(cand) && !reg.all_of<PendingDestroy>(cand))
          target = cand;
      } else if (!desc.targetEntityGuid.empty()) {
        auto idView = reg.view<Identity>();
        for (auto e : idView)
          if (!reg.all_of<PendingDestroy>(e) &&
              idView.get<Identity>(e).guid == desc.targetEntityGuid) {
            target = e;
            break;
          }
      }
      if (target == entt::null)
        return false;
      auto *ttr = reg.try_get<Transform>(target);
      if (!ttr)
        return false;
      auto *pose = reg.try_get<RenderMotion>(target);
      outPos = pose ? pose->position : ttr->position;
      outRot = pose ? pose->rotation : glm::quat(glm::radians(ttr->angles));
      return true;
    };

    auto view = reg.view<Identity, Transform, AnimationRuntime>(entt::exclude<PendingDestroy>);
    for (auto e : view) {
      if (!view.get<Identity>(e).enabled)
        continue;
      auto &rt = view.get<AnimationRuntime>(e);
      if (!rt.skin || !rt.skin->rig)
        continue;
      auto &tr = view.get<Transform>(e);
      if (physics.applyRagdoll(reg, e, alpha)) continue;
      auto &anim = reg.get_or_emplace<Animator>(e);
      auto *cfg = reg.try_get<AnimationConfig>(e);
      static const AnimationConfig kEmptyCfg{};
      const AnimationConfig &ac = cfg ? *cfg : kEmptyCfg;

      auto *pose = reg.try_get<RenderMotion>(e);
      const auto &position = pose ? pose->position : tr.position;
      const auto rotation = pose ? pose->rotation : glm::quat(glm::radians(tr.angles));
      double camDist = glm::length(position - viewCamPos());
      auto *m = reg.try_get<Motion>(e);
      auto *pb = reg.try_get<PhysicsBody>(e);
      bool isGrounded = (pb && pb->type == Body::Character) ? (m && m->grounded) : true;

      FootRaycastCallback rayFn;
      if (ac.footPlacement.enabled) {
        rayFn = [this, e](const glm::dvec3 &origin, const glm::vec3 &dir,
                          float maxDist) -> FootRaycastResult {
          return physics.rayFull(origin, dir * maxDist, e);
        };
      }

      AnimationSystem::finalizePoseAndIK(
          anim, rt, ac.boneMapping, ac.ikConstraints, ac.footPlacement,
          ac.sockets, ac.lod, camDist, position, rotation, tr.scale.y,
          isGrounded, simDt, rayFn, resolver, alpha);
    }

    // Update entities attached to post-IK Sockets (double precision).
    auto attachView = reg.view<Identity, Transform, SocketAttachment>(entt::exclude<PendingDestroy>);
    for (auto child : attachView) {
      if (!attachView.get<Identity>(child).enabled)
        continue;
      auto &att = attachView.get<SocketAttachment>(child);
      if (att.target == entt::null || !reg.valid(att.target)) {
        if (!att.targetGuid.empty()) {
          auto idView = reg.view<Identity>();
          for (auto e : idView)
            if (!reg.all_of<PendingDestroy>(e) &&
                idView.get<Identity>(e).guid == att.targetGuid) {
              att.target = e;
              break;
            }
        }
      }
      if (att.target == entt::null || !reg.valid(att.target))
        continue;
      auto *trt = reg.try_get<AnimationRuntime>(att.target);
      if (!trt)
        continue;
      for (const auto &sp : trt->socketPoses) {
        if (sp.name == att.socketName && sp.valid) {
          auto &ctr = attachView.get<Transform>(child);
          ctr.position = sp.position;
          ctr.angles = glm::degrees(glm::eulerAngles(sp.rotation));
          if (auto *cm = reg.try_get<Motion>(child))
            cm->teleport = true;
          break;
        }
      }
    }
  }
  std::string triggerAutosave() {
    const int maxSlots = std::clamp(shared.autosaveMaxSlots, kMinAutosaveSlots,
                                    kMaxAutosaveSlots);
    shared.autosaveMaxSlots = maxSlots;
    shared.autosaveIndex = (shared.autosaveIndex % maxSlots) + 1;
    shared.autosaveTimer = 0.0;
    const std::string slotKey =
        "autosave-" + std::to_string(shared.autosaveIndex);
    if (!shared.storage.empty()) {
      std::error_code ec;
      if (!shared.story.empty() ||
          fs::is_regular_file(shared.storage / "story.json", ec))
        saveStoryFile(shared.storage, shared.story, shared.log);
    }
    scripts.dispatchAutosave(slotKey);
    return slotKey;
  }
  glm::dvec3 viewCamPos() const { return view.position; }
  void advance(float dt, Actions a) {
    constexpr float step = 1.f / 60;
    dt = std::clamp(dt, 0.f, .1f);
    shared.unscaledDt = dt;
    shared.runtimeClock += dt;
    shared.lastKeyPressed = a.lastKeyPressed;
    const bool paused = shared.paused;
    const float simDt = paused ? 0.f : dt * std::clamp(shared.timeScale, 0.f, 10.f);
    const bool uiBlocks = shared.ui.blocksInput() || shared.ui.hasActiveModal();
    flushDirtyAssets();
    syncActivePlayer();

    // Update subtitle fade timer (stops while paused).
    if (!paused) {
      auto &sub = shared.hud.subtitle;
      if (sub.duration > 0.f && !sub.text.empty()) {
        sub.remaining -= simDt;
        if (sub.remaining <= 0.f)
          sub = {};
      }
    }

    // Handle keyboard selection on active dialogue choice menu.
    if (!paused)
      handleChoiceInput(a);

    // Sync view state from last frame into shared camera before scripts run.
    auto &cc = shared.camera;
    bool wasOverride = cc.overrideActive;
    float prevYaw = cc.overrideActive ? cc.overrideYaw : yaw;
    float prevPitch = cc.overrideActive ? cc.overridePitch : pitch;
    cc.viewYaw = prevYaw;
    cc.viewPitch = prevPitch;
    cc.viewRoll = cc.overrideActive ? cc.overrideRoll : cc.roll;
    cc.viewPosition = view.position;
    cc.syncRotation();

    if (player != entt::null && world.entities.valid(player))
      ensureMotion(world.entities, player).scriptedLook = false;
    shared.accumLuaMs = 0.f;
    scripts.update(simDt, a);
    if (player != entt::null && world.entities.valid(player)) {
      auto &pm = ensureMotion(world.entities, player);
      if (pm.scriptedLook)
        a.look = pm.look;
    }

    if (paused || shared.paused) {
      shared.lastLuaMs = shared.accumLuaMs;
      // Still allow UI events and animations to stay responsive during pause.
      view.verticalFov = cc.fov > 0.f ? cc.fov : cc.baseFov;
  view.nearPlane = cc.nearPlane > 0.f ? cc.nearPlane : cc.baseNearPlane;
      world.entities.ctx().insert_or_assign<ActiveViewInfo>(
          ActiveViewInfo{player, cc.overrideActive});
      audio.update(view);
      return;
    }

    if (uiBlocks) {
      a.move = {};
      a.look = {};
      a.jump = false;
      a.fire = false;
    }

    // If script called camera.look_at / camera.set while not overriding,
    // adopt the updated orientation cleanly.
    if (!cc.overrideActive) {
      if (wasOverride || cc.viewYaw != prevYaw || cc.viewPitch != prevPitch) {
        yaw = cc.viewYaw;
        pitch = cc.viewPitch;
      }
      if (!shared.hud.choice.active) {
        yaw = std::remainder(yaw - a.look.x, 360.f);
        pitch = std::clamp(pitch - a.look.y, -89.f, 89.f);
      }
      cc.viewYaw = yaw;
      cc.viewPitch = pitch;
      cc.viewRoll = cc.roll;
    } else {
      cc.viewYaw = cc.overrideYaw;
      cc.viewPitch = cc.overridePitch;
      cc.viewRoll = cc.overrideRoll;
    }

    pendingJump |= a.jump && !shared.hud.choice.active && !uiBlocks;

    const Actions frameInput = a;
    accumulated += simDt;
    while (accumulated >= step) {
      a.jump = pendingJump;
      pendingJump = false;
      if (player != entt::null && world.entities.valid(player))
        ensureMotion(world.entities, player).scriptedMove = false;
      if (shared.hud.choice.active || uiBlocks) {
        a.move = {};
        a.fire = false;
      }
      snapshotMotion();
      scripts.fixed(step, a);
      stepAnimationsAndRootMotion(step);
      stepProceduralDeforms(step);
      for (auto e : world.entities.view<Identity, Transform>()) {
        if (world.entities.all_of<PendingDestroy>(e))
          continue;
        auto &id = world.entities.get<Identity>(e);
        if (!id.enabled)
          continue;
        auto *pb = world.entities.try_get<PhysicsBody>(e);
        auto *veh = world.entities.try_get<Vehicle>(e);
        if ((!pb || pb->type == Body::None) && (!veh || !veh->enabled))
          world.entities.get<Transform>(e).angles.y +=
              step * world.entities.get<Transform>(e).spin;
      }
      physics.step(step, world, a, yaw, player);
      reap();
      flushDirtyAssets();
      syncActivePlayer();
      accumulated -= step;
    }
    reap();
    flushDirtyAssets();
    syncActivePlayer();
    const float alpha = accumulated / step;
    presentMotion(alpha);
    finalizeAnimationsAndIK(simDt, alpha);
    scripts.late(simDt, frameInput);
    if (!paused && !shared.paused && shared.autosaveInterval > 0.0) {
      shared.autosaveTimer += simDt;
      if (shared.autosaveTimer >= shared.autosaveInterval)
        triggerAutosave();
    }
    shared.lastLuaMs = shared.accumLuaMs;
    reap();

    // Decay procedural camera shake.
    float shakeYaw = 0.f, shakePitch = 0.f, shakeRoll = 0.f;
    glm::vec3 shakePos{};
    if (cc.shakeTime > 0.f && cc.shakeDuration > 0.f) {
      cc.shakeTime = std::max(0.f, cc.shakeTime - simDt);
      shakeClock += simDt;
      float env = cc.shakeTime / cc.shakeDuration;
      env *= env;
      float amp = cc.shakeIntensity * env;
      shakePitch = std::sin(shakeClock * 43.f) * amp * 1.8f;
      shakeYaw = std::cos(shakeClock * 37.f) * amp * 1.5f;
      shakeRoll = std::sin(shakeClock * 51.f) * amp * 2.2f;
      shakePos = {std::cos(shakeClock * 47.f) * amp * 0.04f,
                  std::sin(shakeClock * 59.f) * amp * 0.04f, 0.f};
    }

    // Update cutscene spline / rail camera if active.
    if (cc.spline.active && cc.spline.points.size() >= 2 && !cc.spline.paused) {
      auto &sp = cc.spline;
      sp.elapsed += simDt;
      const double rawT = sp.duration > 1e-4f
                              ? double(sp.elapsed) / double(sp.duration)
                              : 1.0;
      if (sp.loop) {
        sp.t = float(rawT - std::floor(rawT));
      } else if (rawT >= 1.0) {
        sp.t = 1.f;
        sp.active = false;
      } else {
        sp.t = float(std::clamp(rawT, 0.0, 1.0));
      }
      double evalT = double(sp.t);
      if (sp.smoothEase && !sp.loop)
        evalT = evalT * evalT * (3.0 - 2.0 * evalT);
      const auto sample = evaluateCameraSpline(sp.points, evalT, sp.loop);
      cc.overrideActive = true;
      cc.overridePos = sample.pos;
      if (sample.hasFov)
        cc.fov = std::clamp(sample.fov, 20.f, 130.f);
      if (sample.hasRoll)
        cc.overrideRoll = std::clamp(sample.roll, -89.f, 89.f);
      glm::dvec3 lookTarget{};
      bool doLook = false;
      if (sp.lookAtEntity != entt::null &&
          world.entities.valid(sp.lookAtEntity)) {
        if (auto *tr = world.entities.try_get<Transform>(sp.lookAtEntity)) {
          lookTarget = tr->position;
          doLook = true;
        }
      } else if (sp.hasLookAt) {
        lookTarget = sp.lookAt;
        doLook = true;
      } else if (sample.hasLookAt) {
        lookTarget = sample.lookAt;
        doLook = true;
      }
      if (doLook) {
        glm::dvec3 d = lookTarget - sample.pos;
        double len = glm::length(d);
        if (len > 1e-6) {
          d /= len;
          cc.overrideYaw =
              std::remainder(glm::degrees(float(std::atan2(-d.x, -d.z))), 360.f);
          cc.overridePitch = std::clamp(
              glm::degrees(float(std::asin(std::clamp(d.y, -1.0, 1.0)))), -89.f,
              89.f);
        }
      } else {
        if (sample.hasYaw)
          cc.overrideYaw = std::remainder(sample.yaw, 360.f);
        if (sample.hasPitch)
          cc.overridePitch = std::clamp(sample.pitch, -89.f, 89.f);
      }
      if (!sp.active && sp.autoRelease) {
        cc.overrideActive = false;
        cc.viewRoll = cc.roll;
        cc.syncRotation();
      }
    }

    if (cc.overrideActive) {
      view.position = cc.overridePos + glm::dvec3(shakePos);
      view.rotation = orientation(cc.overrideYaw + shakeYaw,
                                  std::clamp(cc.overridePitch + shakePitch, -89.f, 89.f),
                                  cc.overrideRoll + shakeRoll);
      cc.viewPosition = cc.overridePos;
      cc.viewRotation = orientation(cc.overrideYaw, cc.overridePitch, cc.overrideRoll);
    } else {
      entt::entity autoCamVeh = entt::null;
      for (auto ve : world.entities.view<Identity, Transform, Vehicle>(
               entt::exclude<PendingDestroy>)) {
        if (!world.entities.get<Identity>(ve).enabled)
          continue;
        const auto &vc = world.entities.get<Vehicle>(ve);
        if (vc.enabled && vc.playerControlled && vc.autoCamera) {
          autoCamVeh = ve;
          break;
        }
      }
      if (autoCamVeh != entt::null) {
        const auto &vc = world.entities.get<Vehicle>(autoCamVeh);
        const auto &vtr = world.entities.get<Transform>(autoCamVeh);
        const auto *vpose = world.entities.try_get<RenderMotion>(autoCamVeh);
        const glm::dvec3 vpos = vpose ? vpose->position : vtr.position;
        const glm::quat vrot =
            vpose ? vpose->rotation : glm::quat(glm::radians(vtr.angles));
        glm::vec3 localFwd = glm::length(vc.forward) > 1e-4f
                                 ? glm::normalize(vc.forward)
                                 : glm::vec3(0.f, 0.f, 1.f);
        glm::vec3 worldFwd = vrot * localFwd;
        worldFwd.y = 0.f;
        if (glm::length(worldFwd) > 1e-4f) {
          worldFwd = glm::normalize(worldFwd);
          float targetYaw = glm::degrees(std::atan2(-worldFwd.x, -worldFwd.z));
          float dy = std::remainder(targetYaw - yaw, 360.f);
          float followBlend = 1.f - std::exp(-5.5f * simDt);
          yaw = std::remainder(yaw + dy * followBlend, 360.f);
        }
        pitch = std::clamp(pitch, -45.f, 25.f);
        glm::quat cleanRot = orientation(yaw, pitch, cc.roll);
        glm::dvec3 lookTarget = vpos + glm::dvec3(0.0, double(vc.cameraHeight), 0.0);
        glm::vec3 camBack = cleanRot * glm::vec3(0.f, 0.f, vc.cameraDistance);
        cc.viewPosition = lookTarget + glm::dvec3(camBack) +
                          glm::dvec3(orientation(yaw, 0.f, 0.f) * cc.offset);
        cc.viewYaw = yaw;
        cc.viewPitch = pitch;
        cc.viewRoll = cc.roll;
        cc.viewRotation = cleanRot;
        view.position = cc.viewPosition + glm::dvec3(cleanRot * shakePos);
        view.rotation = orientation(yaw + shakeYaw,
                                    std::clamp(pitch + shakePitch, -89.f, 89.f),
                                    cc.roll + shakeRoll);
      } else {
        glm::quat cleanRot = orientation(yaw, pitch, cc.roll);
        glm::quat yawRot = orientation(yaw, 0.f, 0.f);
        if (player != entt::null && world.entities.valid(player)) {
          auto &tr = world.entities.get<Transform>(player);
          auto &ch = world.entities.get<Character>(player);
          auto *pose = world.entities.try_get<RenderMotion>(player);
          const auto &feet = pose ? pose->position : tr.position;
          double eyes = double(ch.follow == 0 ? .91f : .85f) * ch.height * tr.scale.y;
          glm::vec3 baseOff = yawRot * cc.offset;
          glm::vec3 camBack = cleanRot * glm::vec3(0, 0, ch.follow);
          cc.viewPosition = feet + glm::dvec3(0, eyes, 0) + glm::dvec3(baseOff) +
                            glm::dvec3(camBack);
          view.position = cc.viewPosition + glm::dvec3(cleanRot * shakePos);
        } else {
          view.position += glm::dvec3(cleanRot * shakePos);
          cc.viewPosition = view.position;
        }
        cc.viewRotation = cleanRot;
        view.rotation = orientation(yaw + shakeYaw,
                                    std::clamp(pitch + shakePitch, -89.f, 89.f),
                                    cc.roll + shakeRoll);
      }
    }
    view.verticalFov = cc.fov > 0.f ? cc.fov : cc.baseFov;
    view.nearPlane = cc.nearPlane > 0.f ? cc.nearPlane : cc.baseNearPlane;
    view.orthographic = cc.orthographic;
    view.orthoSize = cc.orthoSize;
    if (cc.autofocusEnabled) {
      glm::vec3 fwd = view.rotation * glm::vec3(0.f, 0.f, -1.f);
      float flen = glm::length(fwd);
      if (flen > 1e-5f)
        fwd /= flen;
      const float maxD = std::max(0.5f, cc.autofocusMaxDist);
      auto [hitEntity, hitDist] = physics.ray(view.position, fwd * maxD, player);
      const float targetFocus =
          (hitEntity != entt::null && hitDist > 0.f)
              ? std::max(0.05f, hitDist * maxD)
              : maxD;
      const float blend = 1.f - std::exp(-std::max(0.1f, cc.autofocusSpeed) * simDt);
      shared.envState.env.dofFocus =
          std::max(0.05f, glm::mix(shared.envState.env.dofFocus, targetFocus, blend));
      shared.envState.dirty = true;
      if (shared.onApplyFullEnv)
        shared.onApplyFullEnv(shared.envState);
    }
    world.entities.ctx().insert_or_assign<ActiveViewInfo>(
        ActiveViewInfo{player, cc.overrideActive});
    world.entities.ctx().insert_or_assign<Camera>(Camera(view));

    audio.update(view);
  }
};
Game::Game(std::vector<Object> data, Camera camera, Logger logger,
           fs::path storage, bool hotReload, fs::path projectRoot,
           StoryMap initialStory, bool allowUnsafeLua)
    : p(std::make_unique<Impl>(std::move(data), camera, std::move(logger),
                               std::move(storage), hotReload,
                               std::move(projectRoot), std::move(initialStory),
                               allowUnsafeLua)) {}
bool Game::allowUnsafeLua() const { return p->shared.allowUnsafeLua; }
Game::~Game() = default;
bool Game::firstPerson() const {
  return p->player != entt::null && p->world.entities.valid(p->player) &&
         p->world.entities.get<Character>(p->player).follow == 0;
}
bool Game::saveWorld(std::string_view slot) { return p->runtime.save(slot); }
bool Game::loadWorld(std::string_view slot) {
  if (!p->runtime.load(slot))
    return false;
  p->syncActivePlayer();
  p->flushDirtyAssets();
  return true;
}
bool Game::registerChunk(WorldChunk chunk) {
  return p->shared.worldControl.add(std::move(chunk));
}
bool Game::unregisterChunk(std::string_view path) {
  return p->shared.worldControl.remove(path);
}
ChunkStatus Game::chunkStatus(std::string_view path) const {
  return p->shared.worldControl.status(path);
}
void Game::setStreamingFocus(std::optional<glm::dvec3> position) {
  p->shared.worldControl.focus = position;
}
bool Game::isSleeping(entt::entity e) const {
  return p->world.entities.valid(e) &&
         p->physics.snapshot(p->world.entities, e).sleeping;
}
void Game::tick(float dt, const Actions &a) {
  p->advance(dt, a);
  p->runtime.update(p->view.position);
  p->syncActivePlayer();
  p->flushDirtyAssets();
}
void Game::tickFixed(float dt, const Actions &a) {
  constexpr float step = 1.f / 60.f;
  const float useDt = dt > 0.f ? dt : step;
  p->shared.unscaledDt = useDt;
  p->shared.runtimeClock += useDt;
  p->shared.lastKeyPressed = a.lastKeyPressed;
  p->flushDirtyAssets();
  p->syncActivePlayer();
  auto &cc = p->shared.camera;
  auto &world = p->world;
  if (!p->shared.paused) {
    auto &sub = p->shared.hud.subtitle;
    if (sub.duration > 0.f && !sub.text.empty()) {
      sub.remaining -= useDt;
      if (sub.remaining <= 0.f)
        sub = {};
    }
    p->handleChoiceInput(a);
  }
  Actions act = a;
  if (p->shared.ui.blocksInput() || p->shared.ui.hasActiveModal() ||
      p->shared.hud.choice.active) {
    act.move = {};
    act.look = {};
    act.jump = false;
    act.fire = false;
  }
  if (p->player != entt::null && world.entities.valid(p->player)) {
    ensureMotion(world.entities, p->player).scriptedLook = false;
    ensureMotion(world.entities, p->player).scriptedMove = false;
  }
  p->shared.accumLuaMs = 0.f;
  p->scripts.update(useDt, act);
  if (p->player != entt::null && world.entities.valid(p->player)) {
    auto &pm = ensureMotion(world.entities, p->player);
    if (pm.scriptedLook)
      act.look = pm.look;
  }
  if (!cc.overrideActive && !p->shared.hud.choice.active) {
    p->yaw = std::remainder(p->yaw - act.look.x, 360.f);
    p->pitch = std::clamp(p->pitch - act.look.y, -89.f, 89.f);
    cc.viewYaw = p->yaw;
    cc.viewPitch = p->pitch;
    cc.viewRoll = cc.roll;
  }
  if (!p->shared.paused) {
    p->scripts.fixed(useDt, act);
    p->stepAnimationsAndRootMotion(useDt);
    p->stepProceduralDeforms(useDt);
    for (auto e : world.entities.view<Identity, Transform>()) {
      if (world.entities.all_of<PendingDestroy>(e))
        continue;
      if (!world.entities.get<Identity>(e).enabled)
        continue;
      auto *pb = world.entities.try_get<PhysicsBody>(e);
      auto *veh = world.entities.try_get<Vehicle>(e);
      if ((!pb || pb->type == Body::None) && (!veh || !veh->enabled))
        world.entities.get<Transform>(e).angles.y +=
            useDt * world.entities.get<Transform>(e).spin;
    }
    p->physics.step(useDt, world, act, p->yaw, p->player);
    p->reap();
    p->flushDirtyAssets();
    p->syncActivePlayer();
    p->presentMotion(1.f);
    p->finalizeAnimationsAndIK(useDt, 1.f);
    p->scripts.late(useDt, act);
    if (!p->shared.paused && p->shared.autosaveInterval > 0.0) {
      p->shared.autosaveTimer += useDt;
      if (p->shared.autosaveTimer >= p->shared.autosaveInterval)
        p->triggerAutosave();
    }
    p->reap();
  }
  p->shared.lastLuaMs = p->shared.accumLuaMs;
  // Update camera immediately after fixed tick so tests read exact pose.
  if (cc.overrideActive) {
    p->view.position = cc.overridePos;
    p->view.rotation =
        orientation(cc.overrideYaw, cc.overridePitch, cc.overrideRoll);
  } else {
    glm::quat cleanRot = orientation(p->yaw, p->pitch, cc.roll);
    glm::quat yawRot = orientation(p->yaw, 0.f, 0.f);
    if (p->player != entt::null && world.entities.valid(p->player)) {
      auto &tr = world.entities.get<Transform>(p->player);
      auto &ch = world.entities.get<Character>(p->player);
      double eyes = double(ch.follow == 0 ? .91f : .85f) * ch.height * tr.scale.y;
      glm::vec3 baseOff = yawRot * cc.offset;
      p->view.position =
          tr.position + glm::dvec3(0, eyes, 0) + glm::dvec3(baseOff);
      if (ch.follow > 0)
        p->view.position -=
            glm::dvec3(cleanRot * glm::vec3(0, 0, -ch.follow * tr.scale.y));
    }
    p->view.rotation = cleanRot;
  }
  p->view.verticalFov = cc.fov > 0.f ? cc.fov : cc.baseFov;
  p->view.nearPlane = cc.nearPlane > 0.f ? cc.nearPlane : cc.baseNearPlane;
  world.entities.ctx().insert_or_assign<Camera>(Camera(p->view));
  p->audio.update(p->view);
  p->runtime.update(p->view.position);
  p->syncActivePlayer();
  p->flushDirtyAssets();
}
uint64_t Game::fixedStepCount() const { return p->physics.stats().steps; }
uint64_t Game::sessionId() const { return p->shared.sessionId; }
const Scene &Game::scene() const { return p->world; }
entt::registry &Game::mutableRegistry() { return p->world.entities; }
const entt::registry &Game::registry() const { return p->world.entities; }
const Camera &Game::camera() const { return p->view; }
std::pair<entt::entity, float> Game::raycast(glm::dvec3 origin, glm::vec3 delta,
                                             entt::entity ignore) const {
  return p->physics.ray(origin, delta, ignore);
}
FootRaycastResult Game::raycastFull(glm::dvec3 origin, glm::vec3 delta,
                                    entt::entity ignore) const {
  return p->physics.rayFull(origin, delta, ignore);
}
std::optional<double> Game::waterHeightAt(double x, double z) const {
  auto &reg = p->world.entities;
  const auto *state = reg.ctx().find<WaterSimState>();
  const double t = state ? state->simTime : 0.0;
  std::optional<double> best;
  for (auto e : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(e);
    const auto &ws = reg.get<WaterSurface>(e);
    if (!id.enabled || !ws.enabled)
      continue;
    const auto &tr = reg.get<Transform>(e);
    WaterSurface eff = ws;
    eff.size *= glm::vec2(tr.scale.x, tr.scale.z);
    if (!pointInsideWater(eff, tr.position, x, z))
      continue;
    double wy = sampleWaterHeight(eff, tr.position, x, z, t).height;
    if (state && eff.ripplesEnabled) {
      auto rit = state->ripples.find(e);
      if (rit != state->ripples.end())
        wy += double(rit->second.sample(x, z)) * 0.22 * double(eff.rippleStrength);
    }
    if (!best || wy > *best)
      best = wy;
  }
  return best;
}
std::pair<bool, float> Game::isSubmerged(entt::entity e) const {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return {false, 0.f};
  if (auto *m = reg.try_get<Motion>(e))
    return {m->inWater, m->submergedDepth};
  if (auto *tr = reg.try_get<Transform>(e)) {
    if (auto h = waterHeightAt(tr->position.x, tr->position.z)) {
      float depth = float(*h - tr->position.y);
      return {depth > 0.f, std::max(0.f, depth)};
    }
  }
  return {false, 0.f};
}
void Game::splashWater(double x, double z, float strength, float radius) {
  auto &reg = p->world.entities;
  auto &state = reg.ctx().contains<WaterSimState>()
                    ? reg.ctx().get<WaterSimState>()
                    : reg.ctx().emplace<WaterSimState>();
  for (auto e : reg.view<Identity, Transform, WaterSurface>(entt::exclude<PendingDestroy>)) {
    const auto &id = reg.get<Identity>(e);
    const auto &ws = reg.get<WaterSurface>(e);
    if (!id.enabled || !ws.enabled || !ws.ripplesEnabled)
      continue;
    const auto &tr = reg.get<Transform>(e);
    WaterSurface eff = ws;
    eff.size *= glm::vec2(tr.scale.x, tr.scale.z);
    if (!pointInsideWater(eff, tr.position, x, z))
      continue;
    auto &grid = state.ripples[e];
    grid.setWorldSize(std::max(4.f, eff.rippleRadius * 2.f));
    grid.recenter(x, z);
    grid.splash(x, z, strength, radius);
  }
}
std::vector<entt::entity> Game::waterEntities() const {
  std::vector<entt::entity> out;
  auto &reg = p->world.entities;
  for (auto e : reg.view<Identity, WaterSurface>(entt::exclude<PendingDestroy>))
    if (reg.get<Identity>(e).enabled)
      out.push_back(e);
  return out;
}
WaterSurface *Game::waterSurface(entt::entity e) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return nullptr;
  return reg.try_get<WaterSurface>(e);
}
double Game::waterTime() const {
  const auto *state = p->world.entities.ctx().find<WaterSimState>();
  return state ? state->simTime : 0.0;
}
void Game::addWaterDye(entt::entity e, double x, double z, glm::vec3 color,
                       float strength, float radius) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  auto *ws = reg.try_get<WaterSurface>(e);
  auto *tr = reg.try_get<Transform>(e);
  if (!ws || !tr || !ws->enabled)
    return;
  auto &state = reg.ctx().contains<WaterSimState>()
                    ? reg.ctx().get<WaterSimState>()
                    : reg.ctx().emplace<WaterSimState>();
  auto &dye = state.dyes[e];
  float wsSize = std::max(ws->size.x * tr->scale.x, ws->size.y * tr->scale.z);
  dye.configure({tr->position.x, tr->position.z}, wsSize);
  dye.addDye(x, z, color, strength, radius);
}
void Game::clearWaterDye(entt::entity e) {
  auto &reg = p->world.entities;
  auto *state = reg.ctx().find<WaterSimState>();
  if (!state)
    return;
  auto it = state->dyes.find(e);
  if (it != state->dyes.end())
    it->second.clear();
}
uint32_t Game::burstFluid(entt::entity e, int count) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return 0;
  auto *em = reg.try_get<FluidEmitter>(e);
  auto *tr = reg.try_get<Transform>(e);
  if (!em || !tr)
    return 0;
  auto &fs = reg.ctx().contains<FluidSimState>()
                 ? reg.ctx().get<FluidSimState>()
                 : reg.ctx().emplace<FluidSimState>();
  FluidEmitterFeed feed{};
  feed.id = uint64_t(entt::to_integral(e)) + 0x9e3779b97f4a7c15ULL;
  feed.worldPos = tr->position;
  feed.worldRot = glm::quat(glm::radians(tr->angles));
  feed.emitter = *em;
  return fs.system.burst(feed, count);
}
uint32_t Game::spawnFluid(glm::dvec3 pos, glm::vec3 vel, glm::vec3 color,
                          int count, float density, float viscosity,
                          float radius, float lifetime, float spread,
                          float dyeStrength, float splashStrength) {
  auto &reg = p->world.entities;
  auto &fs = reg.ctx().contains<FluidSimState>()
                 ? reg.ctx().get<FluidSimState>()
                 : reg.ctx().emplace<FluidSimState>();
  FluidSpawnOptions opts{};
  opts.count = count;
  opts.density = density;
  opts.viscosity = viscosity;
  opts.radius = radius;
  opts.lifetime = lifetime;
  opts.spread = spread;
  opts.color = color;
  opts.dyeStrength = dyeStrength;
  opts.splashStrength = splashStrength;
  return fs.system.spawn(pos, vel, opts);
}
void Game::clearFluid(entt::entity e) {
  auto *fs = p->world.entities.ctx().find<FluidSimState>();
  if (!fs)
    return;
  uint64_t owner = uint64_t(entt::to_integral(e)) + 0x9e3779b97f4a7c15ULL;
  fs->system.clearOwner(owner);
}
void Game::clearAllFluids() {
  if (auto *fs = p->world.entities.ctx().find<FluidSimState>())
    fs->system.clear();
}
uint32_t Game::fluidCount() const {
  const auto *fs = p->world.entities.ctx().find<FluidSimState>();
  return fs ? fs->system.activeCount() : 0u;
}
uint32_t Game::fluidEmitterCount() const {
  const auto *fs = p->world.entities.ctx().find<FluidSimState>();
  return fs ? fs->system.stats().emitters : 0u;
}
float Game::fluidStepMs() const {
  const auto *fs = p->world.entities.ctx().find<FluidSimState>();
  return fs ? fs->system.stats().stepMs : 0.f;
}
std::vector<glm::dvec3> Game::fluidWorldPositions() const {
  std::vector<glm::dvec3> out;
  const auto *fs = p->world.entities.ctx().find<FluidSimState>();
  if (!fs)
    return out;
  out.reserve(fs->system.activeCount());
  const glm::dvec3 anc = fs->system.anchor();
  for (const auto &pt : fs->system.particles())
    out.push_back(anc + glm::dvec3(pt.pos));
  return out;
}
uint32_t Game::particleCount() const {
  const auto *ps = p->world.entities.ctx().find<ParticleSimState>();
  return ps ? ps->system.activeCount() : 0u;
}
uint32_t Game::particleEmitterCount() const {
  const auto *ps = p->world.entities.ctx().find<ParticleSimState>();
  return ps ? ps->system.stats().emitters : 0u;
}
float Game::particleStepMs() const {
  const auto *ps = p->world.entities.ctx().find<ParticleSimState>();
  return ps ? ps->system.stats().stepMs : 0.f;
}
uint32_t Game::burstParticles(entt::entity e, int count) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return 0;
  auto *em = reg.try_get<ParticleEmitter>(e);
  auto *tr = reg.try_get<Transform>(e);
  if (!em || !tr)
    return 0;
  auto &ps = reg.ctx().contains<ParticleSimState>()
                 ? reg.ctx().get<ParticleSimState>()
                 : reg.ctx().emplace<ParticleSimState>();
  ParticleEmitterFeed feed{};
  feed.id = uint64_t(entt::to_integral(e)) + 0xD6E8FEB86659FD93ULL;
  feed.worldPos = tr->position;
  feed.worldRot = glm::quat(glm::radians(tr->angles));
  feed.emitter = *em;
  return ps.system.burst(feed, count);
}
uint32_t Game::spawnParticleEffect(std::string_view name, glm::dvec3 pos,
                                   float scale, glm::vec3 dir) {
  auto &reg = p->world.entities;
  auto &ps = reg.ctx().contains<ParticleSimState>()
                 ? reg.ctx().get<ParticleSimState>()
                 : reg.ctx().emplace<ParticleSimState>();
  return ps.system.spawnEffect(name, pos, scale, dir);
}
void Game::clearParticles(entt::entity e) {
  auto *ps = p->world.entities.ctx().find<ParticleSimState>();
  if (!ps)
    return;
  uint64_t owner = uint64_t(entt::to_integral(e)) + 0xD6E8FEB86659FD93ULL;
  ps->system.clearOwner(owner);
}
void Game::clearAllParticles() {
  if (auto *ps = p->world.entities.ctx().find<ParticleSimState>())
    ps->system.clear();
}
VehicleTelemetry Game::vehicleTelemetry(entt::entity e) const {
  const auto *vs = p->world.entities.ctx().find<VehicleSimState>();
  if (!vs)
    return {};
  auto it = vs->telemetry.find(e);
  return it != vs->telemetry.end() ? it->second : VehicleTelemetry{};
}
void Game::setVehicleInput(entt::entity e, float throttle, float steer,
                           float brake, float handBrake) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &in = vs.inputs[e];
  in.throttle = std::clamp(throttle, -1.f, 1.f);
  in.steer = std::clamp(steer, -1.f, 1.f);
  in.brake = std::clamp(brake, 0.f, 1.f);
  in.handBrake = std::clamp(handBrake, 0.f, 1.f);
  in.scripted = true;
}
void Game::setVehicleGear(entt::entity e, int gear, float clutch) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &in = vs.inputs[e];
  in.manualGear = std::clamp(gear, -1, 6);
  in.clutch = std::clamp(clutch, 0.f, 1.f);
}
void Game::flipVehicle(entt::entity e) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  vs.inputs[e].flipRequested = true;
}
void Game::setVehicleStunt(entt::entity e, bool enabled,
                           float maxPitchRollDeg) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &in = vs.inputs[e];
  in.stuntActive = enabled;
  in.stuntMaxPitchRollDeg =
      std::isfinite(maxPitchRollDeg) ? std::clamp(maxPitchRollDeg, 7.f, 180.f)
                                     : 180.f;
  in.stuntDirty = true;
}
void Game::applyVehicleImpulse(entt::entity e, glm::vec3 deltaVel) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  if (!std::isfinite(deltaVel.x) || !std::isfinite(deltaVel.y) ||
      !std::isfinite(deltaVel.z))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &imp = vs.inputs[e].pendingImpulse;
  imp += deltaVel;
  const float len = glm::length(imp);
  if (len > 20.f)
    imp *= 20.f / len;
}
void Game::addVehicleTorque(entt::entity e, glm::vec3 torqueNm) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  if (!std::isfinite(torqueNm.x) || !std::isfinite(torqueNm.y) ||
      !std::isfinite(torqueNm.z))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &tq = vs.inputs[e].pendingTorque;
  tq = glm::clamp(tq + torqueNm, glm::vec3(-5000.f), glm::vec3(5000.f));
}
void Game::setVehicleAirSpin(entt::entity e, float pitchRateDeg,
                             float yawRateDeg, float rollRateDeg) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return;
  if (!std::isfinite(pitchRateDeg) || !std::isfinite(yawRateDeg) ||
      !std::isfinite(rollRateDeg))
    return;
  auto &vs = reg.ctx().contains<VehicleSimState>()
                 ? reg.ctx().get<VehicleSimState>()
                 : reg.ctx().emplace<VehicleSimState>();
  auto &in = vs.inputs[e];
  in.airSpinDegPerSec = {std::clamp(pitchRateDeg, -540.f, 540.f),
                         std::clamp(yawRateDeg, -540.f, 540.f),
                         std::clamp(rollRateDeg, -540.f, 540.f)};
  in.hasAirSpin = true;
}
std::vector<entt::entity> Game::vehicleEntities() const {
  std::vector<entt::entity> out;
  auto &reg = p->world.entities;
  for (auto e : reg.view<Identity, Vehicle>(entt::exclude<PendingDestroy>))
    if (reg.get<Identity>(e).enabled && reg.get<Vehicle>(e).enabled)
      out.push_back(e);
  return out;
}
Vehicle *Game::vehicleComponent(entt::entity e) {
  auto &reg = p->world.entities;
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e))
    return nullptr;
  return reg.try_get<Vehicle>(e);
}
std::vector<std::pair<entt::entity, bool>>
Game::contacts(entt::entity e) const {
  std::vector<std::pair<entt::entity, bool>> out;
  if (!p->world.entities.valid(e))
    return out;
  if (auto *m = p->world.entities.try_get<Motion>(e)) {
    out.reserve(m->contacts.size());
    for (const auto &[other, sensor] : m->contacts)
      if (p->world.entities.valid(other))
        out.emplace_back(other, sensor);
  }
  return out;
}
glm::vec3 Game::velocity(entt::entity e) const {
  if (!p->world.entities.valid(e))
    return {};
  auto *m = p->world.entities.try_get<Motion>(e);
  return m ? m->velocity : glm::vec3{};
}
void Game::setVelocity(entt::entity e, glm::vec3 v) {
  if (!p->world.entities.valid(e))
    return;
  auto &m = ensureMotion(p->world.entities, e);
  m.velocity = v;
  m.velocityChanged = true;
}
void Game::applyImpulse(entt::entity e, glm::vec3 imp) {
  if (!p->world.entities.valid(e))
    return;
  ensureMotion(p->world.entities, e).impulse += imp;
}
void Game::moveCharacter(entt::entity e, glm::vec3 drive) {
  if (!p->world.entities.valid(e))
    return;
  auto &m = ensureMotion(p->world.entities, e);
  m.drive = drive;
  m.scriptedMove = true;
}
void Game::setCharacterLook(entt::entity e, glm::vec2 look) {
  if (!p->world.entities.valid(e))
    return;
  auto &m = ensureMotion(p->world.entities, e);
  m.look = look;
  m.scriptedLook = true;
}
void Game::markPhysicsRebuild(entt::entity e) {
  if (p->world.entities.valid(e))
    ensureMotion(p->world.entities, e).rebuild = true;
}
void Game::markTeleport(entt::entity e) {
  if (p->world.entities.valid(e))
    ensureMotion(p->world.entities, e).teleport = true;
}
PhysicsStats Game::physicsStats() const { return p->physics.stats(); }
void Game::setStoryValue(const std::string &key, const StoryValue &val) {
  p->shared.story[key] = val;
}
void Game::eraseStoryValue(const std::string &key) {
  p->shared.story.erase(key);
}
void Game::clearStory() { p->shared.story.clear(); }
bool Game::saveStory() {
  return saveStoryFile(p->shared.storage, p->shared.story, p->shared.log);
}
bool Game::loadStory() {
  return loadStoryFile(p->shared.storage, p->shared.story, p->shared.log);
}
void Game::setSubtitle(const std::string &text, const std::string &speaker,
                       float duration) {
  if (text.empty()) {
    p->shared.hud.subtitle = {};
    return;
  }
  p->shared.hud.subtitle = {speaker, text, duration, duration};
}
void Game::setPrompt(const std::string &text) { p->shared.hud.prompt = text; }
void Game::openChoice(const std::string &title,
                      const std::vector<std::string> &options,
                      entt::entity owner) {
  p->shared.choiceOwner = owner;
  p->shared.hud.choice = {true, title, options, 0};
}
void Game::setCameraOverride(glm::dvec3 pos, float yaw, float pitch,
                             float roll) {
  auto &cc = p->shared.camera;
  cc.overrideActive = true;
  cc.overridePos = pos;
  cc.overrideYaw = yaw;
  cc.overridePitch = std::clamp(pitch, -89.f, 89.f);
  cc.overrideRoll = std::clamp(roll, -89.f, 89.f);
  cc.syncRotation();
  p->view.position = pos;
  p->view.rotation = cc.viewRotation;
}
void Game::releaseCameraOverride() {
  p->shared.camera.overrideActive = false;
  p->shared.camera.syncRotation();
}
void Game::cameraLookAt(glm::dvec3 target) {
  glm::dvec3 d = target - p->view.position;
  if (glm::length(d) < 1e-6)
    return;
  d = glm::normalize(d);
  float yaw = glm::degrees(float(std::atan2(-d.x, -d.z)));
  float pitch = glm::degrees(float(std::asin(std::clamp(d.y, -1.0, 1.0))));
  if (p->shared.camera.overrideActive) {
    p->shared.camera.overrideYaw = yaw;
    p->shared.camera.overridePitch = pitch;
  } else {
    p->yaw = yaw;
    p->pitch = pitch;
    p->shared.camera.viewYaw = yaw;
    p->shared.camera.viewPitch = pitch;
  }
  p->shared.camera.syncRotation();
  p->view.rotation = p->shared.camera.viewRotation;
}
void Game::cameraShake(float intensity, float duration) {
  p->shared.camera.shakeIntensity = std::max(0.f, intensity);
  p->shared.camera.shakeDuration = std::max(0.f, duration);
  p->shared.camera.shakeTime = std::max(0.f, duration);
}
void Game::cameraFov(float deg) {
  p->shared.camera.fov = deg <= 0.f ? 0.f : std::clamp(deg, 20.f, 130.f);
}
void Game::cameraOffset(glm::vec3 off) { p->shared.camera.offset = off; }
void Game::cameraRoll(float deg) {
  p->shared.camera.roll = std::clamp(deg, -89.f, 89.f);
}
void Game::cameraOrtho(bool enabled, float size) {
  p->shared.camera.orthographic = enabled;
  if (size > 0.f && std::isfinite(size))
    p->shared.camera.orthoSize = std::max(0.01f, size);
  p->view.orthographic = enabled;
  p->view.orthoSize = p->shared.camera.orthoSize;
}
std::pair<float, float> Game::cameraDof() const {
  return {p->shared.envState.env.dofFocus, p->shared.envState.env.dofBlur};
}
void Game::setCameraDof(std::optional<float> focus,
                        std::optional<float> blur) {
  auto &sh = p->shared;
  auto &env = sh.envState.env;
  bool changed = false;
  if (focus && std::isfinite(*focus)) {
    env.dofFocus = std::max(0.05f, *focus);
    changed = true;
  }
  if (blur && std::isfinite(*blur)) {
    env.dofBlur = std::clamp(*blur, 0.f, 10.f);
    changed = true;
  }
  if (changed) {
    sh.envState.dirty = true;
    if (sh.onApplyFullEnv)
      sh.onApplyFullEnv(sh.envState);
  }
}
CameraAutofocusState Game::cameraAutofocus() const {
  const auto &sh = p->shared;
  const auto &c = sh.camera;
  return {c.autofocusEnabled, c.autofocusMaxDist, c.autofocusSpeed,
          sh.envState.env.dofFocus};
}
void Game::setCameraAutofocus(std::optional<bool> enabled,
                              std::optional<float> maxDist,
                              std::optional<float> speed) {
  auto &c = p->shared.camera;
  if (enabled)
    c.autofocusEnabled = *enabled;
  if (maxDist && std::isfinite(*maxDist))
    c.autofocusMaxDist = std::clamp(*maxDist, 0.5f, 1000.f);
  if (speed && std::isfinite(*speed))
    c.autofocusSpeed = std::clamp(*speed, 0.1f, 60.f);
}
bool Game::hasSplitScreen() const {
  return p->shared.camera.splitViews.size() >= 2;
}
std::vector<CameraView> Game::resolvedSplitViews(uint32_t fbW, uint32_t fbH,
                                                   int vx, int vy) const {
  std::vector<CameraView> out;
  const auto &specs = p->shared.camera.splitViews;
  if (specs.size() < 2 || fbW == 0 || fbH == 0)
    return out;
  out.reserve(specs.size());
  for (const auto &sp : specs) {
    CameraView cv{};
    cv.camera = sp.camera;
    cv.x = vx + int(std::round(sp.rect.x * float(fbW)));
    cv.y = vy + int(std::round(sp.rect.y * float(fbH)));
    cv.width = std::max(1u, uint32_t(std::round(sp.rect.z * float(fbW))));
    cv.height = std::max(1u, uint32_t(std::round(sp.rect.w * float(fbH))));
    cv.clearDepth = true;
    out.push_back(cv);
  }
  return out;
}
void Game::flushRenderTargets(Engine &engine, std::span<const Draw> draws) {
  auto &q = p->shared.camera.pendingTargetRenders;
  if (q.empty())
    return;
  for (const auto &req : q)
    engine.renderToTarget(req.handle, req.camera, draws);
  q.clear();
}
std::vector<RuntimeError> Game::runtimeErrors() const {
  return {p->shared.errors.begin(), p->shared.errors.end()};
}
void Game::clearRuntimeErrors() { p->shared.errors.clear(); }
void Game::reloadAllScripts() { p->scripts.reloadAll(); }
void Game::reloadScriptForEntity(entt::entity e) { p->scripts.reloadEntity(e); }
std::vector<std::string> Game::loadedScriptModules() const {
  return p->scripts.loadedModules();
}
bool Game::readScriptState(entt::entity e, ReflectMap &out) const {
  return p->scripts.readState(e, out);
}
void Game::setScriptParam(entt::entity e, const std::string &key,
                          double value) {
  if (!p->world.entities.valid(e))
    return;
  if (auto *sc = p->world.entities.try_get<Script>(e))
    sc->parameters[key] = value;
}
bool Game::validateLuaSyntax(std::string_view code, std::string_view chunkName,
                             std::string &outError, int &outLine) {
  return Scripts::validateSyntax(code, chunkName, outError, outLine);
}
uint32_t Game::audioPlay(const fs::path &path, float volume, bool loop) {
  return p->audio.play(path, volume, loop);
}
uint32_t Game::audioPlay3D(const fs::path &path, glm::dvec3 pos, float volume,
                           float maxDist, bool loop) {
  return p->audio.play3D(path, pos, volume, maxDist, loop);
}
void Game::audioStop(uint32_t handle) { p->audio.stop(handle); }
void Game::audioStopAll() { p->audio.stopAll(); }
float Game::audioVolume() const { return p->audio.masterVolume(); }
void Game::setAudioVolume(float v) { p->audio.setMasterVolume(v); }
bool Game::injectUiEvent(const std::string &widgetId, const std::string &action,
                         const ReflectValue &value, std::string &outError) {
  auto *w = p->shared.ui.find(widgetId);
  if (!w) {
    outError = "Widget not found: " + widgetId;
    return false;
  }
  if (!w->enabled && action != "enable" && action != "show") {
    outError = "Widget is disabled: " + widgetId;
    return false;
  }
  UIEvent ev;
  ev.widgetId = w->id;
  ev.owner = w->owner;
  ev.ownerEpoch = w->ownerEpoch;
  if (action == "click") {
    auto it = w->callbacks.find("on_click");
    if (it != w->callbacks.end()) {
      ev.name = "on_click";
      ev.callbackId = it->second;
      p->shared.ui.pushEvent(std::move(ev));
    }
    if (w->type == UIWidgetType::Checkbox || w->type == UIWidgetType::Toggle) {
      w->checked = !w->checked;
      if (auto cit = w->callbacks.find("on_change"); cit != w->callbacks.end()) {
        UIEvent ce;
        ce.widgetId = w->id;
        ce.owner = w->owner;
        ce.ownerEpoch = w->ownerEpoch;
        ce.name = "on_change";
        ce.callbackId = cit->second;
        ce.kind = UIEvent::ArgKind::Bool;
        ce.flag = w->checked;
        p->shared.ui.pushEvent(std::move(ce));
      }
    }
  } else if (action == "set_value") {
    if (w->type == UIWidgetType::Slider || w->type == UIWidgetType::Progress) {
      w->value = float(std::clamp(value.asDouble(w->value), double(w->minValue),
                                  double(w->maxValue)));
      if (auto it = w->callbacks.find("on_change"); it != w->callbacks.end()) {
        ev.name = "on_change";
        ev.callbackId = it->second;
        ev.kind = UIEvent::ArgKind::Number;
        ev.num = w->value;
        p->shared.ui.pushEvent(std::move(ev));
      }
    } else if (w->type == UIWidgetType::Checkbox ||
               w->type == UIWidgetType::Toggle ||
               w->type == UIWidgetType::Radio) {
      w->checked = value.asBool(w->checked);
      if (auto it = w->callbacks.find("on_change"); it != w->callbacks.end()) {
        ev.name = "on_change";
        ev.callbackId = it->second;
        ev.kind = UIEvent::ArgKind::Bool;
        ev.flag = w->checked;
        p->shared.ui.pushEvent(std::move(ev));
      }
    } else if (w->type == UIWidgetType::Input || w->type == UIWidgetType::Text ||
               w->type == UIWidgetType::RichText) {
      w->text = value.asString(w->text);
      if (auto it = w->callbacks.find("on_change"); it != w->callbacks.end()) {
        ev.name = "on_change";
        ev.callbackId = it->second;
        ev.kind = UIEvent::ArgKind::String;
        ev.str = w->text;
        p->shared.ui.pushEvent(std::move(ev));
      }
    } else if (w->type == UIWidgetType::Dropdown ||
               w->type == UIWidgetType::List || w->type == UIWidgetType::Tabs) {
      int idx = int(value.asInt(w->selectedIndex));
      if (!w->items.empty())
        idx = std::clamp(idx, 0, int(w->items.size()) - 1);
      w->selectedIndex = idx;
      if (auto it = w->callbacks.find("on_change"); it != w->callbacks.end()) {
        ev.name = "on_change";
        ev.callbackId = it->second;
        ev.kind = UIEvent::ArgKind::Number;
        ev.num = idx + 1;
        if (idx >= 0 && idx < int(w->items.size()))
          ev.str = w->items[size_t(idx)];
        p->shared.ui.pushEvent(std::move(ev));
      }
    } else {
      outError = "Unsupported set_value on widget type";
      return false;
    }
  } else if (action == "submit") {
    if (w->type != UIWidgetType::Input) {
      outError = "submit requires Input widget";
      return false;
    }
    if (value.isString())
      w->text = value.asString();
    if (auto it = w->callbacks.find("on_submit"); it != w->callbacks.end()) {
      ev.name = "on_submit";
      ev.callbackId = it->second;
      ev.kind = UIEvent::ArgKind::String;
      ev.str = w->text;
      p->shared.ui.pushEvent(std::move(ev));
    }
  } else if (action == "focus") {
    p->shared.ui.focus(w->id);
  } else if (action == "blur") {
    p->shared.ui.blur();
  } else if (action == "show") {
    w->visible = true;
  } else if (action == "hide") {
    w->visible = false;
  } else if (action == "close") {
    w->visible = false;
    if (auto it = w->callbacks.find("on_close"); it != w->callbacks.end()) {
      ev.name = "on_close";
      ev.callbackId = it->second;
      p->shared.ui.pushEvent(std::move(ev));
    }
  } else {
    outError = "Unknown UI action: " + action;
    return false;
  }
  p->shared.ui.markStylesDirty();
  p->scripts.dispatchUiEvents();
  return true;
}
void Game::dispatchPendingUiEvents() { p->scripts.dispatchUiEvents(); }
bool switchScene(Engine &engine, std::unique_ptr<Game> &game,
                 std::vector<Mesh> &ownedMeshes, Input &input,
                 const fs::path &projectDir, const fs::path &storage,
                 bool hotReload, const Logger &logger, Project &outProject,
                 fs::path &outResolved) {
  auto nextScene = game->consumeSceneLoad();
  if (nextScene.empty())
    return false;
  auto resolved = resolveProjectPath(projectDir, projectDir, nextScene);
  if (resolved.empty()) {
    if (logger)
      logger("load_scene: scene not found or outside project: " + nextScene);
    return false;
  }
  try {
    Project np = readProject(resolved);
    std::vector<Mesh> nextMeshes;
    for (auto &o : np.objects) {
      if (!o.source.empty()) {
        o.meshes = engine.acquireAsset(o.source);
        nextMeshes.insert(nextMeshes.end(), o.meshes.begin(), o.meshes.end());
      }
    }
    StoryMap savedStory = game->story();
    const bool unsafeLua = game->allowUnsafeLua();
    auto prevGame = std::move(game);
    game = std::make_unique<Game>(std::move(np.objects), np.camera, logger,
                                  storage, hotReload, projectDir,
                                  std::move(savedStory), unsafeLua);
    game->copyPersistentStateFrom(*prevGame);
    game->bindRenderEngine(engine);
    for (auto mesh : ownedMeshes)
      engine.release(mesh);
    ownedMeshes = std::move(nextMeshes);
    input = Input{};
    outProject = std::move(np);
    outResolved = std::move(resolved);
    if (logger)
      logger("Loaded scene: " + utf(outResolved.filename()));
    return true;
  } catch (const std::exception &e) {
    if (logger)
      logger(std::string("load_scene failed: ") + e.what());
    return false;
  }
}
entt::entity Game::playerEntity() const { return p->player; }
void Game::setPlayerEntity(entt::entity e) {
  p->shared.activePlayer = e;
  p->shared.playerChanged = true;
  p->syncActivePlayer();
}
entt::entity Game::findByGuid(const std::string &guid) const {
  auto view = p->world.entities.view<Identity>();
  for (auto e : view)
    if (!p->world.entities.all_of<PendingDestroy>(e) &&
        view.get<Identity>(e).guid == guid)
      return e;
  return entt::null;
}
void Game::setSkinResolver(SkinResolver resolver) {
  p->skinResolver = std::move(resolver);
  p->queueAllAssetEntities();
  p->flushDirtyAssets();
}
void Game::registerSkin(Mesh mesh, std::shared_ptr<const Skin> skin) {
  if (skin)
    p->registeredSkins[mesh] = std::move(skin);
  else
    p->registeredSkins.erase(mesh);
  p->queueAllAssetEntities();
  p->flushDirtyAssets();
}
void Game::bindEngine(const Engine &engine) {
  p->shared.engine = &engine;
  setSkinResolver([&engine](Mesh mesh) { return engine.skin(mesh); });
}
void Game::bindRenderEngine(Engine &engine) {
  p->shared.engine = &engine;
  p->shared.mutableEngine = &engine;
  setSkinResolver([&engine](Mesh mesh) { return engine.skin(mesh); });
  if (p->probeData.enabled)
    engine.setProbeVolume(p->probeData);
}
void Game::bindSkins(const Engine &engine) { bindEngine(engine); }
bool Game::bakeProbeVolume(float cellSize, int raysPerProbe) {
  Lighting l;
  const auto &es = p->shared.envState;
  sunlight(l, es.azimuth, es.elevation, es.strength, es.shadows,
           es.env.sunColor);
  ProbeVolumeData data;
  ProbeVolumeStats stats;
  const bool ok =
      p->physics.bakeProbeVolume(data, stats, l.toSun, l.sun, cellSize,
                                 raysPerProbe);
  if (!ok) {
    clearProbeVolume();
    return false;
  }
  p->probeData = std::move(data);
  p->probeStats = stats;
  if (p->shared.mutableEngine)
    p->shared.mutableEngine->setProbeVolume(p->probeData);
  return true;
}
void Game::clearProbeVolume() {
  p->probeData = {};
  p->probeStats = {};
  if (p->shared.mutableEngine)
    p->shared.mutableEngine->clearProbeVolume();
}
ProbeVolumeStats Game::probeVolumeStats() const { return p->probeStats; }
const ProbeVolumeData &Game::probeVolumeData() const { return p->probeData; }
void Game::syncProbeVolume(Engine &engine) const {
  if (p->probeData.enabled)
    engine.setProbeVolume(p->probeData);
  else
    engine.clearProbeVolume();
}
bool Game::buildNavMesh(float radius, float height, float climb, float slope,
                        float cell, int tileSizeCells) {
  return p->physics.buildNavMesh(radius, height, climb, slope, cell,
                                 tileSizeCells);
}
void Game::clearNavMesh() { p->physics.clearNavMesh(); }
NavStats Game::navStats() const { return p->physics.navStats(); }
std::vector<glm::dvec3> Game::findPath(glm::dvec3 start, glm::dvec3 goal) const {
  return p->physics.findPath(start, goal);
}
uint32_t Game::addNavObstacleCylinder(glm::dvec3 centerBottom, float radius,
                                      float height) {
  return p->physics.addNavObstacleCylinder(centerBottom, radius, height);
}
uint32_t Game::addNavObstacleBox(glm::dvec3 center, glm::vec3 halfExtents,
                                 float yawDeg) {
  return p->physics.addNavObstacleBox(center, halfExtents, yawDeg);
}
bool Game::removeNavObstacle(uint32_t handle) {
  return p->physics.removeNavObstacle(handle);
}
void Game::clearNavObstacles() { p->physics.clearNavObstacles(); }
void Game::flushNavObstacles() { p->physics.flushNavObstacles(); }
int Game::addNavAgent(entt::entity e, float maxSpeed, float maxAccel,
                      float radius, float height, int avoidanceQuality) {
  glm::dvec3 pos{};
  if (e != entt::null && p->world.entities.valid(e) &&
      p->world.entities.all_of<Transform>(e))
    pos = p->world.entities.get<Transform>(e).position;
  return p->physics.addNavAgent(e, pos, radius, height, maxSpeed, maxAccel,
                                avoidanceQuality);
}
int Game::addNavAgentAt(glm::dvec3 position, entt::entity e, float maxSpeed,
                        float maxAccel, float radius, float height,
                        int avoidanceQuality) {
  return p->physics.addNavAgent(e, position, radius, height, maxSpeed, maxAccel,
                                avoidanceQuality);
}
bool Game::removeNavAgent(int agentId) {
  return p->physics.removeNavAgent(agentId);
}
bool Game::setNavAgentTarget(int agentId, glm::dvec3 target) {
  return p->physics.setNavAgentTarget(agentId, target);
}
bool Game::stopNavAgent(int agentId) {
  return p->physics.stopNavAgent(agentId);
}
bool Game::setNavAgentParams(int agentId, float maxSpeed, float maxAccel) {
  return p->physics.setNavAgentParams(agentId, maxSpeed, maxAccel);
}
CrowdAgentState Game::navAgentState(int agentId) const {
  return p->physics.navAgentState(agentId);
}
void Game::clearNavAgents() { p->physics.clearNavAgents(); }
void Game::stepNav(float dt) { p->physics.stepNav(dt); }
bool Game::hasRagdoll(entt::entity e) const {
  return p->physics.hasRagdoll(e);
}
bool Game::setRagdoll(entt::entity e, bool enabled) {
  return p->physics.setRagdoll(p->world.entities, e, enabled);
}
std::vector<std::string> Game::morphNames(entt::entity e) const {
  std::vector<std::string> out;
  auto *eng = p->shared.engine;
  if (!eng || !p->world.entities.valid(e))
    return out;
  auto *asset = p->world.entities.try_get<AssetRef>(e);
  if (!asset)
    return out;
  std::unordered_set<std::string> seen;
  for (auto mesh : asset->meshes) {
    auto m = eng->morph(mesh);
    if (!m)
      continue;
    for (const auto &name : m->names) {
      if (!name.empty() && seen.insert(name).second)
        out.push_back(name);
    }
  }
  return out;
}
void Game::bindSkin(entt::entity e, std::shared_ptr<const Skin> skin) {
  if (!p->world.entities.valid(e) || !skin)
    return;
  auto &rt = p->world.entities.get_or_emplace<AnimationRuntime>(e);
  rt.managedByResolver = false;
  rt.bindSkin(std::move(skin));
  p->world.entities.get_or_emplace<Animator>(e);
  if (auto *cfg = p->world.entities.try_get<AnimationConfig>(e)) {
    if (!cfg->boneMapping.hasAny() && rt.skin && rt.skin->rig)
      cfg->boneMapping.autoMap(*rt.skin->rig, false);
  }
}
void Game::flushPendingAssets() { p->flushDirtyAssets(); }
const AnimationRuntime *Game::animationRuntime(entt::entity e) const {
  if (!p->world.entities.valid(e))
    return nullptr;
  return p->world.entities.try_get<AnimationRuntime>(e);
}
RootMotionDelta Game::rootMotionDelta(entt::entity e) const {
  if (!p->world.entities.valid(e))
    return {};
  auto *rt = p->world.entities.try_get<AnimationRuntime>(e);
  return rt ? rt->rootMotion.lastDelta : RootMotionDelta{};
}
bool Game::grounded(entt::entity e) const {
  if (!p->world.entities.valid(e))
    return false;
  auto *m = p->world.entities.try_get<Motion>(e);
  return m && m->grounded;
}
std::string Game::consumeSceneLoad() {
  std::string out = std::move(p->shared.pendingSceneLoad);
  p->shared.pendingSceneLoad.clear();
  return out;
}
std::string Game::consumeAsyncSceneLoad() {
  std::string out = std::move(p->shared.pendingAsyncSceneLoad);
  p->shared.pendingAsyncSceneLoad.clear();
  return out;
}
const StoryMap &Game::story() const { return p->shared.story; }
const HudState &Game::hud() const { return p->shared.hud; }
UIContext &Game::ui() { return p->shared.ui; }
const UIContext &Game::ui() const { return p->shared.ui; }
bool Game::isPaused() const { return p->shared.paused; }
void Game::setPaused(bool paused) { p->shared.paused = paused; }
float Game::timeScale() const { return p->shared.timeScale; }
void Game::setTimeScale(float scale) {
  p->shared.timeScale = std::clamp(scale, 0.f, 10.f);
}
bool Game::consumeQuit() {
  bool q = p->shared.quitRequested;
  p->shared.quitRequested = false;
  return q;
}
bool Game::consumeRestart() {
  bool r = p->shared.restartRequested;
  p->shared.restartRequested = false;
  return r;
}
std::optional<bool> Game::cursorVisibleOverride() const {
  return p->shared.cursorVisibleOverride;
}
std::optional<bool> Game::cursorLockedOverride() const {
  return p->shared.cursorLockedOverride;
}
float Game::mouseSensitivity() const { return p->shared.mouseSensitivity; }
const std::map<std::string, std::string> &Game::keyBindings() const {
  return p->shared.settings.bindings;
}
const GameSettings &Game::settings() const { return p->shared.settings; }
void Game::toggleFullscreen() {
  auto &mode = p->shared.settings.windowMode;
  mode = mode == 0 ? int(WindowMode::Borderless) : int(WindowMode::Windowed);
  p->shared.settingsDirty = true;
}
bool Game::consumeSettingsDirty() {
  bool d = p->shared.settingsDirty;
  p->shared.settingsDirty = false;
  return d;
}
void Game::setSettingsVideoModes(const std::vector<VideoMode> &modes) {
  p->shared.videoModes = modes;
}
void Game::setGraphicsPresets(const std::vector<std::string> &presets) {
  p->shared.graphicsPresets = presets;
}
void Game::setAsyncLoadStatus(const AsyncLoadStatus &status) {
  p->shared.asyncStatus = status;
}
const AsyncLoadStatus &Game::asyncLoadStatus() const {
  return p->shared.asyncStatus;
}
const fs::path &Game::projectRoot() const { return p->shared.projectRoot; }
std::string Game::consumeLastKeyPressed() {
  std::string k = std::move(p->shared.lastKeyPressed);
  p->shared.lastKeyPressed.clear();
  return k;
}
void Game::setEnvironmentCallback(
    std::function<void(const GameSettings &)> cb) {
  p->shared.onApplyEnv = std::move(cb);
}
void Game::setEnvState(const Environment &env, float azimuth, float elevation,
                       float strength, float exposure, bool shadows) {
  p->shared.envState.env = env;
  p->shared.envState.azimuth = azimuth;
  p->shared.envState.elevation = elevation;
  p->shared.envState.strength = strength;
  p->shared.envState.exposure = exposure;
  p->shared.envState.shadows = shadows;
}
const EnvState &Game::envState() const { return p->shared.envState; }
void Game::setFullEnvironmentCallback(
    std::function<void(const EnvState &)> cb) {
  p->shared.onApplyFullEnv = std::move(cb);
}
bool Game::consumeEnvDirty() {
  bool d = p->shared.envState.dirty;
  p->shared.envState.dirty = false;
  return d;
}
float Game::lastLuaMs() const { return p->shared.lastLuaMs; }
void Game::copyPersistentStateFrom(const Game &prev) {
  p->shared.allowUnsafeLua = prev.p->shared.allowUnsafeLua;
  p->shared.settings = prev.p->shared.settings;
  p->shared.mouseSensitivity = prev.p->shared.mouseSensitivity;
  p->shared.videoModes = prev.p->shared.videoModes;
  p->shared.graphicsPresets = prev.p->shared.graphicsPresets;
  p->shared.onApplyEnv = prev.p->shared.onApplyEnv;
  p->shared.onApplyFullEnv = prev.p->shared.onApplyFullEnv;
  p->shared.envState = prev.p->shared.envState;
  p->shared.engine = prev.p->shared.engine;
  p->shared.mutableEngine = prev.p->shared.mutableEngine;
  p->shared.autosaveInterval = prev.p->shared.autosaveInterval;
  p->shared.autosaveMaxSlots = prev.p->shared.autosaveMaxSlots;
  p->shared.autosaveIndex = prev.p->shared.autosaveIndex;
}
void Game::selectChoice(int indexOneBased) { p->selectChoice(indexOneBased); }

void applyEnvSettings(const GameSettings &s, Environment &env, float &exposure,
                      bool &shadows) {
  exposure = s.exposure;
  shadows = s.shadows;
  env.bloom = s.bloom;
  env.bloomIntensity = s.bloomIntensity;
  env.fxaa = s.fxaa;
  env.motionBlur = s.motionBlur;
  env.autoExposure = s.autoExposure;
  env.toneMap = ToneMap(std::clamp(s.toneMap, 0, 4));
  env.vignette = s.vignette;
  env.grain = s.grain;
  env.chromaticAberration = s.chromaticAberration;
  env.sharpen = s.sharpen;
  env.dofBlur = s.dofBlur;
  env.godRays = s.godRays;
  env.lensFlare = s.lensFlare;
  env.contrast = s.contrast;
  env.saturation = s.saturation;
  env.gamma = s.gamma;
}

bool applyGameSettings(Engine &engine, Game &game, bool allowWindowChanges,
                       int *outFpsLimit) {
  if (!game.consumeSettingsDirty())
    return false;
  const auto &s = game.settings();
  engine.setVsync(s.vsync);
  if (outFpsLimit)
    *outFpsLimit = s.fpsLimit;
  if (allowWindowChanges) {
    auto mode = WindowMode(std::clamp(s.windowMode, 0, 2));
    if (mode != engine.windowMode())
      engine.setWindowMode(mode, s.width, s.height);
    else if (mode == WindowMode::Windowed && s.width >= 640 && s.height >= 360)
      engine.resize(s.width, s.height);
  }
  return true;
}

bool pollAsyncSceneLoad(Engine &engine, std::unique_ptr<Game> &game,
                        std::vector<Mesh> &ownedMeshes, Input &input,
                        const fs::path &projectDir, const fs::path &storage,
                        bool hotReload, const Logger &logger,
                        Project &outProject, fs::path &outResolved) {
  if (!game)
    return false;
  auto req = game->consumeAsyncSceneLoad();
  if (!req.empty() && !game->p->asyncJob) {
    auto resolved = resolveProjectPath(projectDir, projectDir, req);
    if (resolved.empty()) {
      AsyncLoadStatus st{false, 0.f, "Ошибка", "Scene not found: " + req, req};
      game->setAsyncLoadStatus(st);
      if (logger)
        logger("load_scene_async: " + st.error);
      return false;
    }
    auto jobPtr = std::make_unique<AsyncSceneJob>();
    jobPtr->progress = 0.05f;
    jobPtr->status = "Чтение сцены...";
    jobPtr->resolved = resolved;
    jobPtr->releaseMesh = [&engine](Mesh m) { engine.release(m); };
    AsyncSceneJob *job = jobPtr.get();
    game->p->asyncJob = std::move(jobPtr);
    game->setAsyncLoadStatus({true, 0.05f, job->status, "", req});
    job->worker = std::async(std::launch::async, [job, resolved]() {
      try {
        Project np = readProject(resolved);
        if (job->cancelled) {
          job->finished = true;
          return;
        }
        size_t totalModels = 0;
        for (const auto &o : np.objects)
          if (!o.source.empty())
            ++totalModels;
        std::vector<std::pair<size_t, std::vector<MeshData>>> decoded;
        size_t done = 0;
        for (size_t i = 0; i < np.objects.size(); ++i) {
          if (job->cancelled) {
            job->finished = true;
            return;
          }
          if (np.objects[i].source.empty())
            continue;
          {
            std::lock_guard lock(job->mtx);
            job->status = "Загрузка моделей (" + std::to_string(done + 1) + "/" +
                          std::to_string(totalModels) + ")...";
          }
          decoded.emplace_back(i, loadGltf(np.objects[i].source));
          ++done;
          job->progress = 0.1f + 0.65f * (float(done) / float(std::max<size_t>(1, totalModels)));
        }
        if (job->cancelled) {
          job->finished = true;
          return;
        }
        {
          std::lock_guard lock(job->mtx);
          job->project = std::move(np);
          job->decoded = std::move(decoded);
          job->status = "Загрузка на GPU...";
        }
        job->progress = 0.78f;
      } catch (const std::exception &e) {
        std::lock_guard lock(job->mtx);
        job->error = e.what();
        job->status = "Ошибка загрузки";
      }
      job->finished = true;
    });
  }
  auto *job = game->p->asyncJob.get();
  if (!job)
    return false;
  if (!job->finished) {
    std::lock_guard lock(job->mtx);
    game->setAsyncLoadStatus(
        {true, job->progress.load(), job->status, job->error,
         utf(job->resolved.filename())});
    return false;
  }
  if (job->worker.valid())
    job->worker.get();
  if (!job->error.empty()) {
    AsyncLoadStatus st{false, 0.f, job->status, job->error,
                       utf(job->resolved.filename())};
    game->setAsyncLoadStatus(st);
    if (logger)
      logger("load_scene_async failed: " + job->error);
    game->p->asyncJob.reset();
    return false;
  }
  // Time-sliced GPU upload aligned with AssetLoader budget (always >= 1 item).
  const auto uploadStart = std::chrono::steady_clock::now();
  unsigned uploadedThisFrame = 0;
  while (job->uploadCursor < job->decoded.size()) {
    if (uploadedThisFrame > 0) {
      if (uploadedThisFrame >= kDefaultAssetUploadsPerFrame)
        break;
      const double elapsedMs =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - uploadStart)
              .count();
      if (elapsedMs >= kDefaultAssetUploadBudgetMs)
        break;
    }
    auto &[objIdx, parts] = job->decoded[job->uploadCursor];
    auto &o = job->project.objects[objIdx];
    o.meshes = engine.uploadAsset(o.source, parts);
    job->uploadedMeshes.insert(job->uploadedMeshes.end(), o.meshes.begin(),
                               o.meshes.end());
    ++job->uploadCursor;
    ++uploadedThisFrame;
    float p = 0.78f + 0.20f * (float(job->uploadCursor) /
                               float(std::max<size_t>(1, job->decoded.size())));
    game->setAsyncLoadStatus({true, p, "Загрузка на GPU...", "",
                              utf(job->resolved.filename())});
  }
  if (job->uploadCursor < job->decoded.size())
    return false;

  // All done: swap scene atomically preserving story & settings!
  StoryMap savedStory = game->story();
  const bool unsafeLua = game->allowUnsafeLua();
  Project np = std::move(job->project);
  fs::path res = std::move(job->resolved);
  std::vector<Mesh> nextMeshes = std::move(job->uploadedMeshes);
  job->uploadedMeshes.clear();
  job->releaseMesh = {};
  job->decoded.clear();
  game->p->asyncJob.reset();

  auto prevGame = std::move(game);
  game = std::make_unique<Game>(std::move(np.objects), np.camera, logger,
                                storage, hotReload, projectDir,
                                std::move(savedStory), unsafeLua);
  game->copyPersistentStateFrom(*prevGame);
  game->bindRenderEngine(engine);
  game->setAsyncLoadStatus({false, 1.f, "Готово", "", utf(res.filename())});
  for (auto mesh : ownedMeshes)
    engine.release(mesh);
  ownedMeshes = std::move(nextMeshes);
  input = Input{};
  outProject = std::move(np);
  outResolved = std::move(res);
  if (logger)
    logger("Async loaded scene: " + utf(outResolved.filename()));
  return true;
}
} // namespace fr
