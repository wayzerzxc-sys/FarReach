#pragma once
#include "../tools/EditorPrefs.hpp"
#include "../ui/Theme.hpp"
#include <Game.hpp>
#include <Runtime.hpp>
#include <filesystem>
#include <functional>
#include <future>
#include <string>
#include <unordered_map>
#include <vector>

namespace fr {

enum class AssetFilter { All = 0, Models, Scripts, Images, Audio, Projects };
enum class AssetSort { NameAsc = 0, NameDesc, Type, Size };

struct ThumbnailEntry {
  GpuTextureHandle gpu{};
  void *imguiDesc = nullptr; // VkDescriptorSet registered via ImGui_ImplVulkan_AddTexture
  fs::file_time_type mtime{};
  bool failed = false;
  bool loading = false;
};

struct RetiredThumb {
  uint64_t gpuId = 0;
  void *imguiDesc = nullptr;
  uint64_t retireFrame = 0;
};

struct PendingThumb {
  fs::path path;
  fs::file_time_type mtime{};
  std::future<Image> future;
};

struct AssetBrowserPanelState {
  fs::path root;
  fs::path currentDir;
  std::vector<fs::path> backHistory;
  std::vector<fs::path> forwardHistory;

  // Cached directory entries (only refreshed on navigation / action / button)
  std::vector<fs::path> subDirs;
  std::vector<fs::path> items;
  std::vector<fs::path> allRecursiveFiles; // For Ctrl+P quick finder
  bool dirty = true;

  char search[128]{};
  AssetFilter filter = AssetFilter::All;
  AssetSort sort = AssetSort::NameAsc;

  fs::path selectedPath;
  fs::path renamingPath;
  char renameBuf[256]{};
  bool startRenameFocus = false;

  // Thumbnail cache (async decoded off-thread, uploaded capped per frame)
  std::unordered_map<std::string, ThumbnailEntry> thumbnails;
  std::vector<PendingThumb> pendingThumbs;
  std::vector<RetiredThumb> retiredThumbs;
  uint64_t thumbFrame = 0;

  void setRoot(const fs::path &newRoot);
  void navigate(const fs::path &dir, bool pushHistory = true);
  void refresh();
  void clearThumbnails(Engine &engine, bool immediate = false);
  void pumpThumbnails(Engine &engine, Jobs &jobs);
};

struct AssetBrowserCallbacks {
  std::function<void(const fs::path &)> importModel;
  std::function<void(const fs::path &)> openProject;
  std::function<void(const fs::path &)> assignScriptToSelected;
  std::function<void(const fs::path &)> openInExternalEditor;
  std::function<void(const std::string &, bool isError)> notify;
  std::function<void()> browseImport;
};

void drawAssetBrowserPanel(AssetBrowserPanelState &state, EditorPrefs &prefs,
                           Engine &engine, Jobs &jobs, bool playing,
                           const ThemePalette &pal, const EditorFonts &fonts,
                           const AssetBrowserCallbacks &cb, bool *open);

} // namespace fr
