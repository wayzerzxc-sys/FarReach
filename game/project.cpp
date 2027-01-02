#include "reflect_json.hpp"
#include <Game.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <json.hpp>
#include <map>
#include <objbase.h>
#include <set>
namespace fr {
std::string newGuid() {
  GUID id{};
  if (FAILED(CoCreateGuid(&id)))
    throw std::runtime_error("GUID allocation failed");
  wchar_t text[40]{};
  StringFromGUID2(id, text, 40);
  std::string value;
  for (int i = 1; i <= 36; i++)
    value.push_back(char(text[i]));
  return value;
}
namespace {
using Json = nlohmann::json;
template <class V> Json xyz(const V &v) { return {v.x, v.y, v.z}; }
template <class V = glm::vec3> V vec(const Json &j) {
  using T = typename V::value_type;
  return {j.at(0).get<T>(), j.at(1).get<T>(), j.at(2).get<T>()};
}
Json read(const fs::path &path) {
  std::ifstream in(path);
  if (!in)
    throw std::runtime_error("Cannot read " + utf(path));
  return Json::parse(in);
}
void write(const fs::path &path, const Json &j) {
  auto data = j.dump(2);
  if (fs::is_regular_file(path) && fs::file_size(path) == data.size()) {
    std::ifstream existing(path, std::ios::binary);
    if (std::string((std::istreambuf_iterator<char>(existing)), {}) == data)
      return;
  }
  fs::path temp = path;
  temp += ".tmp-" + newGuid();
  std::ofstream out(temp, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << data;
  out.close();
  fs::rename(temp, path);
}
fs::path resolve(const fs::path &dir, const std::string &file) {
  return file.empty() ? fs::path{}
                      : (dir / fs::u8path(file)).lexically_normal();
}
std::string decode(const std::string &uri) {
  std::string path;
  for (size_t i = 0; i < uri.size(); i++) {
    if (uri[i] == '%' && i + 2 < uri.size()) {
      path.push_back(char(std::stoi(uri.substr(i + 1, 2), nullptr, 16)));
      i += 2;
    } else
      path.push_back(uri[i]);
  }
  return path;
}
std::string lowerExt(const fs::path &p) {
  auto ext = utf(p.extension());
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return ext;
}
bool gltfHasExternalDeps(const fs::path &src) {
  auto ext = lowerExt(src);
  Json doc;
  if (ext == ".glb") {
    std::ifstream in(src, std::ios::binary);
    uint32_t h[5]{};
    if (!in.read(reinterpret_cast<char *>(h), 20) || h[0] != 0x46546c67 ||
        h[3] > fs::file_size(src) - 20)
      return false;
    std::string text(h[3], ' ');
    in.read(text.data(), text.size());
    doc = Json::parse(text, nullptr, false);
  } else if (ext == ".gltf") {
    std::ifstream in(src);
    if (!in)
      return false;
    doc = Json::parse(in, nullptr, false);
  } else {
    return false;
  }
  if (!doc.is_object())
    return false;
  for (auto key : {"buffers", "images"}) {
    if (!doc.contains(key) || !doc.at(key).is_array())
      continue;
    for (const auto &item : doc.at(key)) {
      if (!item.is_object())
        continue;
      auto uri = item.value("uri", std::string{});
      if (!uri.empty() && !uri.starts_with("data:"))
        return true;
    }
  }
  return false;
}
fs::path uniqueAssetPath(const fs::path &folder, const fs::path &filename) {
  std::error_code ec;
  fs::path dest = folder / filename;
  if (!fs::exists(dest, ec))
    return dest;
  auto stem = utf(filename.stem());
  auto ext = utf(filename.extension());
  for (int n = 1; n < 10000; ++n) {
    fs::path cand = folder / fs::u8path(stem + "_" + std::to_string(n) + ext);
    if (!fs::exists(cand, ec))
      return cand;
  }
  return folder / fs::u8path(stem + "_" + newGuid() + ext);
}
fs::path uniqueSubdir(const fs::path &folder, const fs::path &stem) {
  std::error_code ec;
  fs::path dest = folder / stem;
  if (!fs::exists(dest, ec))
    return dest;
  auto s = utf(stem);
  for (int n = 1; n < 10000; ++n) {
    fs::path cand = folder / fs::u8path(s + "_" + std::to_string(n));
    if (!fs::exists(cand, ec))
      return cand;
  }
  return folder / fs::u8path(s + "_" + newGuid());
}
// Rebase external glTF dependencies without copying unrelated project files.
void bundleModel(const fs::path &src, const fs::path &dst) {
  bool binary = lowerExt(src) == ".glb";
  Json doc;
  std::vector<char> tail;
  if (binary) {
    std::ifstream in(src, std::ios::binary);
    uint32_t h[5]{};
    if (!in.read(reinterpret_cast<char *>(h), 20) || h[0] != 0x46546c67 ||
        h[3] > fs::file_size(src) - 20)
      throw std::runtime_error("Invalid GLB");
    std::string text(h[3], ' ');
    in.read(text.data(), text.size());
    doc = Json::parse(text);
    tail.assign(std::istreambuf_iterator<char>(in), {});
  } else
    doc = read(src);
  int id = 0;
  for (auto key : {"buffers", "images"})
    if (doc.contains(key))
      for (auto &item : doc.at(key)) {
        auto uri = item.value("uri", std::string{});
        if (uri.empty() || uri.starts_with("data:"))
          continue;
        auto file = src.parent_path() / fs::u8path(decode(uri));
        auto name = "resource" + std::to_string(id++) + utf(file.extension());
        fs::copy_file(file, dst.parent_path() / fs::u8path(name));
        item["uri"] = name;
      }
  if (!binary) {
    write(dst, doc);
    return;
  }
  auto text = doc.dump();
  while (text.size() % 4)
    text += ' ';
  uint32_t header[] = {0x46546c67, 2, uint32_t(20 + text.size() + tail.size()),
                       uint32_t(text.size()), 0x4e4f534a};
  std::ofstream out(dst, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out.write(reinterpret_cast<char *>(header), 20);
  out << text;
  if (!tail.empty())
    out.write(tail.data(), tail.size());
  out.close();
}
} // namespace
void ensureProjectLayout(const fs::path &projectDir) {
  for (const char *rel : {"Assets/Models", "Assets/Textures", "Assets/Audio",
                          "Assets/Scripts", "Assets/Configs", "Assets/Presets",
                          "Scenes", "Builds", ".farreach"})
    fs::create_directories(projectDir / fs::u8path(rel));
}
fs::path assetCategoryDir(const fs::path &projectDir, const fs::path &source) {
  auto ext = lowerExt(source);
  if (ext == ".glb" || ext == ".gltf")
    return projectDir / "Assets" / "Models";
  if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" ||
      ext == ".bmp" || ext == ".webp" || ext == ".hdr")
    return projectDir / "Assets" / "Textures";
  if (ext == ".wav" || ext == ".ogg" || ext == ".mp3")
    return projectDir / "Assets" / "Audio";
  if (ext == ".lua")
    return projectDir / "Assets" / "Scripts";
  if (ext == ".json")
    return projectDir / "Assets" / "Configs";
  return projectDir / "Assets";
}
fs::path projectAutosavePath(const fs::path &projectFile) {
  auto p = projectFile.parent_path() / ".farreach" / projectFile.filename();
  p += ".autosave";
  return p;
}
fs::path legacyProjectAutosavePath(const fs::path &projectFile) {
  auto p = projectFile;
  p += ".autosave";
  return p;
}
fs::path findProjectAutosave(const fs::path &projectFile) {
  std::error_code ec;
  auto preferred = projectAutosavePath(projectFile);
  if (fs::is_regular_file(preferred, ec))
    return preferred;
  ec.clear();
  auto legacy = legacyProjectAutosavePath(projectFile);
  if (fs::is_regular_file(legacy, ec))
    return legacy;
  return {};
}
fs::path localAsset(const fs::path &directory, const fs::path &source) {
  if (source.empty())
    return {};
  std::error_code ec;
  fs::path canonSrc = fs::weakly_canonical(source, ec);
  fs::path canonDir = ec ? fs::path{} : fs::weakly_canonical(directory, ec);
  if (!ec && !canonSrc.empty() && !canonDir.empty()) {
    auto rel = fs::relative(canonSrc, canonDir, ec);
    if (!ec && !rel.empty() && !rel.is_absolute() && *rel.begin() != "..")
      return fs::absolute(source);
  }
  auto folder = assetCategoryDir(directory, source);
  auto ext = lowerExt(source);
  bool isModel = (ext == ".glb" || ext == ".gltf");
  if (isModel && gltfHasExternalDeps(source)) {
    folder = uniqueSubdir(folder, source.stem());
    fs::create_directories(folder);
    auto dest = folder / source.filename();
    bundleModel(source, dest);
    return dest;
  }
  fs::create_directories(folder);
  auto dest = uniqueAssetPath(folder, source.filename());
  if (isModel)
    bundleModel(source, dest);
  else
    fs::copy_file(source, dest);
  return dest;
}
namespace {
Json asset(const fs::path &base, const fs::path &source) {
  if (source.empty())
    return "";
  if (source.is_relative())
    return utf(source);
  auto rel = fs::relative(source, base);
  if (rel.empty() || *rel.begin() == "..")
    return utf(source);
  return utf(rel);
}
std::string resourceId(const fs::path &base, const fs::path &source) {
  if (source.empty() || source.is_relative() || !fs::is_regular_file(source))
    return {};
  auto rel = fs::relative(source, base);
  if (rel.empty() || *rel.begin() == "..")
    return {};
  auto meta = source;
  meta += ".frmeta";
  if (fs::exists(meta))
    return read(meta).at("guid").get<std::string>();
  auto id = newGuid();
  write(meta, Json{{"guid", id}});
  return id;
}
} // namespace
namespace {
Json envToJson(const Environment &e) {
  return {{"skyColor", xyz(e.skyColor)},
          {"zenithColor", xyz(e.zenithColor)},
          {"horizonColor", xyz(e.horizonColor)},
          {"sunColor", xyz(e.sunColor)},
          {"groundColor", xyz(e.groundColor)},
          {"groundStyle", int(e.groundStyle)},
          {"groundRoughness", e.groundRoughness},
          {"groundWetness", e.groundWetness},
          {"gridOpacity", e.gridOpacity},
          {"cloudCoverage", e.cloudCoverage},
          {"cloudSpeed", e.cloudSpeed},
          {"cloudScale", e.cloudScale},
          {"cloudAltitude", e.cloudAltitude},
          {"cloudThickness", e.cloudThickness},
          {"cloudWindAngle", e.cloudWindAngle},
          {"cloudColor", xyz(e.cloudColor)},
          {"cloudGlow", e.cloudGlow},
          {"sunSize", e.sunSize},
          {"sunGlow", e.sunGlow},
          {"horizonSharpness", e.horizonSharpness},
          {"mountains", e.mountains},
          {"mountainDetail", e.mountainDetail},
          {"mountainColor", xyz(e.mountainColor)},
          {"skyAmbient", e.skyAmbient},
          {"starsDensity", e.starsDensity},
          {"starsBrightness", e.starsBrightness},
          {"starsSize", e.starsSize},
          {"starsTwinkle", e.starsTwinkle},
          {"milkyWayIntensity", e.milkyWayIntensity},
          {"nebulaIntensity", e.nebulaIntensity},
          {"nebulaColorA", xyz(e.nebulaColorA)},
          {"nebulaColorB", xyz(e.nebulaColorB)},
          {"auroraIntensity", e.auroraIntensity},
          {"auroraSpeed", e.auroraSpeed},
          {"auroraHeight", e.auroraHeight},
          {"auroraFold", e.auroraFold},
          {"auroraColorA", xyz(e.auroraColorA)},
          {"auroraColorB", xyz(e.auroraColorB)},
          {"lightningIntensity", e.lightningIntensity},
          {"shootingStars", e.shootingStars},
          {"body2Enabled", e.body2Enabled},
          {"body2Azimuth", e.body2Azimuth},
          {"body2Elevation", e.body2Elevation},
          {"body2Size", e.body2Size},
          {"body2Glow", e.body2Glow},
          {"body2Crater", e.body2Crater},
          {"body2Ring", e.body2Ring},
          {"body2Color", xyz(e.body2Color)},
          {"fogColor", xyz(e.fogColor)},
          {"fogDensity", e.fogDensity},
          {"fogHeight", e.fogHeight},
          {"fogStart", e.fogStart},
          {"bloom", e.bloom},
          {"bloomThreshold", e.bloomThreshold},
          {"bloomIntensity", e.bloomIntensity},
          {"bloomScatter", e.bloomScatter},
          {"toneMap", int(e.toneMap)},
          {"contrast", e.contrast},
          {"saturation", e.saturation},
          {"temperature", e.temperature},
          {"tint", e.tint},
          {"gamma", e.gamma},
          {"lift", xyz(e.lift)},
          {"gain", xyz(e.gain)},
          {"godRays", e.godRays},
          {"godRaysDecay", e.godRaysDecay},
          {"vignette", e.vignette},
          {"vignetteSoftness", e.vignetteSoftness},
          {"vignetteColor", xyz(e.vignetteColor)},
          {"grain", e.grain},
          {"chromaticAberration", e.chromaticAberration},
          {"sharpen", e.sharpen},
          {"msaa4x", e.msaa4x},
          {"fxaa", e.fxaa},
          {"scanlines", e.scanlines},
          {"dofFocus", e.dofFocus},
          {"dofBlur", e.dofBlur},
          {"shadowTint", xyz(e.shadowTint)},
          {"highlightTint", xyz(e.highlightTint)},
          {"splitBalance", e.splitBalance},
          {"emissiveBoost", e.emissiveBoost},
          {"lensFlare", e.lensFlare},
          {"lensGhosts", e.lensGhosts},
          {"lensStreak", e.lensStreak},
          {"motionBlur", e.motionBlur},
          {"motionBlurMax", e.motionBlurMax},
          {"autoExposure", e.autoExposure},
          {"adaptKey", e.adaptKey},
          {"adaptMin", e.adaptMin},
          {"adaptMax", e.adaptMax},
          {"adaptSpeedUp", e.adaptSpeedUp},
          {"adaptSpeedDown", e.adaptSpeedDown},
          {"shadowCascades", e.shadowCascades},
          {"shadowResolution", e.shadowResolution},
          {"shadowSplitLambda", e.shadowSplitLambda},
          {"iblIntensity", e.iblIntensity},
          {"aoEnabled", e.aoEnabled},
          {"aoIntensity", e.aoIntensity},
          {"aoRadius", e.aoRadius},
          {"aoPower", e.aoPower}};
}
void envFromJson(const Json &ej, Environment &e) {
  auto gv = [&](const char *k, glm::vec3 def) {
    return ej.contains(k) ? vec(ej.at(k)) : def;
  };
  e.skyColor = gv("skyColor", e.skyColor);
  e.zenithColor = gv("zenithColor", e.zenithColor);
  e.horizonColor = gv("horizonColor", e.horizonColor);
  e.sunColor = gv("sunColor", e.sunColor);
  e.groundColor = gv("groundColor", e.groundColor);
  e.groundStyle =
      GroundStyle(std::clamp(ej.value("groundStyle", int(e.groundStyle)), 0, 4));
  e.groundRoughness = ej.value("groundRoughness", e.groundRoughness);
  e.groundWetness = ej.value("groundWetness", e.groundWetness);
  e.gridOpacity = ej.value("gridOpacity", e.gridOpacity);
  e.cloudCoverage = ej.value("cloudCoverage", e.cloudCoverage);
  e.cloudSpeed = ej.value("cloudSpeed", e.cloudSpeed);
  e.cloudScale = ej.value("cloudScale", e.cloudScale);
  e.cloudAltitude = ej.value("cloudAltitude", e.cloudAltitude);
  e.cloudThickness = ej.value("cloudThickness", e.cloudThickness);
  e.cloudWindAngle = ej.value("cloudWindAngle", e.cloudWindAngle);
  e.cloudColor = gv("cloudColor", e.cloudColor);
  e.cloudGlow = ej.value("cloudGlow", e.cloudGlow);
  e.sunSize = ej.value("sunSize", e.sunSize);
  e.sunGlow = ej.value("sunGlow", e.sunGlow);
  e.horizonSharpness = ej.value("horizonSharpness", e.horizonSharpness);
  e.mountains = ej.value("mountains", e.mountains);
  e.mountainDetail = ej.value("mountainDetail", e.mountainDetail);
  e.mountainColor = gv("mountainColor", e.mountainColor);
  e.skyAmbient = ej.value("skyAmbient", e.skyAmbient);
  e.starsDensity = ej.value("starsDensity", e.starsDensity);
  e.starsBrightness = ej.value("starsBrightness", e.starsBrightness);
  e.starsSize = ej.value("starsSize", e.starsSize);
  e.starsTwinkle = ej.value("starsTwinkle", e.starsTwinkle);
  e.milkyWayIntensity = ej.value("milkyWayIntensity", e.milkyWayIntensity);
  e.nebulaIntensity = ej.value("nebulaIntensity", e.nebulaIntensity);
  e.nebulaColorA = gv("nebulaColorA", e.nebulaColorA);
  e.nebulaColorB = gv("nebulaColorB", e.nebulaColorB);
  e.auroraIntensity = ej.value("auroraIntensity", e.auroraIntensity);
  e.auroraSpeed = ej.value("auroraSpeed", e.auroraSpeed);
  e.auroraHeight = ej.value("auroraHeight", e.auroraHeight);
  e.auroraFold = ej.value("auroraFold", e.auroraFold);
  e.auroraColorA = gv("auroraColorA", e.auroraColorA);
  e.auroraColorB = gv("auroraColorB", e.auroraColorB);
  e.lightningIntensity = ej.value("lightningIntensity", e.lightningIntensity);
  e.shootingStars = ej.value("shootingStars", e.shootingStars);
  e.body2Enabled = ej.value("body2Enabled", e.body2Enabled);
  e.body2Azimuth = ej.value("body2Azimuth", e.body2Azimuth);
  e.body2Elevation = ej.value("body2Elevation", e.body2Elevation);
  e.body2Size = ej.value("body2Size", e.body2Size);
  e.body2Glow = ej.value("body2Glow", e.body2Glow);
  e.body2Crater = ej.value("body2Crater", e.body2Crater);
  e.body2Ring = ej.value("body2Ring", e.body2Ring);
  e.body2Color = gv("body2Color", e.body2Color);
  e.fogColor = gv("fogColor", e.fogColor);
  e.fogDensity = ej.value("fogDensity", e.fogDensity);
  e.fogHeight = ej.value("fogHeight", e.fogHeight);
  e.fogStart = ej.value("fogStart", e.fogStart);
  e.bloom = ej.value("bloom", e.bloom);
  e.bloomThreshold = ej.value("bloomThreshold", e.bloomThreshold);
  e.bloomIntensity = ej.value("bloomIntensity", e.bloomIntensity);
  e.bloomScatter = ej.value("bloomScatter", e.bloomScatter);
  e.toneMap = ToneMap(std::clamp(ej.value("toneMap", int(e.toneMap)), 0, 4));
  e.contrast = ej.value("contrast", e.contrast);
  e.saturation = ej.value("saturation", e.saturation);
  e.temperature = ej.value("temperature", e.temperature);
  e.tint = ej.value("tint", e.tint);
  e.gamma = ej.value("gamma", e.gamma);
  e.lift = gv("lift", e.lift);
  e.gain = gv("gain", e.gain);
  e.godRays = ej.value("godRays", e.godRays);
  e.godRaysDecay = ej.value("godRaysDecay", e.godRaysDecay);
  e.vignette = ej.value("vignette", e.vignette);
  e.vignetteSoftness = ej.value("vignetteSoftness", e.vignetteSoftness);
  e.vignetteColor = gv("vignetteColor", e.vignetteColor);
  e.grain = ej.value("grain", e.grain);
  e.chromaticAberration =
      ej.value("chromaticAberration", e.chromaticAberration);
  e.sharpen = ej.value("sharpen", e.sharpen);
  e.msaa4x = ej.value("msaa4x", e.msaa4x);
  e.fxaa = ej.value("fxaa", e.fxaa);
  e.scanlines = ej.value("scanlines", e.scanlines);
  e.dofFocus = ej.value("dofFocus", e.dofFocus);
  e.dofBlur = ej.value("dofBlur", e.dofBlur);
  e.shadowTint = gv("shadowTint", e.shadowTint);
  e.highlightTint = gv("highlightTint", e.highlightTint);
  e.splitBalance = ej.value("splitBalance", e.splitBalance);
  e.emissiveBoost = ej.value("emissiveBoost", e.emissiveBoost);
  e.lensFlare = ej.value("lensFlare", e.lensFlare);
  e.lensGhosts = ej.value("lensGhosts", e.lensGhosts);
  e.lensStreak = ej.value("lensStreak", e.lensStreak);
  e.motionBlur = ej.value("motionBlur", e.motionBlur);
  e.motionBlurMax = ej.value("motionBlurMax", e.motionBlurMax);
  e.autoExposure = ej.value("autoExposure", e.autoExposure);
  e.adaptKey = ej.value("adaptKey", e.adaptKey);
  e.adaptMin = ej.value("adaptMin", e.adaptMin);
  e.adaptMax = ej.value("adaptMax", e.adaptMax);
  e.adaptSpeedUp = ej.value("adaptSpeedUp", e.adaptSpeedUp);
  e.adaptSpeedDown = ej.value("adaptSpeedDown", e.adaptSpeedDown);
  e.shadowCascades = std::clamp(ej.value("shadowCascades", e.shadowCascades), 1, 3);
  e.shadowResolution = std::clamp(ej.value("shadowResolution", e.shadowResolution), 256, 4096);
  e.shadowSplitLambda = std::clamp(ej.value("shadowSplitLambda", e.shadowSplitLambda), 0.f, 1.f);
  e.iblIntensity = std::max(0.f, ej.value("iblIntensity", e.iblIntensity));
  e.aoEnabled = ej.value("aoEnabled", e.aoEnabled);
  e.aoIntensity = std::clamp(ej.value("aoIntensity", e.aoIntensity), 0.f, 2.f);
  e.aoRadius = std::clamp(ej.value("aoRadius", e.aoRadius), 0.05f, 5.f);
  e.aoPower = std::clamp(ej.value("aoPower", e.aoPower), 0.25f, 4.f);
}
} // namespace
void saveUserPreset(const fs::path &file, const Project &p) {
  fs::create_directories(file.parent_path());
  Json doc = {{"sun", {p.azimuth, p.elevation, p.strength}},
              {"exposure", p.exposure},
              {"shadows", p.shadows},
              {"environment", envToJson(p.env)}};
  write(file, doc);
}
void loadUserPreset(const fs::path &file, Project &p) {
  auto d = read(file);
  if (d.contains("sun")) {
    auto sun = vec(d.at("sun"));
    p.azimuth = sun.x;
    p.elevation = sun.y;
    p.strength = sun.z;
  }
  p.exposure = d.value("exposure", p.exposure);
  p.shadows = d.value("shadows", p.shadows);
  if (d.contains("environment"))
    envFromJson(d.at("environment"), p.env);
}
std::vector<StylePreset> loadStylePresets(const fs::path &dir) {
  std::vector<StylePreset> list;
  std::error_code ec;
  if (!fs::is_directory(dir, ec))
    return list;
  std::vector<fs::path> files;
  for (auto &entry : fs::directory_iterator(dir, ec))
    if (entry.path().extension() == ".json")
      files.push_back(entry.path());
  std::sort(files.begin(), files.end());
  for (auto &file : files) {
    auto d = read(file);
    StylePreset sp{};
    sp.name = d.value("name", utf(file.stem()));
    sp.azimuth = -177;
    sp.elevation = 14;
    sp.strength = 4.5f;
    sp.exposure = 1.f;
    if (d.contains("sun")) {
      auto sun = vec(d.at("sun"));
      sp.azimuth = sun.x;
      sp.elevation = sun.y;
      sp.strength = sun.z;
    }
    sp.exposure = d.value("exposure", sp.exposure);
    sp.shadows = d.value("shadows", sp.shadows);
    if (d.contains("environment"))
      envFromJson(d.at("environment"), sp.env);
    list.push_back(std::move(sp));
  }
  return list;
}
void writeProject(const fs::path &file, const Project &p) {
  auto dir = fs::absolute(file).parent_path();
  Json envJson = envToJson(p.env);
  Json doc = {{"version", 1},
              {"guid", p.guid},
              {"title", p.title},
              {"width", p.width},
              {"height", p.height},
              {"vsync", p.vsync},
              {"autosave", p.autosave},
              {"camera", xyz(p.camera.position)},
              {"view", {p.yaw, p.pitch, p.camera.verticalFov}},
              {"nearPlane", p.camera.nearPlane},
              {"sun", {p.azimuth, p.elevation, p.strength}},
              {"exposure", p.exposure},
              {"shadows", p.shadows},
              {"runtimeGrid", p.runtimeGrid},
              {"preset", p.preset},
              {"environment", envJson},
              {"objects", Json::array()}};
  for (auto &o : p.objects) {
    Json animCfgJson;
    if (!o.animConfig.isDefault()) {
      const auto &ac = o.animConfig;
      Json bm = Json::object();
      for (int i = 0; i < int(HumanoidBone::Count); ++i) {
        const auto &n = ac.boneMapping.names[size_t(i)];
        if (!n.empty())
          bm[humanoidBoneKey(HumanoidBone(i))] = n;
      }
      Json iks = Json::array();
      for (const auto &c : ac.ikConstraints) {
        Json j = {{"id", c.id},
                  {"type", int(c.type)},
                  {"enabled", c.enabled},
                  {"weight", c.weight},
                  {"smoothSpeed", c.smoothSpeed},
                  {"space", int(c.space)},
                  {"root", c.rootBone},
                  {"mid", c.midBone},
                  {"tip", c.tipBone},
                  {"bones", c.bones},
                  {"boneWeights", c.boneWeights},
                  {"targetPos", xyz(c.targetPos)},
                  {"targetRot", xyz(c.targetRotDeg)},
                  {"useTargetRot", c.useTargetRotation},
                  {"targetEntity", c.targetEntityGuid},
                  {"targetLocalOffset", xyz(c.targetLocalOffset)},
                  {"targetLocalRot", xyz(c.targetLocalRotDeg)},
                  {"pole", xyz(c.poleVector)},
                  {"usePole", c.usePole},
                  {"poleWorld", c.poleWorldSpace},
                  {"stretch", c.allowStretch},
                  {"maxStretch", c.maxStretch},
                  {"tolerance", c.tolerance},
                  {"maxIterations", c.maxIterations},
                  {"maxYaw", c.maxYawDeg},
                  {"maxPitch", c.maxPitchDeg},
                  {"forward", xyz(c.localForward)},
                  {"up", xyz(c.localUp)}};
        Json lim = Json::array();
        for (const auto &l : c.jointLimits)
          lim.push_back(l.maxAngleDeg);
        j["jointLimits"] = lim;
        iks.push_back(std::move(j));
      }
      Json phases = Json::array();
      for (const auto &ph : ac.footPlacement.contactPhases)
        phases.push_back({{"clip", ph.clip},
                          {"start", ph.startNorm},
                          {"end", ph.endNorm},
                          {"left", ph.left}});
      Json socks = Json::array();
      for (const auto &s : ac.sockets)
        socks.push_back({{"name", s.name},
                         {"bone", s.boneName},
                         {"offset", xyz(s.localOffset)},
                         {"rotation", xyz(s.localRotationDeg)},
                         {"scale", s.localScale}});
      Json evs = Json::array();
      for (const auto &ev : ac.events)
        evs.push_back({{"clip", ev.clip},
                       {"time", ev.time},
                       {"name", ev.name},
                       {"payload", ev.payload}});
      animCfgJson = {
          {"rootMotion", {{"enabled", ac.rootMotion.enabled},
                          {"mode", int(ac.rootMotion.mode)},
                          {"bone", ac.rootMotion.boneName},
                          {"x", ac.rootMotion.extractX},
                          {"y", ac.rootMotion.extractY},
                          {"z", ac.rootMotion.extractZ},
                          {"rotation", ac.rootMotion.extractRotation},
                          {"weight", ac.rootMotion.weight}}},
          {"boneMapping", std::move(bm)},
          {"ik", std::move(iks)},
          {"footPlacement",
           {{"enabled", ac.footPlacement.enabled},
            {"pelvis", ac.footPlacement.pelvisBone},
            {"left",
             {ac.footPlacement.leftUpperLeg, ac.footPlacement.leftLowerLeg,
              ac.footPlacement.leftFoot}},
            {"right",
             {ac.footPlacement.rightUpperLeg, ac.footPlacement.rightLowerLeg,
              ac.footPlacement.rightFoot}},
            {"rayLength", ac.footPlacement.rayLength},
            {"rayAbove", ac.footPlacement.rayHeightAbove},
            {"footOffset", ac.footPlacement.footOffset},
            {"smoothing", ac.footPlacement.smoothing},
            {"maxPelvisDrop", ac.footPlacement.maxPelvisDrop},
            {"maxPelvisLift", ac.footPlacement.maxPelvisLift},
            {"maxFootTilt", ac.footPlacement.maxFootTiltDeg},
            {"kneePole", xyz(ac.footPlacement.kneePoleDir)},
            {"footLocking", ac.footPlacement.footLocking},
            {"lockBreakDist", ac.footPlacement.lockBreakDistance},
            {"weight", ac.footPlacement.weight},
            {"phases", std::move(phases)}}},
          {"sockets", std::move(socks)},
          {"events", std::move(evs)},
          {"lod", {{"enabled", ac.lod.enabled},
                   {"ikHalfRate", ac.lod.ikHalfRateDistance},
                   {"ikDisable", ac.lod.ikDisableDistance},
                   {"poseThrottle", ac.lod.poseThrottleDistance}}},
          {"attachTarget", ac.attachTargetGuid},
          {"attachSocket", ac.attachSocketName}};
    }
    Json objJson = {{"name", o.name},
                    {"model", asset(dir, o.source)},
                    {"modelGuid", resourceId(dir, o.source)},
                    {"scriptGuid", resourceId(dir, o.script)},
                    {"guid", o.guid},
                    {"parent", o.parentGuid},
                    {"tag", o.tag},
                    {"params", o.parameters},
                    {"trigger", o.trigger},
                    {"collider", int(o.collider)},
                    {"lua", asset(dir, o.script)},
                    {"position", xyz(o.pos)},
                    {"angles", xyz(o.angles)},
                    {"scale", xyz(o.scale)},
                    {"spin", o.spin},
                    {"animation", {{"clip",o.animation.current.clip},
                                   {"loop",o.animation.current.loop},
                                   {"speed",o.animation.speed}}},
                    {"enabled", o.enabled},
                    {"light", o.light},
                    {"color", xyz(o.color)},
                    {"power", o.power},
                    {"radius", o.radius},
                    {"lightType", int(o.lightType)},
                    {"innerCone", o.innerCone},
                    {"outerCone", o.outerCone},
                    {"castShadows", o.castShadows},
                    {"body", int(o.body)},
                    {"size", xyz(o.size)},
                    {"offset", xyz(o.offset)},
                    {"mass", o.mass},
                    {"speed", o.speed},
                    {"jump", o.jump},
                    {"height", o.height},
                    {"width", o.width},
                    {"follow", o.follow}};
    if (!o.compoundShapes.empty()) {
      Json parts = Json::array();
      for (const auto &cp : o.compoundShapes) {
        parts.push_back({{"shape", int(cp.shape)},
                         {"size", xyz(cp.size)},
                         {"offset", xyz(cp.offset)},
                         {"rotation", xyz(cp.rotation)}});
      }
      objJson["compound"] = std::move(parts);
    }
    if (!animCfgJson.is_null())
      objJson["animConfig"] = std::move(animCfgJson);
    if (!o.extensions.empty())
      objJson["components"] = reflectMapToJson(o.extensions);
    doc["objects"].push_back(std::move(objJson));
  }
  write(file, doc);
}
Project readProject(const fs::path &file) {
  Project p;
  auto d = read(file);
  if (d.at("version") != 1)
    throw std::runtime_error("Unknown project format");
  auto dir = fs::absolute(file).parent_path();
  p.guid = d.value("guid", p.guid);
  p.title = d.value("title", p.title);
  p.width = std::clamp(d.value("width", 1280), 640, 7680);
  p.height = std::clamp(d.value("height", 720), 360, 4320);
  p.vsync = d.value("vsync", true);
  p.autosave = std::clamp(d.value("autosave", 60), 0, 3600);
  if (p.guid.size() != 36 ||
      p.guid.find_first_not_of("0123456789abcdefABCDEF-") != std::string::npos)
    throw std::runtime_error("Invalid project GUID");
  auto locate = [&](const Json &j, const char *path, const char *key) {
    auto src = resolve(dir, j.at(path));
    auto id = j.value(key, std::string{});
    if (src.empty() || id.empty() || fs::exists(src))
      return src;
    for (auto &entry : fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied)) {
      auto meta = entry.path();
      if (meta.extension() != ".frmeta")
        continue;
      if (read(meta).at("guid") == id) {
        meta.replace_extension();
        if (fs::exists(meta))
          return meta;
      }
    }
    return src;
  };
  p.camera.position = vec<glm::dvec3>(d.at("camera"));
  auto view = vec(d.at("view"));
  auto sun = vec(d.at("sun"));
  p.yaw = view.x;
  p.pitch = view.y;
  p.camera.verticalFov = view.z;
  p.camera.nearPlane = std::clamp(d.value("nearPlane", 0.02f), 0.005f, 5.f);
  p.camera.rotation = orientation(p.yaw, p.pitch);
  p.azimuth = sun.x;
  p.elevation = sun.y;
  p.strength = sun.z;
  p.exposure = d.at("exposure");
  p.shadows = d.at("shadows");
  p.runtimeGrid = d.value("runtimeGrid", false);
  p.preset = d.value("preset", std::string{"Чистый день"});
  if (d.contains("environment"))
    envFromJson(d.at("environment"), p.env);
  for (auto &j : d.at("objects")) {
    auto &o = p.objects.emplace_back();
    o.name = j.at("name").get<std::string>();
    o.source = locate(j, "model", "modelGuid");
    o.guid = j.value("guid", o.guid);
    o.parentGuid = j.value("parent", std::string{});
    o.tag = j.value("tag", std::string{});
    o.trigger = j.value("trigger", false);
    o.collider =
        Collider(std::clamp(j.value("collider", 0), 0, kColliderCount - 1));
    if (j.contains("compound") && j.at("compound").is_array()) {
      o.compoundShapes.clear();
      for (const auto &cj : j.at("compound")) {
        if (!cj.is_object())
          continue;
        CompoundPart cp;
        int rawShape = std::clamp(cj.value("shape", int(Collider::Box)), 0,
                                  kColliderCount - 1);
        cp.shape = isCompoundAllowedCollider(Collider(rawShape))
                       ? Collider(rawShape)
                       : Collider::Box;
        if (cj.contains("size"))
          cp.size = vec(cj.at("size"));
        if (cj.contains("offset"))
          cp.offset = vec(cj.at("offset"));
        if (cj.contains("rotation"))
          cp.rotation = vec(cj.at("rotation"));
        o.compoundShapes.push_back(cp);
      }
    }
    if (j.contains("params"))
      o.parameters = j.at("params").get<std::map<std::string, double>>();
    o.script = locate(j, "lua", "scriptGuid");
    o.pos = vec<glm::dvec3>(j.at("position"));
    o.angles = vec(j.at("angles"));
    {
      const auto &js = j.at("scale");
      if (js.is_number()) {
        float s = js.get<float>();
        o.scale = glm::vec3(s);
      } else {
        o.scale = vec(js);
      }
    }
    o.spin = j.at("spin");
    if (j.contains("animation")) {
      auto &a = j.at("animation");
      o.animation.current.clip = a.value("clip", std::string{});
      o.animation.current.loop = a.value("loop", true);
      o.animation.speed = a.value("speed", 1.f);
    }
    if (j.contains("animConfig")) {
      const auto &aj = j.at("animConfig");
      auto &ac = o.animConfig;
      if (aj.contains("rootMotion")) {
        const auto &rj = aj.at("rootMotion");
        ac.rootMotion.enabled = rj.value("enabled", false);
        ac.rootMotion.mode = RootMotionMode(std::clamp(rj.value("mode", 0), 0, 3));
        ac.rootMotion.boneName = rj.value("bone", std::string{});
        ac.rootMotion.extractX = rj.value("x", true);
        ac.rootMotion.extractY = rj.value("y", false);
        ac.rootMotion.extractZ = rj.value("z", true);
        ac.rootMotion.extractRotation = rj.value("rotation", true);
        ac.rootMotion.weight = std::clamp(rj.value("weight", 1.f), 0.f, 1.f);
      }
      if (aj.contains("boneMapping") && aj.at("boneMapping").is_object()) {
        for (auto &[k, v] : aj.at("boneMapping").items()) {
          auto hb = humanoidBoneFromKey(k);
          if (hb != HumanoidBone::Count && v.is_string())
            ac.boneMapping.set(hb, v.get<std::string>());
        }
      }
      if (aj.contains("ik") && aj.at("ik").is_array()) {
        for (const auto &cj : aj.at("ik")) {
          IKConstraintDesc c;
          c.id = cj.value("id", std::string{});
          c.type = IKChainType(std::clamp(cj.value("type", 0), 0, 3));
          c.enabled = cj.value("enabled", true);
          c.weight = std::clamp(cj.value("weight", 1.f), 0.f, 1.f);
          c.smoothSpeed = std::max(0.f, cj.value("smoothSpeed", 14.f));
          c.space = IKSpace(std::clamp(cj.value("space", 0), 0, 1));
          c.rootBone = cj.value("root", std::string{});
          c.midBone = cj.value("mid", std::string{});
          c.tipBone = cj.value("tip", std::string{});
          if (cj.contains("bones") && cj.at("bones").is_array())
            c.bones = cj.at("bones").get<std::vector<std::string>>();
          if (cj.contains("boneWeights") && cj.at("boneWeights").is_array())
            c.boneWeights = cj.at("boneWeights").get<std::vector<float>>();
          if (cj.contains("jointLimits") && cj.at("jointLimits").is_array()) {
            for (const auto &lv : cj.at("jointLimits"))
              c.jointLimits.push_back({std::clamp(lv.get<float>(), 0.f, 180.f)});
          }
          if (cj.contains("targetPos"))
            c.targetPos = vec<glm::dvec3>(cj.at("targetPos"));
          if (cj.contains("targetRot"))
            c.targetRotDeg = vec(cj.at("targetRot"));
          c.useTargetRotation = cj.value("useTargetRot", false);
          c.targetEntityGuid = cj.value("targetEntity", std::string{});
          if (cj.contains("targetLocalOffset"))
            c.targetLocalOffset = vec(cj.at("targetLocalOffset"));
          if (cj.contains("targetLocalRot"))
            c.targetLocalRotDeg = vec(cj.at("targetLocalRot"));
          if (cj.contains("pole"))
            c.poleVector = vec(cj.at("pole"));
          c.usePole = cj.value("usePole", true);
          c.poleWorldSpace = cj.value("poleWorld", false);
          c.allowStretch = cj.value("stretch", false);
          c.maxStretch = std::max(1.f, cj.value("maxStretch", 1.15f));
          c.tolerance = std::max(1e-5f, cj.value("tolerance", 0.005f));
          c.maxIterations = std::clamp(cj.value("maxIterations", 12), 1, 64);
          c.maxYawDeg = std::clamp(cj.value("maxYaw", 75.f), 0.f, 180.f);
          c.maxPitchDeg = std::clamp(cj.value("maxPitch", 45.f), 0.f, 89.f);
          if (cj.contains("forward"))
            c.localForward = vec(cj.at("forward"));
          if (cj.contains("up"))
            c.localUp = vec(cj.at("up"));
          ac.ikConstraints.push_back(std::move(c));
        }
      }
      if (aj.contains("footPlacement")) {
        const auto &fj = aj.at("footPlacement");
        auto &fp = ac.footPlacement;
        fp.enabled = fj.value("enabled", false);
        fp.pelvisBone = fj.value("pelvis", std::string{});
        if (fj.contains("left") && fj.at("left").size() >= 3) {
          fp.leftUpperLeg = fj.at("left").at(0).get<std::string>();
          fp.leftLowerLeg = fj.at("left").at(1).get<std::string>();
          fp.leftFoot = fj.at("left").at(2).get<std::string>();
        }
        if (fj.contains("right") && fj.at("right").size() >= 3) {
          fp.rightUpperLeg = fj.at("right").at(0).get<std::string>();
          fp.rightLowerLeg = fj.at("right").at(1).get<std::string>();
          fp.rightFoot = fj.at("right").at(2).get<std::string>();
        }
        fp.rayLength = std::max(0.1f, fj.value("rayLength", 1.0f));
        fp.rayHeightAbove = std::max(0.1f, fj.value("rayAbove", 0.6f));
        fp.footOffset = fj.value("footOffset", 0.08f);
        fp.smoothing = std::max(0.f, fj.value("smoothing", 12.f));
        fp.maxPelvisDrop = std::max(0.f, fj.value("maxPelvisDrop", 0.45f));
        fp.maxPelvisLift = std::max(0.f, fj.value("maxPelvisLift", 0.0f));
        fp.maxFootTiltDeg = std::clamp(fj.value("maxFootTilt", 45.f), 0.f, 85.f);
        if (fj.contains("kneePole"))
          fp.kneePoleDir = vec(fj.at("kneePole"));
        fp.footLocking = fj.value("footLocking", true);
        fp.lockBreakDistance = std::max(0.05f, fj.value("lockBreakDist", 0.35f));
        fp.weight = std::clamp(fj.value("weight", 1.f), 0.f, 1.f);
        if (fj.contains("phases") && fj.at("phases").is_array()) {
          for (const auto &pj : fj.at("phases"))
            fp.contactPhases.push_back({pj.value("clip", std::string{}),
                                        pj.value("start", 0.f),
                                        pj.value("end", 0.5f),
                                        pj.value("left", true)});
        }
      }
      if (aj.contains("sockets") && aj.at("sockets").is_array()) {
        for (const auto &sj : aj.at("sockets")) {
          SocketConfig s;
          s.name = sj.value("name", std::string{});
          s.boneName = sj.value("bone", std::string{});
          if (sj.contains("offset"))
            s.localOffset = vec(sj.at("offset"));
          if (sj.contains("rotation"))
            s.localRotationDeg = vec(sj.at("rotation"));
          s.localScale = sj.value("scale", 1.f);
          ac.sockets.push_back(std::move(s));
        }
      }
      if (aj.contains("events") && aj.at("events").is_array()) {
        for (const auto &ej : aj.at("events"))
          ac.events.push_back({ej.value("clip", std::string{}),
                               ej.value("time", 0.f),
                               ej.value("name", std::string{}),
                               ej.value("payload", std::string{})});
      }
      if (aj.contains("lod")) {
        const auto &lj = aj.at("lod");
        ac.lod.enabled = lj.value("enabled", true);
        ac.lod.ikHalfRateDistance = lj.value("ikHalfRate", 15.f);
        ac.lod.ikDisableDistance = lj.value("ikDisable", 35.f);
        ac.lod.poseThrottleDistance = lj.value("poseThrottle", 50.f);
      }
      ac.attachTargetGuid = aj.value("attachTarget", std::string{});
      ac.attachSocketName = aj.value("attachSocket", std::string{});
    }
    o.enabled = j.at("enabled");
    o.light = j.at("light");
    o.color = vec(j.at("color"));
    o.power = j.at("power");
    o.radius = j.at("radius");
    o.lightType = LightType(std::clamp(j.value("lightType", 0), 0, 1));
    o.innerCone = std::clamp(j.value("innerCone", 25.f), 1.f, 89.f);
    o.outerCone = std::clamp(j.value("outerCone", 40.f), 1.5f, 89.5f);
    o.castShadows = j.value("castShadows", false);
    o.body = Body(j.at("body").get<int>());
    o.size = vec(j.at("size"));
    o.offset = vec(j.at("offset"));
    o.mass = j.at("mass");
    o.speed = j.at("speed");
    o.jump = j.at("jump");
    o.height = j.at("height");
    o.width = j.at("width");
    o.follow = j.at("follow");
    if (j.contains("components") && j.at("components").is_object()) {
      o.extensions = jsonToReflectMap(j.at("components"));
      MaterialOverride ov;
      if (readMaterialOverride(o, ov)) {
        auto resolveTex = [&](std::string &pathStr) {
          if (pathStr.empty())
            return;
          fs::path tp = fs::u8path(pathStr);
          if (tp.is_relative()) {
            std::error_code ec;
            fs::path abs = dir / tp;
            if (fs::is_regular_file(abs, ec))
              pathStr = utf(abs);
          }
        };
        auto resolveOv = [&](auto &self, MaterialOverride &m) -> void {
          resolveTex(m.albedoPath);
          resolveTex(m.normalPath);
          resolveTex(m.metalRoughPath);
          resolveTex(m.occlusionPath);
          resolveTex(m.emissivePath);
          resolveTex(m.detailNormalPath);
          for (auto &sub : m.slots)
            self(self, sub);
        };
        resolveOv(resolveOv, ov);
        writeMaterialOverride(o, ov);
      }
    }
    if (o.body < Body::None || o.body > Body::Character || o.scale.x <= 0 ||
        o.scale.y <= 0 || o.scale.z <= 0 || o.radius <= 0)
      throw std::runtime_error("Invalid object");
  }
  return p;
}
namespace {
void copyExportAsset(const fs::path &src, const fs::path &dst) {
  std::error_code ec;
  if (fs::exists(dst, ec))
    return;
  fs::create_directories(dst.parent_path(), ec);
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
}

bool isIgnoredExportDir(const std::string &name) {
  return name == "Builds" || name == "Saves" || name == "Licenses" ||
         name == ".git" || name == ".farreach" || name == "build" ||
         name == "__pycache__";
}

bool isRuntimeAssetExt(const std::string &ext) {
  return ext == ".lua" || ext == ".wav" || ext == ".ogg" || ext == ".mp3" ||
         ext == ".json" || ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
         ext == ".ttf" || ext == ".otf" || ext == ".bmp" || ext == ".tga" ||
         ext == ".webp" || ext == ".hdr";
}

// Copy the whole runtime asset tree (Lua modules, WAV/OGG/MP3 audio, JSON data, and
// secondary .frproj scenes) so dynamically constructed paths never break in an
// exported build.
void bundleProjectTree(const fs::path &rootDir, const fs::path &outDir,
                       const fs::path &rootCanonical,
                       const fs::path &outCanonical,
                       std::map<fs::path, fs::path> &models) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(
           rootDir, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) {
      ec.clear();
      continue;
    }
    const auto &p = it->path();
    auto canon = fs::weakly_canonical(p, ec);
    if (!ec && !outCanonical.empty()) {
      auto relOut = fs::relative(canon, outCanonical, ec);
      if (!ec && (relOut.empty() || *relOut.begin() != "..")) {
        if (it->is_directory())
          it.disable_recursion_pending();
        continue;
      }
      ec.clear();
    }
    if (it->is_directory()) {
      if (isIgnoredExportDir(utf(p.filename())))
        it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file())
      continue;
    auto rel = fs::relative(p, rootCanonical, ec);
    if (ec || rel.empty() || *rel.begin() == "..")
      continue;
    auto ext = utf(p.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (isRuntimeAssetExt(ext)) {
      copyExportAsset(p, outDir / "Data" / rel);
    } else if (ext == ".frproj") {
      auto dstScene = outDir / "Data" / rel;
      try {
        Project sub = readProject(p);
        for (auto &so : sub.objects) {
          if (!so.source.empty() && fs::is_regular_file(so.source, ec)) {
            auto srcCanon = fs::weakly_canonical(so.source, ec);
            auto &dest = models[srcCanon];
            if (dest.empty()) {
              dest = outDir / "Data" /
                     ("model" + std::to_string(models.size())) /
                     so.source.filename();
              fs::create_directories(dest.parent_path());
              bundleModel(so.source, dest);
            }
            so.source = dest;
          }
          if (!so.script.empty() && fs::is_regular_file(so.script, ec)) {
            auto srel = fs::relative(so.script, rootCanonical, ec);
            if (!ec && !srel.empty() && *srel.begin() != "..") {
              auto dstScript = outDir / "Data" / srel;
              copyExportAsset(so.script, dstScript);
              so.script = dstScript;
            } else {
              auto dstScript =
                  outDir / "Data" /
                  ("ext_" + utf(p.stem()) + "_" + so.script.filename().string());
              copyExportAsset(so.script, dstScript);
              so.script = dstScript;
            }
          }
        }
        fs::create_directories(dstScene.parent_path());
        writeProject(dstScene, sub);
      } catch (...) {
        // Skip malformed secondary scene files during export.
      }
    }
  }
}
} // namespace
void exportGame(const fs::path &player, const fs::path &dir,
                const Project &original, const fs::path &projectRoot) {
  if (fs::exists(dir))
    throw std::runtime_error("Choose a new build folder");
  Project p = original;
  std::map<fs::path, fs::path> models, scripts;
  std::error_code ec;
  fs::create_directories(dir / "Data");
  fs::path outCanon = fs::weakly_canonical(dir, ec);
  fs::path effectiveRoot = projectRoot;
  if (effectiveRoot.empty()) {
    for (auto &o : p.objects) {
      if (!o.script.empty()) {
        effectiveRoot = o.script.parent_path();
        break;
      }
      if (!o.source.empty()) {
        effectiveRoot = o.source.parent_path();
        break;
      }
    }
  }
  fs::path rootCanon;
  if (!effectiveRoot.empty() && fs::is_directory(effectiveRoot, ec)) {
    rootCanon = fs::weakly_canonical(effectiveRoot, ec);
    bundleProjectTree(rootCanon, dir, rootCanon, outCanon, models);
  }
  for (auto &o : p.objects) {
    if (!o.source.empty()) {
      auto srcCanon = fs::weakly_canonical(o.source, ec);
      auto &dest = models[srcCanon];
      if (dest.empty()) {
        dest = dir / "Data" / ("model" + std::to_string(models.size())) /
               o.source.filename();
        fs::create_directories(dest.parent_path());
        bundleModel(o.source, dest);
      }
      o.source = dest;
    }
    if (!o.script.empty()) {
      if (!rootCanon.empty()) {
        auto rel = fs::relative(o.script, rootCanon, ec);
        if (!ec && !rel.empty() && *rel.begin() != "..") {
          auto dstScript = dir / "Data" / rel;
          copyExportAsset(o.script, dstScript);
          o.script = dstScript;
          continue;
        }
      }
      auto &dest = scripts[o.script];
      if (dest.empty()) {
        dest = dir / "Data" /
               ("script" + std::to_string(scripts.size()) + ".lua");
        copyExportAsset(o.script, dest);
      }
      o.script = dest;
    }
    // Auto-export MaterialOverride texture assets.
    MaterialOverride ov;
    if (readMaterialOverride(o, ov)) {
      auto exportTex = [&](std::string &pathStr) {
        if (pathStr.empty())
          return;
        fs::path tp = fs::u8path(pathStr);
        if (!fs::is_regular_file(tp, ec))
          return;
        if (!rootCanon.empty()) {
          auto rel = fs::relative(tp, rootCanon, ec);
          if (!ec && !rel.empty() && *rel.begin() != "..") {
            auto dstTex = dir / "Data" / rel;
            copyExportAsset(tp, dstTex);
            pathStr = utf(dstTex);
            return;
          }
        }
        auto dstTex = dir / "Data" / "textures" / tp.filename();
        copyExportAsset(tp, dstTex);
        pathStr = utf(dstTex);
      };
      auto exportOv = [&](auto &self, MaterialOverride &m) -> void {
        exportTex(m.albedoPath);
        exportTex(m.normalPath);
        exportTex(m.metalRoughPath);
        exportTex(m.occlusionPath);
        exportTex(m.emissivePath);
        exportTex(m.detailNormalPath);
        for (auto &sub : m.slots)
          self(self, sub);
      };
      exportOv(exportOv, ov);
      writeMaterialOverride(o, ov);
    }
    // Auto-export Decal texture assets.
    Decal dec;
    if (readDecal(o, dec)) {
      auto exportTex = [&](std::string &pathStr) {
        if (pathStr.empty())
          return;
        fs::path tp = fs::u8path(pathStr);
        if (!fs::is_regular_file(tp, ec))
          return;
        if (!rootCanon.empty()) {
          auto rel = fs::relative(tp, rootCanon, ec);
          if (!ec && !rel.empty() && *rel.begin() != "..") {
            auto dstTex = dir / "Data" / rel;
            copyExportAsset(tp, dstTex);
            pathStr = utf(dstTex);
            return;
          }
        }
        auto dstTex = dir / "Data" / "textures" / tp.filename();
        copyExportAsset(tp, dstTex);
        pathStr = utf(dstTex);
      };
      exportTex(dec.texturePath);
      exportTex(dec.normalPath);
      writeDecal(o, dec);
    }
  }
  writeProject(dir / "Data.frproj", p);
  auto licenses = player.parent_path().parent_path() / "licenses";
  if (fs::is_directory(licenses))
    fs::copy(licenses, dir / "Licenses", fs::copy_options::recursive);
  fs::copy_file(player, dir / "Game.exe");
}
} // namespace fr
