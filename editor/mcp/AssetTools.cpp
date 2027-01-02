#include "AssetTools.hpp"
#include <fstream>
#include <set>

namespace fr::mcp {
namespace {

std::string readAssetGuid(const fs::path &p) {
  fs::path meta = p;
  meta += ".frmeta";
  std::error_code ec;
  if (!fs::is_regular_file(meta, ec))
    return {};
  std::ifstream in(meta);
  if (!in)
    return {};
  auto j = Json::parse(in, nullptr, false);
  if (j.is_object() && j.contains("guid") && j.at("guid").is_string())
    return j.at("guid").get<std::string>();
  return {};
}

std::string assetKind(const fs::path &p) {
  auto ext = toLowerAscii(utf(p.extension()));
  if (ext == ".glb" || ext == ".gltf") return "model";
  if (ext == ".lua") return "script";
  if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" ||
      ext == ".tga" || ext == ".webp" || ext == ".hdr") return "image";
  if (ext == ".wav" || ext == ".ogg" || ext == ".mp3") return "audio";
  if (ext == ".ttf" || ext == ".otf") return "font";
  if (ext == ".frproj") return "scene";
  if (ext == ".json") return "json";
  return "other";
}

bool isImportableExt(const fs::path &p) {
  auto k = assetKind(p);
  return k == "model" || k == "image" || k == "audio" || k == "font" ||
         k == "script" || k == "json";
}

std::vector<std::string> gltfDeps(const fs::path &p) {
  std::vector<std::string> deps;
  auto ext = toLowerAscii(utf(p.extension()));
  if (ext != ".gltf")
    return deps;
  std::ifstream in(p);
  if (!in)
    return deps;
  auto j = Json::parse(in, nullptr, false);
  if (!j.is_object())
    return deps;
  for (const char *key : {"buffers", "images"}) {
    if (!j.contains(key) || !j.at(key).is_array())
      continue;
    for (const auto &item : j.at(key)) {
      if (item.is_object() && item.contains("uri") && item.at("uri").is_string()) {
        auto uri = item.at("uri").get<std::string>();
        if (!uri.starts_with("data:"))
          deps.push_back(uri);
      }
    }
  }
  return deps;
}

} // namespace

Json handleAssetList(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  if (root.empty())
    throw McpError("no_project", "No active project");
  fs::path base = root;
  if (req.contains("dir") && req.at("dir").is_string() && !req.at("dir").get<std::string>().empty())
    base = resolveInsideProject(root, req.at("dir").get<std::string>(), true, false);
  std::string typeFilter = req.value("type", std::string{});
  bool recursive = req.value("recursive", true);
  Json arr = Json::array();
  std::error_code ec;
  auto visit = [&](const fs::directory_entry &e) {
    if (e.path().extension() == ".frmeta")
      return;
    std::string rel = utf(fs::relative(e.path(), root, ec));
    bool isDir = e.is_directory(ec);
    std::string kind = isDir ? "dir" : assetKind(e.path());
    if (!typeFilter.empty() && kind != typeFilter)
      return;
    Json item = {{"path", rel}, {"isDir", isDir}, {"type", kind}};
    if (!isDir) {
      item["size"] = e.file_size(ec);
      auto g = readAssetGuid(e.path());
      if (!g.empty()) item["guid"] = g;
    }
    arr.push_back(std::move(item));
  };
  if (recursive) {
    for (auto it = fs::recursive_directory_iterator(
             base, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) { ec.clear(); continue; }
      visit(*it);
    }
  } else {
    for (const auto &e : fs::directory_iterator(base, ec))
      visit(e);
  }
  return paginateArray(arr, req);
}

Json handleAssetImport(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before importing assets");
  auto src = fs::u8path(req.at("path").get<std::string>());
  if (!src.is_absolute() || !fs::is_regular_file(src))
    throw McpError("invalid_path", "Existing absolute source file required", "path");
  if (!isImportableExt(src))
    throw McpError("unsupported_type", "Unsupported asset format: " + utf(src.extension()), "path");
  auto kind = assetKind(src);
  if (kind == "model" && req.value("spawn", true)) {
    host.queueImport(src);
    return {{"status", "queued"}, {"path", utf(src)}, {"type", kind}};
  }
  auto root = host.projectRoot();
  if (root.empty())
    throw McpError("no_project", "No active project");
  bool hasExplicitDest = req.contains("destDir") && req.at("destDir").is_string() &&
                         !req.at("destDir").get<std::string>().empty();
  std::error_code ec;
  fs::path dest;
  if (!hasExplicitDest) {
    fs::path canonRoot = fs::weakly_canonical(root, ec);
    fs::path canonSrc = ec ? fs::path{} : fs::weakly_canonical(src, ec);
    auto rel = (!ec && !canonRoot.empty() && !canonSrc.empty())
                   ? fs::relative(canonSrc, canonRoot, ec)
                   : fs::path{};
    if (!ec && !rel.empty() && !rel.is_absolute() && *rel.begin() != "..") {
      dest = canonSrc;
    } else {
      try {
        dest = localAsset(root, src);
      } catch (const std::exception &e) {
        throw McpError("io_error", std::string("Failed importing asset: ") + e.what());
      }
    }
  } else {
    std::string subDir = req.at("destDir").get<std::string>();
    fs::path destFolder = resolveInsideProject(root, subDir, false, true);
    fs::create_directories(destFolder, ec);
    dest = destFolder / src.filename();
    fs::copy_file(src, dest, fs::copy_options::overwrite_existing, ec);
    if (ec)
      throw McpError("io_error", "Failed copying asset: " + ec.message());
  }
  // Ensure .frmeta GUID exists
  fs::path meta = dest;
  meta += ".frmeta";
  std::string guid = readAssetGuid(dest);
  if (guid.empty()) {
    guid = newGuid();
    std::ofstream out(meta);
    out << Json{{"guid", guid}}.dump(2);
  }
  host.refreshAssets();
  return {{"status", "imported"},
          {"path", utf(fs::relative(dest, root))},
          {"guid", guid},
          {"type", kind}};
}

Json handleAssetMkdir(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto dest = resolveInsideProject(root, req.at("path").get<std::string>(), false, true);
  std::error_code ec;
  fs::create_directories(dest, ec);
  if (ec)
    throw McpError("io_error", "Cannot create directory: " + ec.message());
  host.refreshAssets();
  return {{"created", utf(fs::relative(dest, root))}};
}

Json handleAssetMove(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before moving assets");
  auto root = host.projectRoot();
  auto src = resolveInsideProject(root, req.at("from").get<std::string>(), true, false);
  auto dst = resolveInsideProject(root, req.at("to").get<std::string>(), false, true);
  if (fs::exists(dst))
    throw McpError("already_exists", "Destination already exists", "to");
  std::error_code ec;
  fs::rename(src, dst, ec);
  if (ec)
    throw McpError("io_error", "Move failed: " + ec.message());
  // Preserve .frmeta GUID sidecar!
  fs::path srcMeta = src; srcMeta += ".frmeta";
  fs::path dstMeta = dst; dstMeta += ".frmeta";
  if (fs::exists(srcMeta))
    fs::rename(srcMeta, dstMeta, ec);
  // Update object references pointing to moved file.
  int updatedRefs = 0;
  for (auto &o : host.doc().objects) {
    if (!o.source.empty() && o.source.lexically_normal() == src.lexically_normal()) {
      o.source = dst;
      ++updatedRefs;
    }
    if (!o.script.empty() && o.script.lexically_normal() == src.lexically_normal()) {
      o.script = dst;
      ++updatedRefs;
    }
  }
  if (updatedRefs > 0)
    host.markDirty();
  host.refreshAssets();
  return {{"from", utf(fs::relative(src, root))},
          {"to", utf(fs::relative(dst, root))},
          {"updatedRefs", updatedRefs},
          {"guid", readAssetGuid(dst)}};
}

Json handleAssetSearch(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  if (root.empty())
    throw McpError("no_project", "No active project");
  std::string query = req.value("query", std::string{});
  std::string guidFilter = req.value("guid", std::string{});
  std::string typeFilter = req.value("type", std::string{});
  Json arr = Json::array();
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    if (!it->is_regular_file() || it->path().extension() == ".frmeta")
      continue;
    auto kind = assetKind(it->path());
    if (!typeFilter.empty() && kind != typeFilter) continue;
    auto rel = utf(fs::relative(it->path(), root, ec));
    auto guid = readAssetGuid(it->path());
    if (!guidFilter.empty() && guid != guidFilter) continue;
    if (!query.empty() && !containsCaseInsensitive(rel, query)) continue;
    arr.push_back({{"path", rel}, {"type", kind}, {"guid", guid}, {"size", it->file_size(ec)}});
  }
  return paginateArray(arr, req);
}

Json handleAssetInfo(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  std::error_code ec;
  Json info = {{"path", utf(fs::relative(full, root, ec))},
               {"type", assetKind(full)},
               {"guid", readAssetGuid(full)},
               {"size", fs::is_regular_file(full, ec) ? fs::file_size(full, ec) : 0}};
  auto kind = assetKind(full);
  if (kind == "model") {
    try {
      auto meshes = loadGltf(full);
      size_t verts = 0, tris = 0;
      std::set<std::string> clips, bones;
      for (const auto &m : meshes) {
        verts += m.vertices.size();
        tris += m.indices.size() / 3;
        if (m.skin && m.skin->rig) {
          for (const auto &b : AnimationSystem::listBones(*m.skin->rig))
            bones.insert(b);
          for (const auto &c : AnimationSystem::listClips(*m.skin->rig))
            clips.insert(c);
        }
      }
      info["meshCount"] = meshes.size();
      info["vertices"] = verts;
      info["triangles"] = tris;
      info["bones"] = bones;
      info["clips"] = clips;
    } catch (const std::exception &e) {
      info["parseError"] = e.what();
    }
  } else if (kind == "image") {
    try {
      auto tex = loadTexture(full);
      if (tex) {
        info["width"] = tex->width;
        info["height"] = tex->height;
        info["rgbaBytes"] = tex->rgba.size();
      }
    } catch (const std::exception &e) {
      info["parseError"] = e.what();
    }
  }
  return info;
}

Json handleAssetDependencies(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  auto deps = gltfDeps(full);
  Json arr = Json::array();
  for (const auto &d : deps) {
    auto resolved = full.parent_path() / fs::u8path(d);
    arr.push_back({{"uri", d}, {"exists", fs::exists(resolved)}});
  }
  return {{"path", utf(fs::relative(full, root))}, {"dependencies", std::move(arr)}};
}

Json handleAssetUsedBy(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), false, false);
  Json users = Json::array();
  for (const auto &o : host.doc().objects) {
    std::error_code ec;
    bool usesModel = !o.source.empty() && o.source.lexically_normal() == full.lexically_normal();
    bool usesScript = !o.script.empty() && o.script.lexically_normal() == full.lexically_normal();
    if (usesModel || usesScript)
      users.push_back({{"guid", o.guid}, {"name", o.name},
                       {"role", usesModel ? "model" : "script"}});
  }
  return {{"path", utf(fs::relative(full, root))}, {"usedBy", std::move(users)}};
}

Json handleAssetReimport(McpHost &host, const Json &req) {
  auto root = host.projectRoot();
  auto full = resolveInsideProject(root, req.at("path").get<std::string>(), true, false);
  if (host.hasEngine())
    host.invalidateAsset(full);
  host.refreshAssets();
  return {{"invalidated", utf(fs::relative(full, root))}};
}

Json handleAssetCheck(McpHost &host, const Json &) {
  auto root = host.projectRoot();
  Json missing = Json::array();
  std::set<std::string> used;
  for (const auto &o : host.doc().objects) {
    if (!o.source.empty()) {
      used.insert(o.source.lexically_normal().string());
      if (!fs::exists(o.source))
        missing.push_back({{"guid", o.guid}, {"kind", "model"}, {"path", utf(o.source)}});
    }
    if (!o.script.empty()) {
      used.insert(o.script.lexically_normal().string());
      if (!fs::exists(o.script))
        missing.push_back({{"guid", o.guid}, {"kind", "script"}, {"path", utf(o.script)}});
    }
  }
  Json unused = Json::array();
  uint64_t totalBytes = 0;
  std::error_code ec;
  if (!root.empty() && fs::is_directory(root)) {
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) { ec.clear(); continue; }
      if (!it->is_regular_file() || it->path().extension() == ".frmeta")
        continue;
      totalBytes += it->file_size(ec);
      auto k = assetKind(it->path());
      if ((k == "model" || k == "script") &&
          !used.contains(it->path().lexically_normal().string())) {
        unused.push_back(utf(fs::relative(it->path(), root, ec)));
      }
    }
  }
  return {{"missing", std::move(missing)},
          {"unused", std::move(unused)},
          {"totalProjectBytes", totalBytes}};
}

} // namespace fr::mcp
