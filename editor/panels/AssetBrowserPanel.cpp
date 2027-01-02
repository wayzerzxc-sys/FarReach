#include "AssetBrowserPanel.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <imgui_impl_vulkan.h>
#include <windows.h>
#include <shellapi.h>
#ifdef small
#undef small
#endif

namespace fr {
namespace ui = ImGui;
namespace {

std::string lowerExt(const fs::path &p) {
  std::string s = utf(p.extension());
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool isModelExt(const std::string &e) { return e == ".glb" || e == ".gltf"; }
bool isScriptExt(const std::string &e) { return e == ".lua"; }
bool isImageExt(const std::string &e) {
  return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" ||
         e == ".tga";
}
bool isAudioExt(const std::string &e) {
  return e == ".wav" || e == ".ogg" || e == ".mp3" || e == ".flac";
}
bool isFontExt(const std::string &e) { return e == ".ttf" || e == ".otf"; }
bool isProjectExt(const std::string &e) { return e == ".frproj"; }

bool matchesFilter(const fs::path &p, AssetFilter f) {
  if (fs::is_directory(p))
    return f == AssetFilter::All;
  std::string e = lowerExt(p);
  switch (f) {
  case AssetFilter::All:
    return true;
  case AssetFilter::Models:
    return isModelExt(e);
  case AssetFilter::Scripts:
    return isScriptExt(e);
  case AssetFilter::Images:
    return isImageExt(e);
  case AssetFilter::Audio:
    return isAudioExt(e);
  case AssetFilter::Projects:
    return isProjectExt(e);
  }
  return true;
}

std::pair<Icon, ImVec4> assetIcon(const fs::path &p, bool isDir,
                                  const ThemePalette &pal) {
  if (isDir)
    return {Icon::Folder, {0.88f, 0.72f, 0.36f, 1.f}};
  std::string e = lowerExt(p);
  if (isModelExt(e))
    return {Icon::Cube, pal.accent};
  if (isScriptExt(e))
    return {Icon::Script, {0.42f, 0.68f, 0.96f, 1.f}};
  if (isImageExt(e))
    return {Icon::Image, {0.72f, 0.56f, 0.96f, 1.f}};
  if (isAudioExt(e))
    return {Icon::Audio, {0.94f, 0.62f, 0.30f, 1.f}};
  if (isFontExt(e))
    return {Icon::Font, {0.85f, 0.85f, 0.88f, 1.f}};
  if (isProjectExt(e))
    return {Icon::Project, pal.accent};
  return {Icon::File, pal.textMuted};
}

Image downsampleThumb(const Image &src, uint32_t maxDim = 96) {
  Image dst;
  if (!src.width || !src.height || src.rgba.empty())
    return dst;
  float scale = float(maxDim) / float(std::max(src.width, src.height));
  if (scale >= 1.f) {
    dst = src;
    return dst;
  }
  dst.width = std::max(1u, uint32_t(src.width * scale));
  dst.height = std::max(1u, uint32_t(src.height * scale));
  dst.rgba.resize(size_t(dst.width) * dst.height * 4);
  for (uint32_t y = 0; y < dst.height; ++y) {
    uint32_t sy = std::min(src.height - 1, uint32_t(float(y) / scale));
    for (uint32_t x = 0; x < dst.width; ++x) {
      uint32_t sx = std::min(src.width - 1, uint32_t(float(x) / scale));
      size_t si = (size_t(sy) * src.width + sx) * 4;
      size_t di = (size_t(y) * dst.width + x) * 4;
      for (int c = 0; c < 4; ++c)
        dst.rgba[di + c] = src.rgba[si + c];
    }
  }
  return dst;
}

// Move/rename asset AND keep its .frmeta GUID sidecar attached!
bool moveAssetPreservingGuid(const fs::path &src, const fs::path &dst) {
  std::error_code ec;
  if (src == dst || fs::exists(dst, ec))
    return false;
  fs::rename(src, dst, ec);
  if (ec)
    return false;
  fs::path oldMeta = src;
  oldMeta += ".frmeta";
  if (fs::exists(oldMeta, ec)) {
    fs::path newMeta = dst;
    newMeta += ".frmeta";
    fs::rename(oldMeta, newMeta, ec);
  }
  return true;
}

bool removeAssetWithMeta(const fs::path &p) {
  std::error_code ec;
  if (fs::is_directory(p, ec)) {
    fs::remove_all(p, ec);
    return !ec;
  }
  fs::remove(p, ec);
  if (ec)
    return false;
  fs::path meta = p;
  meta += ".frmeta";
  fs::remove(meta, ec);
  return true;
}

void drawFolderTreeNode(const fs::path &dir, AssetBrowserPanelState &state,
                        const ThemePalette &pal,
                        const AssetBrowserCallbacks &cb) {
  std::error_code ec;
  std::string label = dir == state.root ? "Assets" : utf(dir.filename());
  std::vector<fs::path> children;
  for (auto &e : fs::directory_iterator(
           dir, fs::directory_options::skip_permission_denied, ec)) {
    if (e.is_directory(ec))
      children.push_back(e.path());
  }
  std::sort(children.begin(), children.end());

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_FramePadding;
  if (children.empty())
    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if (dir == state.root)
    flags |= ImGuiTreeNodeFlags_DefaultOpen;
  if (dir == state.currentDir)
    flags |= ImGuiTreeNodeFlags_Selected;

  ui::PushID(utf(dir).c_str());
  bool open = ui::TreeNodeEx("##f", flags, "    %s", label.c_str());
  ImVec2 rmin = ui::GetItemRectMin(), rmax = ui::GetItemRectMax();
  float cy = (rmin.y + rmax.y) * 0.5f;
  float ix = rmin.x + (children.empty() ? 22.f : 22.f);
  drawIcon(ui::GetWindowDrawList(),
           (open && !children.empty()) ? Icon::FolderOpen : Icon::Folder,
           {ix, cy}, 13.f, toU32(dir == state.currentDir ? pal.accent
                                                         : ImVec4{0.88f, 0.72f, 0.36f, 1.f}),
           1.3f);

  if (ui::IsItemClicked() && !ui::IsItemToggledOpen())
    state.navigate(dir);

  // Accept drag-and-drop asset move into folder (preserves .frmeta GUID!)
  if (ui::BeginDragDropTarget()) {
    if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_PATH")) {
      fs::path src = fs::u8path(static_cast<const char *>(pl->Data));
      fs::path dst = dir / src.filename();
      if (moveAssetPreservingGuid(src, dst)) {
        state.refresh();
        if (cb.notify)
          cb.notify("Перемещено (GUID сохранён): " + utf(dst.filename()), false);
      }
    }
    ui::EndDragDropTarget();
  }

  if (open && !children.empty()) {
    for (auto &c : children)
      drawFolderTreeNode(c, state, pal, cb);
    ui::TreePop();
  }
  ui::PopID();
}

void beginAssetDragPayload(const fs::path &p) {
  if (!ui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
    return;
  std::string pathStr = utf(p);
  ui::SetDragDropPayload("ASSET_PATH", pathStr.c_str(), pathStr.size() + 1);
  std::string ext = lowerExt(p);
  if (isModelExt(ext))
    ui::SetDragDropPayload("ASSET_MODEL", pathStr.c_str(), pathStr.size() + 1);
  else if (isScriptExt(ext))
    ui::SetDragDropPayload("ASSET_SCRIPT", pathStr.c_str(), pathStr.size() + 1);
  else if (isProjectExt(ext))
    ui::SetDragDropPayload("ASSET_PROJECT", pathStr.c_str(), pathStr.size() + 1);
  ui::TextUnformatted(utf(p.filename()).c_str());
  ui::EndDragDropSource();
}

void openInExplorer(const fs::path &p) {
  std::error_code ec;
  if (fs::is_directory(p, ec)) {
    ShellExecuteW(nullptr, L"explore", p.c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
  } else {
    std::wstring arg = L"/select,\"" + p.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr,
                  SW_SHOWNORMAL);
  }
}

} // namespace

void AssetBrowserPanelState::setRoot(const fs::path &newRoot) {
  if (root == newRoot && !dirty)
    return;
  root = newRoot;
  currentDir = newRoot;
  backHistory.clear();
  forwardHistory.clear();
  refresh();
}

void AssetBrowserPanelState::navigate(const fs::path &dir, bool pushHistory) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec))
    return;
  if (pushHistory && !currentDir.empty() && currentDir != dir) {
    backHistory.push_back(currentDir);
    forwardHistory.clear();
  }
  currentDir = dir;
  refresh();
}

void AssetBrowserPanelState::refresh() {
  dirty = false;
  subDirs.clear();
  items.clear();
  allRecursiveFiles.clear();
  if (root.empty())
    return;
  std::error_code ec;
  if (!fs::is_directory(currentDir, ec))
    currentDir = root;

  for (auto &e : fs::directory_iterator(
           currentDir, fs::directory_options::skip_permission_denied, ec)) {
    std::string ext = lowerExt(e.path());
    if (ext == ".frmeta")
      continue;
    if (e.is_directory(ec))
      subDirs.push_back(e.path());
    else
      items.push_back(e.path());
  }

  for (auto &e : fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied, ec)) {
    if (!e.is_regular_file(ec))
      continue;
    std::string ext = lowerExt(e.path());
    if (ext == ".frmeta")
      continue;
    allRecursiveFiles.push_back(e.path());
  }
  std::sort(subDirs.begin(), subDirs.end());
  std::sort(allRecursiveFiles.begin(), allRecursiveFiles.end());

  auto cmp = [&](const fs::path &a, const fs::path &b) {
    switch (sort) {
    case AssetSort::NameAsc:
      return lowerStr(utf(a.filename())) < lowerStr(utf(b.filename()));
    case AssetSort::NameDesc:
      return lowerStr(utf(a.filename())) > lowerStr(utf(b.filename()));
    case AssetSort::Type: {
      auto ea = lowerExt(a), eb = lowerExt(b);
      if (ea != eb)
        return ea < eb;
      return lowerStr(utf(a.filename())) < lowerStr(utf(b.filename()));
    }
    case AssetSort::Size: {
      std::error_code e1, e2;
      return fs::file_size(a, e1) > fs::file_size(b, e2);
    }
    }
    return false;
  };
  std::sort(items.begin(), items.end(), cmp);
}

void AssetBrowserPanelState::clearThumbnails(Engine &engine, bool immediate) {
  pendingThumbs.clear();
  for (auto &[k, t] : thumbnails) {
    if (t.gpu.id != 0 || t.imguiDesc != nullptr)
      retiredThumbs.push_back(
          {t.gpu.id, t.imguiDesc, immediate ? 0 : thumbFrame + 4});
  }
  thumbnails.clear();
  if (immediate) {
    for (auto &r : retiredThumbs) {
      if (r.imguiDesc != nullptr)
        ImGui_ImplVulkan_RemoveTexture(static_cast<VkDescriptorSet>(r.imguiDesc));
      if (r.gpuId != 0)
        engine.destroyUITexture(r.gpuId);
    }
    retiredThumbs.clear();
  }
}

void AssetBrowserPanelState::pumpThumbnails(Engine &engine, Jobs &jobs) {
  ++thumbFrame;
  for (size_t i = 0; i < retiredThumbs.size();) {
    if (thumbFrame >= retiredThumbs[i].retireFrame) {
      if (retiredThumbs[i].imguiDesc != nullptr)
        ImGui_ImplVulkan_RemoveTexture(
            static_cast<VkDescriptorSet>(retiredThumbs[i].imguiDesc));
      if (retiredThumbs[i].gpuId != 0)
        engine.destroyUITexture(retiredThumbs[i].gpuId);
      retiredThumbs.erase(retiredThumbs.begin() + ptrdiff_t(i));
    } else {
      ++i;
    }
  }
  // Upload at most 4 completed thumbnails per frame
  int uploaded = 0;
  for (auto it = pendingThumbs.begin(); it != pendingThumbs.end();) {
    if (uploaded < 4 &&
        it->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      std::string key = utf(it->path);
      auto &entry = thumbnails[key];
      entry.loading = false;
      entry.mtime = it->mtime;
      try {
        Image img = it->future.get();
        if (img.width > 0 && img.height > 0 && !img.rgba.empty()) {
          if (entry.gpu.id != 0 || entry.imguiDesc != nullptr)
            retiredThumbs.push_back(
                {entry.gpu.id, entry.imguiDesc, thumbFrame + 4});
          entry.gpu = engine.createUITexture(img.width, img.height,
                                             img.rgba.data(), true);
          entry.imguiDesc = ImGui_ImplVulkan_AddTexture(
              static_cast<VkSampler>(entry.gpu.sampler),
              static_cast<VkImageView>(entry.gpu.imageView),
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          entry.failed = false;
          ++uploaded;
        } else {
          entry.failed = true;
        }
      } catch (...) {
        entry.failed = true;
      }
      it = pendingThumbs.erase(it);
    } else {
      ++it;
    }
  }

  // Queue up to 2 image decodes at a time for visible folder
  if (pendingThumbs.size() >= 2)
    return;
  for (const auto &p : items) {
    if (!isImageExt(lowerExt(p)))
      continue;
    std::string key = utf(p);
    std::error_code ec;
    auto mt = fs::last_write_time(p, ec);
    auto it = thumbnails.find(key);
    if (it != thumbnails.end()) {
      if (it->second.loading)
        continue;
      if (it->second.mtime == mt && (it->second.gpu.id != 0 || it->second.failed))
        continue;
    }
    auto &entry = thumbnails[key];
    entry.loading = true;
    entry.mtime = mt;
    pendingThumbs.push_back(
        {p, mt, jobs.submit([path = p]() -> Image {
           auto tex = loadTexture(path);
           if (!tex)
             return {};
           return downsampleThumb(*tex, 96);
         })});
    if (pendingThumbs.size() >= 2)
      break;
  }
}

void drawAssetBrowserPanel(AssetBrowserPanelState &state, EditorPrefs &prefs,
                           Engine &engine, Jobs &jobs, bool playing,
                           const ThemePalette &pal, const EditorFonts &fonts,
                           const AssetBrowserCallbacks &cb, bool *open) {
  if (!open || !*open)
    return;
  if (state.dirty)
    state.refresh();
  state.pumpThumbnails(engine, jobs);

  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6.f, 6.f});
  if (!ui::Begin(PanelIds::Assets, open)) {
    ui::End();
    ui::PopStyleVar();
    return;
  }

  // Top navigation bar: Back / Forward / Up / Breadcrumbs / Search / View toggle
  ui::BeginDisabled(state.backHistory.empty());
  if (iconButton("back", Icon::Back, 22.f, toU32(pal.textMuted), false, "Назад")) {
    state.forwardHistory.push_back(state.currentDir);
    fs::path prev = state.backHistory.back();
    state.backHistory.pop_back();
    state.navigate(prev, false);
  }
  ui::EndDisabled();
  ui::SameLine(0, 2);
  ui::BeginDisabled(state.forwardHistory.empty());
  if (iconButton("fwd", Icon::Forward, 22.f, toU32(pal.textMuted), false, "Вперёд")) {
    state.backHistory.push_back(state.currentDir);
    fs::path next = state.forwardHistory.back();
    state.forwardHistory.pop_back();
    state.navigate(next, false);
  }
  ui::EndDisabled();
  ui::SameLine(0, 2);
  ui::BeginDisabled(state.currentDir == state.root);
  if (iconButton("up", Icon::Up, 22.f, toU32(pal.textMuted), false, "На уровень вверх"))
    state.navigate(state.currentDir.parent_path());
  ui::EndDisabled();
  ui::SameLine(0, 2);
  if (iconButton("ref", Icon::Refresh, 22.f, toU32(pal.textMuted), false, "Обновить ресурсы"))
    state.refresh();
  ui::SameLine(0, 6);

  // Breadcrumbs
  {
    std::vector<fs::path> chain;
    std::error_code ec;
    fs::path cur = state.currentDir;
    while (!cur.empty()) {
      chain.push_back(cur);
      if (cur == state.root || cur.parent_path() == cur)
        break;
      cur = cur.parent_path();
    }
    std::reverse(chain.begin(), chain.end());
    for (size_t i = 0; i < chain.size(); ++i) {
      if (i > 0) {
        ui::SameLine(0, 2);
        ui::TextColored(pal.textDim, "/");
        ui::SameLine(0, 2);
      }
      std::string seg = (chain[i] == state.root) ? "Assets" : utf(chain[i].filename());
      ui::PushID(int(i) + 100);
      ui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
      if (ui::SmallButton(seg.c_str()))
        state.navigate(chain[i]);
      ui::PopStyleColor();
      ui::PopID();
    }
  }

  // Right-aligned controls
  float rightW = 368.f;
  float curX = ui::GetCursorPosX();
  float availRight = ui::GetWindowContentRegionMax().x - rightW;
  if (availRight > curX + 20.f) {
    ui::SameLine(availRight);
  } else {
    ui::SameLine(0, 12);
  }
  searchBox("##asearch", state.search, sizeof(state.search), "Поиск...", pal,
            136.f);
  ui::SameLine(0, 4);
  ui::SetNextItemWidth(92.f);
  static const char *kFilterNames[] = {"Все", "Модели", "Lua", "Изобр.",
                                       "Аудио", "Проекты"};
  int fIdx = int(state.filter);
  if (ui::Combo("##afilt", &fIdx, kFilterNames, 6))
    state.filter = AssetFilter(fIdx);
  ui::SameLine(0, 4);
  if (iconButton("grid", Icon::GridView, 22.f,
                 toU32(prefs.assetsGridView ? pal.accent : pal.textMuted),
                 prefs.assetsGridView, "Сетка"))
    prefs.assetsGridView = true;
  ui::SameLine(0, 2);
  if (iconButton("list", Icon::ListView, 22.f,
                 toU32(!prefs.assetsGridView ? pal.accent : pal.textMuted),
                 !prefs.assetsGridView, "Список"))
    prefs.assetsGridView = false;
  ui::SameLine(0, 4);
  ui::SetNextItemWidth(58.f);
  ui::SliderFloat("##tsz", &prefs.assetThumbnailSize, 52.f, 136.f, "%.0f");
  showTooltip("Размер миниатюр");

  ui::Separator();

  // Resizable 2-column split: Folder tree left | Files right
  if (ui::BeginTable("##assetsSplit", 2,
                     ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
                     ui::GetContentRegionAvail())) {
    ui::TableSetupColumn("Folders", ImGuiTableColumnFlags_WidthFixed, 175.f);
    ui::TableSetupColumn("Files", ImGuiTableColumnFlags_WidthStretch);
    ui::TableNextRow();

    // Left: Folder tree
    ui::TableSetColumnIndex(0);
    if (ui::BeginChild("##ftree")) {
      if (!state.root.empty() && fs::is_directory(state.root))
        drawFolderTreeNode(state.root, state, pal, cb);
    }
    ui::EndChild();

    // Right: Files grid or list
    ui::TableSetColumnIndex(1);
    if (ui::BeginChild("##fview")) {
      // Background context menu (create folder / Lua / import / explorer)
      if (ui::BeginPopupContextWindow("##bgctx",
                                      ImGuiPopupFlags_MouseButtonRight |
                                          ImGuiPopupFlags_NoOpenOverItems)) {
        if (ui::MenuItem("Создать папку")) {
          fs::path p = state.currentDir / "NewFolder";
          int n = 1;
          while (fs::exists(p))
            p = state.currentDir / ("NewFolder_" + std::to_string(n++));
          std::error_code ec;
          fs::create_directory(p, ec);
          state.refresh();
          state.renamingPath = p;
          snprintf(state.renameBuf, sizeof(state.renameBuf), "%s",
                   utf(p.filename()).c_str());
          state.startRenameFocus = true;
        }
        if (ui::MenuItem("Создать Lua-скрипт")) {
          fs::path targetDir = state.currentDir;
          std::error_code ec;
          if (targetDir == state.root && fs::is_directory(state.root / "Scripts", ec))
            targetDir = state.root / "Scripts";
          fs::path p = targetDir / "script.lua";
          int n = 1;
          while (fs::exists(p))
            p = targetDir / ("script_" + std::to_string(n++) + ".lua");
          std::ofstream out(p);
          out << "function start()\n    entity.log('Start')\nend\n\n"
                 "function update(dt)\nend\n\n"
                 "function fixed_update(dt)\nend\n\n"
                 "function on_reload()\nend\n";
          out.close();
          if (targetDir != state.currentDir)
            state.navigate(targetDir);
          else
            state.refresh();
          state.renamingPath = p;
          snprintf(state.renameBuf, sizeof(state.renameBuf), "%s",
                   utf(p.filename()).c_str());
          state.startRenameFocus = true;
        }
        if (ui::MenuItem("Импорт модели...")) {
          if (cb.browseImport)
            cb.browseImport();
        }
        ui::Separator();
        if (ui::MenuItem("Открыть в проводнике"))
          openInExplorer(state.currentDir);
        ui::EndPopup();
      }

      std::string queryLow = lowerStr(state.search);
      std::vector<fs::path> entries;
      if (!queryLow.empty()) {
        for (const auto &p : state.allRecursiveFiles) {
          if (matchesFilter(p, state.filter) &&
              lowerStr(utf(p.filename())).find(queryLow) != std::string::npos)
            entries.push_back(p);
        }
      } else {
        for (const auto &d : state.subDirs)
          if (matchesFilter(d, state.filter))
            entries.push_back(d);
        for (const auto &f : state.items)
          if (matchesFilter(f, state.filter))
            entries.push_back(f);
      }

      if (entries.empty()) {
        ImVec2 avail = ui::GetContentRegionAvail();
        ImVec2 p = ui::GetCursorScreenPos();
        ImVec2 c{p.x + avail.x * 0.5f, p.y + avail.y * 0.44f};
        drawIcon(ui::GetWindowDrawList(), Icon::Download, c, 28.f,
                 toU32(pal.accent, 0.7f), 1.6f);
        const char *msg = "Перетащите сюда GLB / glTF / Lua или ПКМ для создания";
        ImVec2 ts = ui::CalcTextSize(msg);
        ui::SetCursorScreenPos({c.x - ts.x * 0.5f, c.y + 22.f});
        ui::TextColored(pal.textMuted, "%s", msg);
        ui::SetCursorScreenPos({c.x - 70.f, c.y + 46.f});
        ui::BeginDisabled(playing);
        if (ui::Button("Импорт модели", {140.f, 26.f}) && cb.browseImport)
          cb.browseImport();
        ui::EndDisabled();
      } else if (prefs.assetsGridView) {
        float cell = prefs.assetThumbnailSize;
        float pad = 10.f;
        float availW = std::max(cell + pad, ui::GetContentRegionAvail().x);
        int cols = std::max(1, int(availW / (cell + pad)));
        for (int i = 0; i < int(entries.size()); ++i) {
          if (i % cols != 0)
            ui::SameLine(0.f, pad);
          const fs::path &p = entries[i];
          bool isDir = fs::is_directory(p);
          bool isSel = (state.selectedPath == p);
          std::string name = utf(p.filename());
          auto [ic, icCol] = assetIcon(p, isDir, pal);

          ui::PushID(i);
          ImVec2 pos = ui::GetCursorScreenPos();
          float cardH = cell + 24.f;
          bool clicked = ui::InvisibleButton("##tile", {cell, cardH});
          bool hov = ui::IsItemHovered();
          bool dbl = hov && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
          if (clicked)
            state.selectedPath = p;

          auto *dl = ui::GetWindowDrawList();
          dl->AddRectFilled(
              pos, {pos.x + cell, pos.y + cardH},
              toU32(isSel ? pal.accentSoft : hov ? pal.bgHover : pal.bgSurface),
              5.f);
          if (isSel)
            dl->AddRect(pos, {pos.x + cell, pos.y + cardH}, toU32(pal.accent),
                        5.f, 0, 1.3f);

          // Thumbnail or crisp vector icon
          ImVec2 iconCenter{pos.x + cell * 0.5f, pos.y + cell * 0.48f};
          auto tit = state.thumbnails.find(utf(p));
          if (!isDir && tit != state.thumbnails.end() &&
              tit->second.gpu.id != 0 && tit->second.imguiDesc != nullptr) {
            float tw = float(tit->second.gpu.width);
            float th = float(tit->second.gpu.height);
            float sc = std::min((cell - 12.f) / std::max(1.f, tw),
                                (cell - 12.f) / std::max(1.f, th));
            ImVec2 half{tw * sc * 0.5f, th * sc * 0.5f};
            dl->AddImage(
                ImTextureID(reinterpret_cast<intptr_t>(tit->second.imguiDesc)),
                {iconCenter.x - half.x, iconCenter.y - half.y},
                {iconCenter.x + half.x, iconCenter.y + half.y});
          } else {
            drawIcon(dl, ic, iconCenter, cell * 0.42f, toU32(icCol), 1.6f);
          }

          // Label (or inline rename input)
          if (state.renamingPath == p) {
            ui::SetCursorScreenPos({pos.x + 2.f, pos.y + cell + 2.f});
            ui::SetNextItemWidth(cell - 4.f);
            if (state.startRenameFocus) {
              ui::SetKeyboardFocusHere();
              state.startRenameFocus = false;
            }
            if (ui::InputText("##rn", state.renameBuf, sizeof(state.renameBuf),
                              ImGuiInputTextFlags_EnterReturnsTrue |
                                  ImGuiInputTextFlags_AutoSelectAll)) {
              fs::path dst = p.parent_path() / fs::u8path(state.renameBuf);
              if (moveAssetPreservingGuid(p, dst)) {
                state.selectedPath = dst;
                state.refresh();
              }
              state.renamingPath.clear();
            } else if (ui::IsKeyPressed(ImGuiKey_Escape)) {
              state.renamingPath.clear();
            }
          } else {
            if (fonts.small)
              ui::PushFont(fonts.small);
            std::string label = name;
            if (ui::CalcTextSize(label.c_str()).x > cell - 8.f && label.size() > 8) {
              while (label.size() > 5 &&
                     ui::CalcTextSize((label + "..").c_str()).x > cell - 8.f)
                label.pop_back();
              label += "..";
            }
            ImVec2 ts = ui::CalcTextSize(label.c_str());
            dl->AddText({pos.x + (cell - ts.x) * 0.5f, pos.y + cell + 3.f},
                        toU32(pal.text), label.c_str());
            if (fonts.small)
              ui::PopFont();
          }

          showTooltip(utf(p).c_str());
          beginAssetDragPayload(p);

          if (dbl) {
            if (isDir)
              state.navigate(p);
            else {
              std::string e = lowerExt(p);
              if (isModelExt(e) && !playing && cb.importModel)
                cb.importModel(p);
              else if (isProjectExt(e) && !playing && cb.openProject)
                cb.openProject(p);
              else if (isScriptExt(e) && cb.openInExternalEditor)
                cb.openInExternalEditor(p);
            }
          }

          if (ui::BeginPopupContextItem("##actx")) {
            if (isDir && ui::MenuItem("Открыть"))
              state.navigate(p);
            std::string e = lowerExt(p);
            if (isModelExt(e) && ui::MenuItem("Добавить в сцену", nullptr, false, !playing))
              if (cb.importModel)
                cb.importModel(p);
            if (isScriptExt(e)) {
              if (ui::MenuItem("Открыть во внешнем редакторе"))
                if (cb.openInExternalEditor)
                  cb.openInExternalEditor(p);
              if (ui::MenuItem("Назначить выбранному объекту", nullptr, false, !playing))
                if (cb.assignScriptToSelected)
                  cb.assignScriptToSelected(p);
            }
            if (isProjectExt(e) && ui::MenuItem("Открыть проект", nullptr, false, !playing))
              if (cb.openProject)
                cb.openProject(p);
            ui::Separator();
            if (ui::MenuItem("Переименовать (GUID сохранён)")) {
              state.renamingPath = p;
              snprintf(state.renameBuf, sizeof(state.renameBuf), "%s",
                       name.c_str());
              state.startRenameFocus = true;
            }
            if (!isDir && ui::MenuItem("Дублировать")) {
              fs::path dst = p.parent_path() /
                             (p.stem().wstring() + L"_copy" + p.extension().wstring());
              std::error_code ec;
              fs::copy_file(p, dst, fs::copy_options::none, ec);
              state.refresh();
            }
            if (ui::MenuItem("Показать в проводнике"))
              openInExplorer(p);
            ui::Separator();
            if (ui::MenuItem("Удалить")) {
              if (removeAssetWithMeta(p))
                state.refresh();
            }
            ui::EndPopup();
          }
          ui::PopID();
        }
      } else {
        // List view
        if (ui::BeginTable("##alist", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                               ImGuiTableFlags_ScrollY)) {
          ui::TableSetupColumn("Имя", ImGuiTableColumnFlags_WidthStretch);
          ui::TableSetupColumn("Тип", ImGuiTableColumnFlags_WidthFixed, 76.f);
          ui::TableSetupColumn("Размер", ImGuiTableColumnFlags_WidthFixed, 84.f);
          ui::TableHeadersRow();
          for (int i = 0; i < int(entries.size()); ++i) {
            const fs::path &p = entries[i];
            bool isDir = fs::is_directory(p);
            auto [ic, icCol] = assetIcon(p, isDir, pal);
            ui::TableNextRow();
            ui::TableSetColumnIndex(0);
            ui::PushID(i);
            bool sel = state.selectedPath == p;
            std::string label = "     " + utf(p.filename());
            ImVec2 rp = ui::GetCursorScreenPos();
            if (ui::Selectable(label.c_str(), sel,
                               ImGuiSelectableFlags_SpanAllColumns |
                                   ImGuiSelectableFlags_AllowDoubleClick)) {
              state.selectedPath = p;
              if (ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (isDir)
                  state.navigate(p);
                else {
                  std::string e = lowerExt(p);
                  if (isModelExt(e) && !playing && cb.importModel)
                    cb.importModel(p);
                  else if (isScriptExt(e) && cb.openInExternalEditor)
                    cb.openInExternalEditor(p);
                  else if (isProjectExt(e) && !playing && cb.openProject)
                    cb.openProject(p);
                }
              }
            }
            drawIcon(ui::GetWindowDrawList(), ic, {rp.x + 9.f, rp.y + 9.f},
                     13.f, toU32(icCol), 1.3f);
            beginAssetDragPayload(p);
            ui::TableSetColumnIndex(1);
            ui::TextColored(pal.textMuted, "%s",
                            isDir ? "Папка" : lowerExt(p).c_str());
            ui::TableSetColumnIndex(2);
            if (!isDir) {
              std::error_code ec;
              uintmax_t sz = fs::file_size(p, ec);
              if (fonts.monoSmall)
                ui::PushFont(fonts.monoSmall);
              if (sz >= 1024 * 1024)
                ui::TextColored(pal.textDim, "%.1f MiB",
                                double(sz) / (1024.0 * 1024.0));
              else
                ui::TextColored(pal.textDim, "%llu KiB",
                                static_cast<unsigned long long>((sz + 1023) / 1024));
              if (fonts.monoSmall)
                ui::PopFont();
            }
            ui::PopID();
          }
          ui::EndTable();
        }
      }
    }
    ui::EndChild();
    ui::EndTable();
  }

  ui::End();
  ui::PopStyleVar();
}

} // namespace fr
