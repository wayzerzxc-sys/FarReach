#include "ui_render.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <imgui_impl_vulkan.h>
#include <stb_image.h>
#include <unordered_map>
#include <vector>

namespace fr {
namespace {

ImU32 packCol(const glm::vec4 &c, float alphaMul = 1.f) {
  auto ch = [](float v) {
    return uint32_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
  };
  return IM_COL32(ch(c.r), ch(c.g), ch(c.b), ch(c.a * alphaMul));
}

glm::vec4 mulAlpha(glm::vec4 c, float a) {
  c.a *= std::clamp(a, 0.f, 1.f);
  return c;
}

UIRect transformRect(const UIRect &r, const UIResolvedStyle &s) {
  float cx = r.x + r.w * 0.5f + s.offsetX;
  float cy = r.y + r.h * 0.5f + s.offsetY;
  float sx = s.scale * s.scaleX;
  float sy = s.scale * s.scaleY;
  float w = r.w * sx;
  float h = r.h * sy;
  return {cx - w * 0.5f, cy - h * 0.5f, w, h};
}

ImDrawFlags cornerFlags(const UIRadius &r) {
  return (r.tl > 0.f ? ImDrawFlags_RoundCornersTopLeft : 0) |
         (r.tr > 0.f ? ImDrawFlags_RoundCornersTopRight : 0) |
         (r.br > 0.f ? ImDrawFlags_RoundCornersBottomRight : 0) |
         (r.bl > 0.f ? ImDrawFlags_RoundCornersBottomLeft : 0);
}

void drawRoundedShadow(ImDrawList *d, const UIRect &r, const UIRadius &rad,
                       const UIShadow &sh, float scale, float alpha) {
  if (!sh.enabled || sh.color.a * alpha <= 0.004f)
    return;
  const float blur = std::max(0.f, sh.blur * scale);
  const float spread = sh.spread * scale;
  const float ox = sh.offsetX * scale;
  const float oy = sh.offsetY * scale;
  const int rings = blur > 1.f ? std::clamp(int(blur / 3.f), 3, 7) : 1;
  const float avgR = rad.maxVal() * scale;
  for (int i = rings; i >= 1; --i) {
    float t = float(i) / float(rings);
    float expand = spread + blur * t;
    float a = (sh.color.a * alpha) * (1.f - t * 0.72f) * (1.6f / float(rings));
    ImVec2 p0{r.x + ox - expand, r.y + oy - expand};
    ImVec2 p1{r.right() + ox + expand, r.bottom() + oy + expand};
    d->AddRectFilled(p0, p1, packCol(sh.color, a / std::max(sh.color.a, 1e-4f)),
                     avgR + expand * 0.6f);
  }
}

void drawRoundedGlow(ImDrawList *d, const UIRect &r, const UIRadius &rad,
                     const UIGlow &gl, float scale, float alpha) {
  if (!gl.enabled || gl.size <= 0.1f || gl.color.a * gl.intensity * alpha <= 0.004f)
    return;
  const float sz = gl.size * scale;
  const int rings = std::clamp(int(sz / 2.5f), 3, 6);
  const float avgR = rad.maxVal() * scale;
  for (int i = rings; i >= 1; --i) {
    float t = float(i) / float(rings);
    float expand = sz * t;
    float ringA =
        std::clamp(gl.color.a * gl.intensity * alpha * (1.f - t * 0.78f) *
                       (1.3f / float(rings)),
                   0.f, 1.f);
    ImVec2 p0{r.x - expand, r.y - expand};
    ImVec2 p1{r.right() + expand, r.bottom() + expand};
    d->AddRectFilled(p0, p1, IM_COL32(int(gl.color.r * 255), int(gl.color.g * 255),
                                      int(gl.color.b * 255), int(ringA * 255)),
                     avgR + expand * 0.65f);
  }
}

void addRoundedRectPath(ImDrawList *d, ImVec2 a, ImVec2 b, const UIRadius &rad,
                        float scale) {
  float maxR = std::min((b.x - a.x), (b.y - a.y)) * 0.5f;
  float tl = std::clamp(rad.tl * scale, 0.f, maxR);
  float tr = std::clamp(rad.tr * scale, 0.f, maxR);
  float br = std::clamp(rad.br * scale, 0.f, maxR);
  float bl = std::clamp(rad.bl * scale, 0.f, maxR);
  if (tl <= 0.f && tr <= 0.f && br <= 0.f && bl <= 0.f) {
    d->PathRect(a, b);
    return;
  }
  constexpr int seg = 6;
  constexpr float hpi = 1.5707963f;
  if (tl > 0.f)
    d->PathArcTo({a.x + tl, a.y + tl}, tl, hpi * 2.f, hpi * 3.f, seg);
  else
    d->PathLineTo({a.x, a.y});
  if (tr > 0.f)
    d->PathArcTo({b.x - tr, a.y + tr}, tr, hpi * 3.f, hpi * 4.f, seg);
  else
    d->PathLineTo({b.x, a.y});
  if (br > 0.f)
    d->PathArcTo({b.x - br, b.y - br}, br, 0.f, hpi, seg);
  else
    d->PathLineTo({b.x, b.y});
  if (bl > 0.f)
    d->PathArcTo({a.x + bl, b.y - bl}, bl, hpi, hpi * 2.f, seg);
  else
    d->PathLineTo({a.x, b.y});
}

void drawBackgroundFill(ImDrawList *d, const UIRect &r,
                        const UIResolvedStyle &s, float scale, float alpha) {
  ImVec2 a{r.x, r.y}, b{r.right(), r.bottom()};
  if (b.x <= a.x || b.y <= a.y)
    return;
  if (s.gradient.enabled) {
    if (s.gradient.from.a * alpha <= 0.003f &&
        s.gradient.to.a * alpha <= 0.003f)
      return;
    int vtxStart = d->VtxBuffer.Size;
    addRoundedRectPath(d, a, b, s.radius, scale);
    d->PathFillConvex(IM_COL32_WHITE);
    int vtxEnd = d->VtxBuffer.Size;
    float rad = glm::radians(s.gradient.angleDeg);
    glm::vec2 dir{std::cos(rad), std::sin(rad)};
    float cx = (a.x + b.x) * 0.5f, cy = (a.y + b.y) * 0.5f;
    float halfExtent =
        (std::abs(dir.x) * (b.x - a.x) + std::abs(dir.y) * (b.y - a.y)) * 0.5f;
    float invExt = halfExtent > 1e-4f ? 0.5f / halfExtent : 0.f;
    for (int i = vtxStart; i < vtxEnd; ++i) {
      auto &v = d->VtxBuffer[i];
      float t = std::clamp(
          ((v.pos.x - cx) * dir.x + (v.pos.y - cy) * dir.y) * invExt + 0.5f,
          0.f, 1.f);
      glm::vec4 c = s.gradient.from + (s.gradient.to - s.gradient.from) * t;
      v.col = packCol(c, alpha);
    }
    return;
  }
  if (s.background.a * alpha <= 0.003f)
    return;
  if (s.radius.uniform()) {
    float rnd = std::min(s.radius.tl * scale, std::min(r.w, r.h) * 0.5f);
    d->AddRectFilled(a, b, packCol(s.background, alpha), rnd);
  } else {
    addRoundedRectPath(d, a, b, s.radius, scale);
    d->PathFillConvex(packCol(s.background, alpha));
  }
}

void drawBorderStroke(ImDrawList *d, const UIRect &r, const UIResolvedStyle &s,
                      float scale, float alpha) {
  float bw = s.borderWidth * scale;
  if (bw <= 0.1f || s.borderColor.a * alpha <= 0.003f)
    return;
  ImVec2 a{r.x, r.y}, b{r.right(), r.bottom()};
  if (s.radius.uniform()) {
    float rnd = std::min(s.radius.tl * scale, std::min(r.w, r.h) * 0.5f);
    d->AddRect(a, b, packCol(s.borderColor, alpha), rnd, 0, bw);
  } else {
    addRoundedRectPath(d, a, b, s.radius, scale);
    d->PathStroke(packCol(s.borderColor, alpha), ImDrawFlags_Closed, bw);
  }
}

struct CachedTex {
  GpuTextureHandle gpu{};
  VkDescriptorSet desc = VK_NULL_HANDLE;
  fs::file_time_type mtime{};
  uintmax_t size = 0;
  uint64_t lastFrame = 0;
};

struct CachedFont {
  std::unique_ptr<ImFontAtlas> atlas;
  ImFont *font = nullptr;
  GpuTextureHandle gpu{};
  VkDescriptorSet desc = VK_NULL_HANDLE;
  fs::file_time_type mtime{};
  uintmax_t size = 0;
  uint64_t lastFrame = 0;
};

struct RetiredUITex {
  uint64_t gpuId = 0;
  VkDescriptorSet desc = VK_NULL_HANDLE;
  uint64_t retireFrame = 0;
};

// Rich text spans: [color=#RRGGBB]...[/color], [b]...[/b], [size=24]...[/size]
struct RichSpan {
  std::string text;
  glm::vec4 color;
  float size;
  bool bold = false;
};

std::vector<RichSpan> parseRichText(const std::string &src,
                                    const glm::vec4 &baseColor,
                                    float baseSize, bool baseBold) {
  std::vector<RichSpan> spans;
  std::vector<glm::vec4> colorStack{baseColor};
  std::vector<float> sizeStack{baseSize};
  std::vector<bool> boldStack{baseBold};
  std::string buf;
  auto flush = [&]() {
    if (!buf.empty()) {
      spans.push_back({std::move(buf), colorStack.back(), sizeStack.back(),
                       boldStack.back()});
      buf.clear();
    }
  };
  for (size_t i = 0; i < src.size(); ++i) {
    if (src[i] == '[') {
      size_t end = src.find(']', i + 1);
      if (end != std::string::npos && end - i < 40) {
        std::string tag = src.substr(i + 1, end - i - 1);
        if (tag == "b") {
          flush();
          boldStack.push_back(true);
          i = end;
          continue;
        } else if (tag == "/b") {
          flush();
          if (boldStack.size() > 1)
            boldStack.pop_back();
          i = end;
          continue;
        } else if (tag == "/color") {
          flush();
          if (colorStack.size() > 1)
            colorStack.pop_back();
          i = end;
          continue;
        } else if (tag == "/size") {
          flush();
          if (sizeStack.size() > 1)
            sizeStack.pop_back();
          i = end;
          continue;
        } else if (tag.starts_with("color=")) {
          if (auto c = parseColor(tag.substr(6))) {
            flush();
            colorStack.push_back(*c);
            i = end;
            continue;
          }
        } else if (tag.starts_with("size=")) {
          try {
            float sz = std::clamp(std::stof(tag.substr(5)), 6.f, 200.f);
            flush();
            sizeStack.push_back(sz);
            i = end;
            continue;
          } catch (...) {
          }
        }
      }
    }
    buf.push_back(src[i]);
  }
  flush();
  return spans;
}

void drawTextWithFont(ImDrawList *d, ImFont *font, float fontSize, ImVec2 pos,
                      ImU32 col, const char *text, float wrapWidth = 0.f) {
  if (!font || !text || !text[0] || (col & IM_COL32_A_MASK) == 0)
    return;
  ImTextureID atlasTex = font->ContainerAtlas ? font->ContainerAtlas->TexID : 0;
  bool pushed = false;
  if (atlasTex != 0 && atlasTex != d->_CmdHeader.TextureId) {
    d->PushTextureID(atlasTex);
    pushed = true;
  }
  d->AddText(font, fontSize, pos, col, text, nullptr, wrapWidth);
  if (pushed)
    d->PopTextureID();
}

void drawImageWithTex(ImDrawList *d, const CachedTex &tex, const UIRect &r,
                      const UIResolvedStyle &s, float scale, float alpha) {
  if (tex.desc == VK_NULL_HANDLE || tex.gpu.width == 0 || tex.gpu.height == 0)
    return;
  ImU32 tint = packCol(s.tint, alpha);
  const float tw = float(tex.gpu.width);
  const float th = float(tex.gpu.height);

  // Nine-slice scaling
  if (s.nineSlice.left > 0.f || s.nineSlice.right > 0.f ||
      s.nineSlice.top > 0.f || s.nineSlice.bottom > 0.f) {
    float sl = std::clamp(s.nineSlice.left, 0.f, tw * 0.49f);
    float sr = std::clamp(s.nineSlice.right, 0.f, tw * 0.49f);
    float st = std::clamp(s.nineSlice.top, 0.f, th * 0.49f);
    float sb = std::clamp(s.nineSlice.bottom, 0.f, th * 0.49f);
    float ss = s.sliceScale * scale;
    float xs[4] = {r.x, r.x + sl * ss, r.right() - sr * ss, r.right()};
    float ys[4] = {r.y, r.y + st * ss, r.bottom() - sb * ss, r.bottom()};
    if (xs[1] > xs[2])
      xs[1] = xs[2] = (r.x + r.right()) * 0.5f;
    if (ys[1] > ys[2])
      ys[1] = ys[2] = (r.y + r.bottom()) * 0.5f;
    float us[4] = {0.f, sl / tw, 1.f - sr / tw, 1.f};
    float vs[4] = {0.f, st / th, 1.f - sb / th, 1.f};
    for (int gy = 0; gy < 3; ++gy) {
      for (int gx = 0; gx < 3; ++gx) {
        if (xs[gx + 1] <= xs[gx] || ys[gy + 1] <= ys[gy])
          continue;
        d->AddImage((ImTextureID)tex.desc, {xs[gx], ys[gy]},
                    {xs[gx + 1], ys[gy + 1]}, {us[gx], vs[gy]},
                    {us[gx + 1], vs[gy + 1]}, tint);
      }
    }
    return;
  }

  ImVec2 p0{r.x, r.y}, p1{r.right(), r.bottom()};
  ImVec2 uv0{0, 0}, uv1{1, 1};
  if (s.imageFit == UIImageFit::Cover && r.w > 0.f && r.h > 0.f) {
    float srcAspect = tw / th;
    float dstAspect = r.w / r.h;
    if (srcAspect > dstAspect) {
      float half = (dstAspect / srcAspect) * 0.5f;
      uv0.x = 0.5f - half;
      uv1.x = 0.5f + half;
    } else {
      float half = (srcAspect / dstAspect) * 0.5f;
      uv0.y = 0.5f - half;
      uv1.y = 0.5f + half;
    }
  } else if (s.imageFit == UIImageFit::Contain && r.w > 0.f && r.h > 0.f) {
    float srcAspect = tw / th;
    float dstAspect = r.w / r.h;
    if (srcAspect > dstAspect) {
      float nh = r.w / srcAspect;
      p0.y = r.y + (r.h - nh) * 0.5f;
      p1.y = p0.y + nh;
    } else {
      float nw = r.h * srcAspect;
      p0.x = r.x + (r.w - nw) * 0.5f;
      p1.x = p0.x + nw;
    }
  }

  if (s.radius.maxVal() > 0.1f && s.radius.uniform()) {
    float rnd = std::min(s.radius.tl * scale, std::min(r.w, r.h) * 0.5f);
    d->AddImageRounded((ImTextureID)tex.desc, p0, p1, uv0, uv1, tint, rnd);
  } else {
    d->AddImage((ImTextureID)tex.desc, p0, p1, uv0, uv1, tint);
  }
}

} // namespace

struct UIRenderer::Impl {
  std::unordered_map<std::string, CachedTex> texCache;
  std::unordered_map<uint64_t, CachedTex> dynamicTexCache;
  std::unordered_map<std::string, CachedFont> fontCache;
  std::vector<RetiredUITex> retired;
  uint64_t frame = 0;
  bool prevPadUp = false, prevPadDown = false, prevPadLeft = false,
       prevPadRight = false, prevPadA = false, prevPadB = false,
       prevPadLB = false, prevPadRB = false;

  void flushRetired(Engine &engine, bool forceAll = false) {
    for (size_t i = 0; i < retired.size();) {
      if (forceAll || frame >= retired[i].retireFrame) {
        if (retired[i].desc != VK_NULL_HANDLE)
          ImGui_ImplVulkan_RemoveTexture(retired[i].desc);
        if (retired[i].gpuId != 0)
          engine.destroyUITexture(retired[i].gpuId);
        retired.erase(retired.begin() + i);
      } else {
        ++i;
      }
    }
  }

  void clear(Engine &engine) {
    for (auto &[_, t] : texCache)
      retired.push_back({t.gpu.id, t.desc, frame});
    texCache.clear();
    for (auto &[_, t] : dynamicTexCache)
      retired.push_back({0, t.desc, frame}); // externally owned by Engine
    dynamicTexCache.clear();
    for (auto &[_, f] : fontCache)
      retired.push_back({f.gpu.id, f.desc, frame});
    fontCache.clear();
    flushRetired(engine, true);
  }

  void releaseUnused(Engine &engine) {
    for (auto it = texCache.begin(); it != texCache.end();) {
      if (frame - it->second.lastFrame > 120) {
        retired.push_back({it->second.gpu.id, it->second.desc, frame + 4});
        it = texCache.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = dynamicTexCache.begin(); it != dynamicTexCache.end();) {
      if (frame - it->second.lastFrame > 60) {
        retired.push_back({0, it->second.desc, frame + 4});
        it = dynamicTexCache.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = fontCache.begin(); it != fontCache.end();) {
      if (frame - it->second.lastFrame > 300) {
        retired.push_back({it->second.gpu.id, it->second.desc, frame + 4});
        it = fontCache.erase(it);
      } else {
        ++it;
      }
    }
  }

  const CachedTex *loadDynamicTex(Engine &engine, uint64_t id) {
    if (id == 0)
      return nullptr;
    auto gpu = engine.uiTexture(id);
    if (gpu.id == 0 || !gpu.imageView || !gpu.sampler) {
      if (auto it = dynamicTexCache.find(id); it != dynamicTexCache.end()) {
        retired.push_back({0, it->second.desc, frame + 4});
        dynamicTexCache.erase(it);
      }
      return nullptr;
    }
    if (auto it = dynamicTexCache.find(id); it != dynamicTexCache.end()) {
      if (it->second.gpu.imageView == gpu.imageView &&
          it->second.gpu.width == gpu.width &&
          it->second.gpu.height == gpu.height) {
        it->second.lastFrame = frame;
        return &it->second;
      }
      retired.push_back({0, it->second.desc, frame + 4});
      dynamicTexCache.erase(it);
    }
    VkDescriptorSet desc = ImGui_ImplVulkan_AddTexture(
        static_cast<VkSampler>(gpu.sampler),
        static_cast<VkImageView>(gpu.imageView),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    CachedTex ct{gpu, desc, {}, 0, frame};
    auto [it, _] = dynamicTexCache.emplace(id, ct);
    return &it->second;
  }

  const CachedTex *loadTex(Engine &engine, const fs::path &root,
                           const std::string &rawPath) {
    if (rawPath.empty())
      return nullptr;
    fs::path resolved = resolveProjectPath(root, root, rawPath);
    if (resolved.empty())
      return nullptr;
    std::string key = utf(resolved);
    std::error_code ec;
    auto mtime = fs::last_write_time(resolved, ec);
    auto fsize = fs::file_size(resolved, ec);
    if (auto it = texCache.find(key); it != texCache.end()) {
      if (it->second.mtime == mtime && it->second.size == fsize) {
        it->second.lastFrame = frame;
        return &it->second;
      }
      retired.push_back({it->second.gpu.id, it->second.desc, frame + 4});
      texCache.erase(it);
    }
    int w = 0, h = 0, ch = 0;
    stbi_uc *pixels = stbi_load(key.c_str(), &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
      if (pixels)
        stbi_image_free(pixels);
      return nullptr;
    }
    auto gpu = engine.createUITexture(uint32_t(w), uint32_t(h), pixels, true);
    stbi_image_free(pixels);
    VkDescriptorSet desc = ImGui_ImplVulkan_AddTexture(
        static_cast<VkSampler>(gpu.sampler),
        static_cast<VkImageView>(gpu.imageView),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    CachedTex ct{gpu, desc, mtime, fsize, frame};
    auto [it, _] = texCache.emplace(key, ct);
    return &it->second;
  }

  ImFont *loadFont(Engine &engine, const fs::path &root,
                   const std::string &rawPath, ImFont *fallback) {
    if (rawPath.empty())
      return fallback;
    fs::path resolved = resolveProjectPath(root, root, rawPath);
    if (resolved.empty())
      return fallback;
    std::string key = utf(resolved);
    std::error_code ec;
    auto mtime = fs::last_write_time(resolved, ec);
    auto fsize = fs::file_size(resolved, ec);
    if (auto it = fontCache.find(key); it != fontCache.end()) {
      if (it->second.mtime == mtime && it->second.size == fsize) {
        it->second.lastFrame = frame;
        return it->second.font ? it->second.font : fallback;
      }
      retired.push_back({it->second.gpu.id, it->second.desc, frame + 4});
      fontCache.erase(it);
    }
    auto atlas = std::make_unique<ImFontAtlas>();
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    ImFont *f = atlas->AddFontFromFileTTF(
        key.c_str(), 36.f, &cfg, atlas->GetGlyphRangesCyrillic());
    if (!f)
      return fallback;
    unsigned char *rgba = nullptr;
    int aw = 0, ah = 0;
    atlas->GetTexDataAsRGBA32(&rgba, &aw, &ah);
    if (!rgba || aw <= 0 || ah <= 0)
      return fallback;
    auto gpu =
        engine.createUITexture(uint32_t(aw), uint32_t(ah), rgba, false);
    VkDescriptorSet desc = ImGui_ImplVulkan_AddTexture(
        static_cast<VkSampler>(gpu.sampler),
        static_cast<VkImageView>(gpu.imageView),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    atlas->SetTexID((ImTextureID)desc);
    CachedFont cf;
    cf.atlas = std::move(atlas);
    cf.font = f;
    cf.gpu = gpu;
    cf.desc = desc;
    cf.mtime = mtime;
    cf.size = fsize;
    cf.lastFrame = frame;
    auto [it, _] = fontCache.emplace(key, std::move(cf));
    return it->second.font;
  }

  UIInputFrame collectInput(Engine &engine, float vx, float vy, float vw,
                            float vh, bool interactive) {
    auto &io = ImGui::GetIO();
    UIInputFrame in;
    in.vx = vx;
    in.vy = vy;
    in.vw = vw;
    in.vh = vh;
    auto [sx, sy] = engine.contentScale();
    in.dpiScale = std::max(sx, sy);
    in.mouseX = io.MousePos.x;
    in.mouseY = io.MousePos.y;
    in.mouseDown = interactive && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    in.mouseClicked =
        interactive && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    in.mouseReleased =
        interactive && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    in.rightClicked =
        interactive && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    in.mouseWheel = interactive ? io.MouseWheel : 0.f;
    in.interactive = interactive;
    if (interactive) {
      for (int i = 0; i < io.InputQueueCharacters.Size; ++i)
        in.typedChars.push_back(uint32_t(io.InputQueueCharacters[i]));
      in.keyBackspace = ImGui::IsKeyPressed(ImGuiKey_Backspace, true);
      in.keyDelete = ImGui::IsKeyPressed(ImGuiKey_Delete, true);
      in.keyEnter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                    ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
      in.keyEscape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
      in.keyTab = ImGui::IsKeyPressed(ImGuiKey_Tab, false);
      in.keyLeft = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true);
      in.keyRight = ImGui::IsKeyPressed(ImGuiKey_RightArrow, true);
      in.keyUp = ImGui::IsKeyPressed(ImGuiKey_UpArrow, true);
      in.keyDown = ImGui::IsKeyPressed(ImGuiKey_DownArrow, true);
      in.keyHome = ImGui::IsKeyPressed(ImGuiKey_Home, false);
      in.keyEnd = ImGui::IsKeyPressed(ImGuiKey_End, false);
      in.keyShift = io.KeyShift;
      in.keyCtrl = io.KeyCtrl;
      in.keyAlt = io.KeyAlt;
      GLFWgamepadstate pad{};
      for (int id = 0; id <= GLFW_JOYSTICK_LAST; ++id) {
        if (glfwGetGamepadState(id, &pad)) {
          bool up = pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] ||
                    pad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] < -0.55f;
          bool down = pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] ||
                      pad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] > 0.55f;
          bool left = pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] ||
                      pad.axes[GLFW_GAMEPAD_AXIS_LEFT_X] < -0.55f;
          bool right = pad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] ||
                       pad.axes[GLFW_GAMEPAD_AXIS_LEFT_X] > 0.55f;
          bool a = pad.buttons[GLFW_GAMEPAD_BUTTON_A] != 0;
          bool b = pad.buttons[GLFW_GAMEPAD_BUTTON_B] != 0;
          bool lb = pad.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] != 0;
          bool rb = pad.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] != 0;
          in.padUp = up && !prevPadUp;
          in.padDown = down && !prevPadDown;
          in.padLeft = left && !prevPadLeft;
          in.padRight = right && !prevPadRight;
          in.padSubmit = a && !prevPadA;
          in.padCancel = b && !prevPadB;
          in.padPrevTab = lb && !prevPadLB;
          in.padNextTab = rb && !prevPadRB;
          prevPadUp = up;
          prevPadDown = down;
          prevPadLeft = left;
          prevPadRight = right;
          prevPadA = a;
          prevPadB = b;
          prevPadLB = lb;
          prevPadRB = rb;
          break;
        }
      }
    }
    return in;
  }

  void drawWidget(Engine &engine, const fs::path &root, ImDrawList *d,
                  const UIWidget &w, const UIContext &ctx, ImFont *defFont,
                  ImFont *defBold) {
    if (!w.visible)
      return;
    const auto &s = w.display;
    const float alpha = std::clamp(s.opacity, 0.f, 1.f);
    if (alpha <= 0.005f)
      return;
    const float scale = w.resolvedScale;
    const UIRect r = transformRect(w.rect, s);
    const float fsz = std::max(6.f, s.fontSize * scale);
    ImFont *baseF = s.bold ? defBold : defFont;
    ImFont *font = loadFont(engine, root, s.font, baseF);
    ImFont *boldF = s.font.empty() ? defBold : font;

    // Modal backdrop (covers whole viewport before card)
    if (w.type == UIWidgetType::Modal && w.modalOpen) {
      auto vp = ctx.viewportRect();
      d->PushClipRect({vp.x, vp.y}, {vp.right(), vp.bottom()}, false);
      d->AddRectFilled({vp.x, vp.y}, {vp.right(), vp.bottom()},
                       packCol(s.backdropColor, alpha));
      d->PopClipRect();
    }

    // Clip to parent clip rect
    UIRect cr = w.clipRect;
    if (cr.w <= 0.f || cr.h <= 0.f)
      return;
    d->PushClipRect({cr.x, cr.y}, {cr.right(), cr.bottom()}, true);

    // Shadow & glow & background & background image & border
    if (w.type != UIWidgetType::Text && w.type != UIWidgetType::RichText &&
        w.type != UIWidgetType::Separator && w.type != UIWidgetType::Slider &&
        w.type != UIWidgetType::Checkbox && w.type != UIWidgetType::Toggle &&
        w.type != UIWidgetType::Radio && w.type != UIWidgetType::Progress) {
      drawRoundedGlow(d, r, s.radius, s.glow, scale, alpha);
      drawRoundedShadow(d, r, s.radius, s.shadow, scale, alpha);
      drawBackgroundFill(d, r, s, scale, alpha);
      if (!s.backgroundImage.empty()) {
        if (const auto *tex = loadTex(engine, root, s.backgroundImage))
          drawImageWithTex(d, *tex, r, s, scale, alpha);
      }
      drawBorderStroke(d, r, s, scale, alpha);
    }

    auto alignTextPos = [&](ImVec2 tsz, const UIRect &box) -> ImVec2 {
      float tx = box.x;
      if (s.textAlign == UIAlign::Center)
        tx = box.x + (box.w - tsz.x) * 0.5f;
      else if (s.textAlign == UIAlign::End)
        tx = box.right() - tsz.x;
      float ty = box.y;
      if (s.valign == UIAlign::Center)
        ty = box.y + (box.h - tsz.y) * 0.5f;
      else if (s.valign == UIAlign::End)
        ty = box.bottom() - tsz.y;
      return {tx, ty};
    };

    UIRect inner{r.x + s.padding.left * scale, r.y + s.padding.top * scale,
                 std::max(0.f, r.w - s.padding.hx() * scale),
                 std::max(0.f, r.h - s.padding.vy() * scale)};

    switch (w.type) {
    case UIWidgetType::Panel:
      break;
    case UIWidgetType::Modal: {
      if (!w.text.empty()) {
        ImVec2 tsz = boldF->CalcTextSizeA(fsz * 1.15f, inner.w, 0.f, w.text.c_str());
        drawTextWithFont(d, boldF, fsz * 1.15f,
                         {r.x + s.padding.left * scale, r.y + s.padding.top * scale},
                         packCol(s.color, alpha), w.text.c_str());
        (void)tsz;
      }
      if (w.showCloseButton) {
        float btnSz = 26.f * scale;
        float bx = r.right() - btnSz - 10.f * scale;
        float by = r.y + 10.f * scale;
        float cx = bx + btnSz * 0.5f, cy = by + btnSz * 0.5f;
        float e = 5.5f * scale;
        ImU32 cc = packCol(s.color, alpha * 0.78f);
        d->AddLine({cx - e, cy - e}, {cx + e, cy + e}, cc, 1.8f * scale);
        d->AddLine({cx + e, cy - e}, {cx - e, cy + e}, cc, 1.8f * scale);
      }
      break;
    }
    case UIWidgetType::Text: {
      if (!w.text.empty()) {
        float wrapW = s.wrap ? inner.w : 0.f;
        ImVec2 tsz = font->CalcTextSizeA(fsz, wrapW > 0.f ? wrapW : 10000.f,
                                         wrapW, w.text.c_str());
        ImVec2 pos = alignTextPos(tsz, inner);
        if (s.shadow.enabled)
          drawTextWithFont(d, font, fsz,
                           {pos.x + s.shadow.offsetX * scale,
                            pos.y + s.shadow.offsetY * scale},
                           packCol(s.shadow.color, alpha), w.text.c_str(),
                           wrapW);
        drawTextWithFont(d, font, fsz, pos, packCol(s.color, alpha),
                         w.text.c_str(), wrapW);
      }
      break;
    }
    case UIWidgetType::RichText: {
      if (!w.text.empty()) {
        auto spans = parseRichText(w.text, s.color, s.fontSize, s.bold);
        float x = inner.x, y = inner.y;
        float lineH = fsz * s.lineHeight;
        for (const auto &sp : spans) {
          ImFont *sf = sp.bold ? boldF : font;
          float ssz = std::max(6.f, sp.size * scale);
          size_t start = 0;
          while (start < sp.text.size()) {
            size_t nl = sp.text.find('\n', start);
            std::string seg = nl == std::string::npos
                                  ? sp.text.substr(start)
                                  : sp.text.substr(start, nl - start);
            if (!seg.empty()) {
              ImVec2 segSz = sf->CalcTextSizeA(ssz, 10000.f, 0.f, seg.c_str());
              if (s.wrap && x + segSz.x > inner.right() && x > inner.x) {
                x = inner.x;
                y += lineH;
              }
              drawTextWithFont(d, sf, ssz, {x, y}, packCol(sp.color, alpha),
                               seg.c_str());
              x += segSz.x;
            }
            if (nl == std::string::npos)
              break;
            x = inner.x;
            y += lineH;
            start = nl + 1;
          }
        }
      }
      break;
    }
    case UIWidgetType::Image:
    case UIWidgetType::ImageButton: {
      if (s.textureId != 0) {
        if (const auto *tex = loadDynamicTex(engine, s.textureId))
          drawImageWithTex(d, *tex, inner, s, scale, alpha);
      } else {
        const std::string &img = !s.image.empty() ? s.image : s.icon;
        if (!img.empty()) {
          if (const auto *tex = loadTex(engine, root, img))
            drawImageWithTex(d, *tex, inner, s, scale, alpha);
        }
      }
      break;
    }
    case UIWidgetType::Button: {
      const CachedTex *iconTex =
          !s.icon.empty() ? loadTex(engine, root, s.icon) : nullptr;
      float isz = (s.iconSize > 0.f ? s.iconSize : s.fontSize) * scale;
      ImVec2 tsz = w.text.empty()
                       ? ImVec2{0, 0}
                       : font->CalcTextSizeA(fsz, inner.w, 0.f, w.text.c_str());
      if (iconTex) {
        float gap = w.text.empty() ? 0.f : 8.f * scale;
        if (s.iconPos == UIIconPos::Left || s.iconPos == UIIconPos::Right) {
          float totalW = isz + gap + tsz.x;
          float sx = inner.x + (inner.w - totalW) * 0.5f;
          if (s.textAlign == UIAlign::Start)
            sx = inner.x;
          else if (s.textAlign == UIAlign::End)
            sx = inner.right() - totalW;
          float iy = inner.y + (inner.h - isz) * 0.5f;
          float ty = inner.y + (inner.h - tsz.y) * 0.5f;
          if (s.iconPos == UIIconPos::Left) {
            d->AddImage((ImTextureID)iconTex->desc, {sx, iy},
                        {sx + isz, iy + isz}, {0, 0}, {1, 1},
                        packCol(s.iconColor, alpha));
            drawTextWithFont(d, font, fsz, {sx + isz + gap, ty},
                             packCol(s.color, alpha), w.text.c_str());
          } else {
            drawTextWithFont(d, font, fsz, {sx, ty}, packCol(s.color, alpha),
                             w.text.c_str());
            d->AddImage((ImTextureID)iconTex->desc, {sx + tsz.x + gap, iy},
                        {sx + tsz.x + gap + isz, iy + isz}, {0, 0}, {1, 1},
                        packCol(s.iconColor, alpha));
          }
        } else {
          float totalH = isz + gap + tsz.y;
          float sy = inner.y + (inner.h - totalH) * 0.5f;
          float ix = inner.x + (inner.w - isz) * 0.5f;
          float tx = inner.x + (inner.w - tsz.x) * 0.5f;
          d->AddImage((ImTextureID)iconTex->desc, {ix, sy},
                      {ix + isz, sy + isz}, {0, 0}, {1, 1},
                      packCol(s.iconColor, alpha));
          drawTextWithFont(d, font, fsz, {tx, sy + isz + gap},
                           packCol(s.color, alpha), w.text.c_str());
        }
      } else if (!w.text.empty()) {
        ImVec2 pos = alignTextPos(tsz, inner);
        drawTextWithFont(d, font, fsz, pos, packCol(s.color, alpha),
                         w.text.c_str());
      }
      break;
    }
    case UIWidgetType::Slider: {
      float t = (w.maxValue > w.minValue)
                    ? std::clamp((w.value - w.minValue) /
                                     (w.maxValue - w.minValue),
                                 0.f, 1.f)
                    : 0.f;
      float trackH = (s.barHeight > 0.f ? s.barHeight : 6.f) * scale;
      float thumbR = (s.thumbSize > 0.f ? s.thumbSize : 16.f) * 0.5f * scale;
      float cy = r.y + r.h * 0.5f;
      float tx0 = inner.x;
      float tx1 = inner.right();
      float fillX = tx0 + (tx1 - tx0) * t;
      float rnd = trackH * 0.5f;
      d->AddRectFilled({tx0, cy - rnd}, {tx1, cy + rnd},
                       packCol(s.trackColor, alpha), rnd);
      if (t > 0.001f)
        d->AddRectFilled({tx0, cy - rnd}, {fillX, cy + rnd},
                         packCol(s.accent, alpha), rnd);
      if (w.hovered || w.pressed || w.focused)
        d->AddCircleFilled({fillX, cy}, thumbR + 4.f * scale,
                           packCol(s.accent, alpha * 0.28f));
      d->AddCircleFilled({fillX, cy}, thumbR, packCol(s.thumbColor, alpha));
      if (s.borderWidth > 0.1f)
        d->AddCircle({fillX, cy}, thumbR, packCol(s.borderColor, alpha), 0,
                     s.borderWidth * scale);
      if (w.showValue) {
        char buf[64]{};
        snprintf(buf, sizeof(buf), w.valueFormat.c_str(), w.value);
        ImVec2 vsz = font->CalcTextSizeA(fsz * 0.85f, 200.f, 0.f, buf);
        drawTextWithFont(d, font, fsz * 0.85f,
                         {tx1 - vsz.x, cy - thumbR - vsz.y - 2.f * scale},
                         packCol(s.color, alpha), buf);
      }
      break;
    }
    case UIWidgetType::Checkbox: {
      float box = std::max(18.f, s.fontSize) * scale;
      float bx = inner.x;
      float by = inner.y + (inner.h - box) * 0.5f;
      float rnd = std::min(s.radius.tl * scale, box * 0.35f);
      ImU32 fill =
          w.checked ? packCol(s.accent, alpha) : packCol(s.background, alpha);
      d->AddRectFilled({bx, by}, {bx + box, by + box}, fill, rnd);
      if (s.borderWidth > 0.1f || !w.checked)
        d->AddRect({bx, by}, {bx + box, by + box},
                   packCol(w.checked ? s.accent : s.borderColor, alpha), rnd, 0,
                   std::max(1.f, s.borderWidth) * scale);
      if (w.checked) {
        ImVec2 p1{bx + box * 0.22f, by + box * 0.52f};
        ImVec2 p2{bx + box * 0.42f, by + box * 0.74f};
        ImVec2 p3{bx + box * 0.80f, by + box * 0.28f};
        ImU32 checkCol = IM_COL32(12, 16, 22, int(255 * alpha));
        d->AddLine(p1, p2, checkCol, 2.2f * scale);
        d->AddLine(p2, p3, checkCol, 2.2f * scale);
      }
      if (!w.text.empty()) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, inner.w - box, 0.f, w.text.c_str());
        drawTextWithFont(d, font, fsz,
                         {bx + box + 10.f * scale,
                          inner.y + (inner.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha), w.text.c_str());
      }
      break;
    }
    case UIWidgetType::Toggle: {
      float tw = 46.f * scale, th = 24.f * scale;
      float tx = inner.x;
      float ty = inner.y + (inner.h - th) * 0.5f;
      ImU32 bg =
          w.checked ? packCol(s.accent, alpha) : packCol(s.trackColor, alpha);
      d->AddRectFilled({tx, ty}, {tx + tw, ty + th}, bg, th * 0.5f);
      float knobR = th * 0.38f;
      float kx = w.checked ? (tx + tw - th * 0.5f) : (tx + th * 0.5f);
      d->AddCircleFilled({kx, ty + th * 0.5f}, knobR,
                         packCol(s.thumbColor, alpha));
      if (!w.text.empty()) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, inner.w - tw, 0.f, w.text.c_str());
        drawTextWithFont(d, font, fsz,
                         {tx + tw + 10.f * scale,
                          inner.y + (inner.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha), w.text.c_str());
      }
      break;
    }
    case UIWidgetType::Radio: {
      float rsz = std::max(18.f, s.fontSize) * scale;
      float cx = inner.x + rsz * 0.5f;
      float cy = inner.y + inner.h * 0.5f;
      d->AddCircleFilled({cx, cy}, rsz * 0.5f, packCol(s.background, alpha));
      d->AddCircle({cx, cy}, rsz * 0.5f,
                   packCol(w.checked ? s.accent : s.borderColor, alpha), 0,
                   std::max(1.5f, s.borderWidth) * scale);
      if (w.checked)
        d->AddCircleFilled({cx, cy}, rsz * 0.27f, packCol(s.accent, alpha));
      if (!w.text.empty()) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, inner.w - rsz, 0.f, w.text.c_str());
        drawTextWithFont(d, font, fsz,
                         {inner.x + rsz + 10.f * scale,
                          inner.y + (inner.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha), w.text.c_str());
      }
      break;
    }
    case UIWidgetType::Dropdown: {
      std::string label =
          (w.selectedIndex >= 0 && w.selectedIndex < int(w.items.size()))
              ? w.items[size_t(w.selectedIndex)]
              : w.placeholder;
      if (!label.empty()) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, inner.w - 22.f * scale, 0.f,
                                         label.c_str());
        drawTextWithFont(d, font, fsz,
                         {inner.x, inner.y + (inner.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha), label.c_str());
      }
      // Chevron arrow
      float ax = inner.right() - 8.f * scale;
      float ay = inner.y + inner.h * 0.5f;
      float e = 4.5f * scale;
      ImU32 ac = packCol(s.color, alpha * 0.75f);
      if (w.dropdownOpen) {
        d->AddLine({ax - e, ay + e * 0.5f}, {ax, ay - e * 0.5f}, ac, 1.6f * scale);
        d->AddLine({ax, ay - e * 0.5f}, {ax + e, ay + e * 0.5f}, ac, 1.6f * scale);
      } else {
        d->AddLine({ax - e, ay - e * 0.5f}, {ax, ay + e * 0.5f}, ac, 1.6f * scale);
        d->AddLine({ax, ay + e * 0.5f}, {ax + e, ay - e * 0.5f}, ac, 1.6f * scale);
      }
      break;
    }
    case UIWidgetType::Input: {
      std::string shown;
      bool isPlaceholder = w.text.empty();
      if (isPlaceholder) {
        shown = w.placeholder;
      } else if (w.password) {
        size_t n = 0;
        for (unsigned char c : w.text)
          if ((c & 0xC0) != 0x80)
            ++n;
        for (size_t i = 0; i < n; ++i)
          shown += "\xE2\x80\xA2";
      } else {
        shown = w.text;
      }
      d->PushClipRect({inner.x, inner.y}, {inner.right(), inner.bottom()}, true);
      if (!shown.empty()) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, 10000.f, 0.f, shown.c_str());
        ImVec2 pos{inner.x, inner.y + (inner.h - tsz.y) * 0.5f};
        drawTextWithFont(d, font, fsz, pos,
                         packCol(s.color, alpha * (isPlaceholder ? 0.45f : 1.f)),
                         shown.c_str());
      }
      if (w.focused && !w.readOnly &&
          std::fmod(ctx.clock(), 1.0f) < 0.52f) {
        std::string before = w.password ? shown : w.text.substr(0, std::min(w.caret, w.text.size()));
        float cx = inner.x + (before.empty()
                                  ? 0.f
                                  : font->CalcTextSizeA(fsz, 10000.f, 0.f,
                                                        before.c_str())
                                        .x);
        float ch = std::min(inner.h, fsz * 1.15f);
        float cy = inner.y + (inner.h - ch) * 0.5f;
        d->AddLine({cx, cy}, {cx, cy + ch}, packCol(s.accent, alpha),
                   1.8f * scale);
      }
      d->PopClipRect();
      break;
    }
    case UIWidgetType::Progress: {
      float t = (w.maxValue > w.minValue)
                    ? std::clamp((w.value - w.minValue) /
                                     (w.maxValue - w.minValue),
                                 0.f, 1.f)
                    : std::clamp(w.value, 0.f, 1.f);
      float rnd = std::min(s.radius.tl * scale, r.h * 0.5f);
      d->AddRectFilled({r.x, r.y}, {r.right(), r.bottom()},
                       packCol(s.background, alpha), rnd);
      if (t > 0.001f) {
        UIRect fillR{r.x, r.y, r.w * t, r.h};
        if (s.gradient.enabled) {
          UIResolvedStyle fs = s;
          drawBackgroundFill(d, fillR, fs, scale, alpha);
        } else {
          d->AddRectFilled({fillR.x, fillR.y}, {fillR.right(), fillR.bottom()},
                           packCol(s.accent, alpha), rnd);
        }
      }
      drawBorderStroke(d, r, s, scale, alpha);
      if (!w.text.empty() || w.showValue) {
        std::string label = w.text;
        if (label.empty()) {
          char buf[32]{};
          snprintf(buf, sizeof(buf), "%.0f%%", t * 100.f);
          label = buf;
        }
        ImVec2 tsz = font->CalcTextSizeA(fsz * 0.85f, r.w, 0.f, label.c_str());
        drawTextWithFont(d, font, fsz * 0.85f,
                         {r.x + (r.w - tsz.x) * 0.5f,
                          r.y + (r.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha), label.c_str());
      }
      break;
    }
    case UIWidgetType::Scroll: {
      if (w.maxScrollY > 0.f) {
        float sbW = 6.f * scale;
        float sbX = r.right() - sbW - 3.f * scale;
        float trackY0 = r.y + 4.f * scale;
        float trackH = std::max(8.f, r.h - 8.f * scale);
        d->AddRectFilled({sbX, trackY0}, {sbX + sbW, trackY0 + trackH},
                         packCol(s.trackColor, alpha), sbW * 0.5f);
        float ratio = r.h / (r.h + w.maxScrollY);
        float thumbH = std::max(20.f * scale, trackH * ratio);
        float thumbY =
            trackY0 + (trackH - thumbH) * (w.scrollY / w.maxScrollY);
        d->AddRectFilled({sbX, thumbY}, {sbX + sbW, thumbY + thumbH},
                         packCol(s.thumbColor, alpha), sbW * 0.5f);
      }
      break;
    }
    case UIWidgetType::List: {
      float rowH = fsz * s.lineHeight + 10.f * scale;
      float gap = s.spacing * scale;
      float y = inner.y;
      for (size_t i = 0; i < w.items.size(); ++i) {
        UIRect row{inner.x, y, inner.w, rowH};
        bool isSel = (int(i) == w.selectedIndex);
        if (isSel)
          d->AddRectFilled({row.x, row.y}, {row.right(), row.bottom()},
                           packCol(s.accent, alpha * 0.28f),
                           std::min(s.radius.tl * scale, 6.f * scale));
        ImVec2 tsz =
            font->CalcTextSizeA(fsz, row.w - 16.f * scale, 0.f, w.items[i].c_str());
        drawTextWithFont(d, font, fsz,
                         {row.x + 10.f * scale,
                          row.y + (row.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha * (isSel ? 1.f : 0.86f)),
                         w.items[i].c_str());
        y += rowH + gap;
      }
      break;
    }
    case UIWidgetType::Tabs: {
      float x = inner.x;
      float gap = s.spacing * scale;
      float padX = s.padding.hx() * scale;
      for (size_t i = 0; i < w.items.size(); ++i) {
        ImVec2 tsz = font->CalcTextSizeA(fsz, 1000.f, 0.f, w.items[i].c_str());
        float tw = tsz.x + padX;
        bool isSel = (int(i) == w.selectedIndex);
        float rnd = std::min(s.radius.tl * scale, inner.h * 0.4f);
        if (isSel) {
          d->AddRectFilled({x, inner.y}, {x + tw, inner.bottom()},
                           packCol(s.accent, alpha * 0.24f), rnd);
          d->AddRectFilled({x + 6.f * scale, inner.bottom() - 2.5f * scale},
                           {x + tw - 6.f * scale, inner.bottom()},
                           packCol(s.accent, alpha), 1.5f * scale);
        }
        drawTextWithFont(d, isSel ? boldF : font, fsz,
                         {x + padX * 0.5f,
                          inner.y + (inner.h - tsz.y) * 0.5f},
                         packCol(s.color, alpha * (isSel ? 1.f : 0.72f)),
                         w.items[i].c_str());
        x += tw + gap;
      }
      break;
    }
    case UIWidgetType::Separator: {
      if (w.horizontal) {
        float y = r.y + r.h * 0.5f;
        d->AddLine({r.x, y}, {r.right(), y}, packCol(s.background, alpha),
                   std::max(1.f, r.h));
      } else {
        float x = r.x + r.w * 0.5f;
        d->AddLine({x, r.y}, {x, r.bottom()}, packCol(s.background, alpha),
                   std::max(1.f, r.w));
      }
      break;
    }
    case UIWidgetType::Tooltip:
    case UIWidgetType::Count:
      break;
    }

    d->PopClipRect();
  }

  void drawDropdownPopup(Engine &engine, const fs::path &root, ImDrawList *d,
                         const UIWidget &dd, const UIContext &ctx,
                         ImFont *defFont) {
    if (!dd.visible || dd.items.empty())
      return;
    auto &s = dd.display;
    float alpha = std::clamp(s.opacity, 0.f, 1.f);
    float scale = dd.resolvedScale;
    float fsz = std::max(6.f, s.fontSize * scale);
    ImFont *font = loadFont(engine, root, s.font, defFont);
    float rowH = std::max(28.f * scale, fsz * 1.6f);
    float listH = float(dd.items.size()) * rowH;
    auto vp = ctx.viewportRect();
    float ly = dd.rect.bottom() + 2.f * scale;
    if (ly + listH > vp.bottom())
      ly = std::max(vp.y, dd.rect.y - listH - 2.f * scale);
    UIRect popup{dd.rect.x, ly, dd.rect.w, listH};
    UIShadow sh{true, 0.f, 6.f, 16.f, 0.f, {0, 0, 0, 0.55f}};
    drawRoundedShadow(d, popup, s.radius, sh, scale, alpha);
    drawBackgroundFill(d, popup, s, scale, alpha);
    drawBorderStroke(d, popup, s, scale, alpha);

    auto &io = ImGui::GetIO();
    for (size_t i = 0; i < dd.items.size(); ++i) {
      UIRect row{popup.x, popup.y + float(i) * rowH, popup.w, rowH};
      bool hov = row.contains(io.MousePos.x, io.MousePos.y);
      bool sel = (int(i) == dd.selectedIndex);
      if (hov || sel)
        d->AddRectFilled({row.x + 2.f, row.y + 1.f},
                         {row.right() - 2.f, row.bottom() - 1.f},
                         packCol(s.accent, alpha * (hov ? 0.35f : 0.18f)),
                         4.f * scale);
      ImVec2 tsz = font->CalcTextSizeA(fsz, row.w - 16.f * scale, 0.f,
                                       dd.items[i].c_str());
      drawTextWithFont(d, font, fsz,
                       {row.x + s.padding.left * scale,
                        row.y + (row.h - tsz.y) * 0.5f},
                       packCol(s.color, alpha), dd.items[i].c_str());
    }
  }

  void drawActiveTooltip(Engine &engine, const fs::path &root, ImDrawList *d,
                         const UIContext &ctx, ImFont *defFont) {
    const auto &tid = ctx.activeTooltipId();
    if (tid.empty())
      return;
    const auto *w = ctx.find(tid);
    if (!w)
      return;
    std::string text = w->type == UIWidgetType::Tooltip ? w->text : w->tooltipText;
    if (text.empty())
      return;
    auto vp = ctx.viewportRect();
    auto &io = ImGui::GetIO();
    float scale = ctx.uiScale();
    UIWidget tmp;
    tmp.type = UIWidgetType::Tooltip;
    UIResolvedStyle ts =
        resolveWidgetStyle(tmp, ctx.theme(), ctx.styles(), UIState::Normal);
    float fsz = ts.fontSize * scale;
    ImFont *font = loadFont(engine, root, ts.font, defFont);
    ImVec2 sz = font->CalcTextSizeA(fsz, vp.w * 0.4f, vp.w * 0.4f, text.c_str());
    float bw = sz.x + ts.padding.hx() * scale;
    float bh = sz.y + ts.padding.vy() * scale;
    float x = io.MousePos.x + 14.f * scale;
    float y = io.MousePos.y + 18.f * scale;
    if (x + bw > vp.right() - 8.f)
      x = vp.right() - bw - 8.f;
    if (y + bh > vp.bottom() - 8.f)
      y = io.MousePos.y - bh - 10.f * scale;
    UIRect tr{x, y, bw, bh};
    drawRoundedShadow(d, tr, ts.radius, ts.shadow, scale, ts.opacity);
    drawBackgroundFill(d, tr, ts, scale, ts.opacity);
    drawBorderStroke(d, tr, ts, scale, ts.opacity);
    drawTextWithFont(d, font, fsz,
                     {tr.x + ts.padding.left * scale,
                      tr.y + ts.padding.top * scale},
                     packCol(ts.color, ts.opacity), text.c_str(), vp.w * 0.4f);
  }
};

UIRenderer::UIRenderer() : p(std::make_unique<Impl>()) {}
UIRenderer::~UIRenderer() = default;

void UIRenderer::clear(Engine &engine) { p->clear(engine); }
void UIRenderer::releaseUnused(Engine &engine) { p->releaseUnused(engine); }

void UIRenderer::tickAndRender(Engine &engine, Game &game, ImDrawList *d,
                               float vx, float vy, float vw, float vh,
                               float unscaledDt, ImFont *defaultFont,
                               ImFont *defaultBold, bool interactive) {
  if (!d || vw <= 1.f || vh <= 1.f)
    return;
  if (!defaultFont)
    defaultFont = ImGui::GetFont();
  if (!defaultBold)
    defaultBold = defaultFont;

  ++p->frame;
  p->flushRetired(engine);

  auto &ui = game.ui();
  if (ui.consumeReleaseUnused())
    p->releaseUnused(engine);

  const fs::path root = game.projectRoot();
  // Note: metrics callback for text & image auto-sizing
  ui.setMetrics({
      [this, &engine, root, defaultFont, defaultBold](
          const std::string &fontPath, float fontSize, const std::string &text,
          float wrapWidth, bool bold) -> glm::vec2 {
        ImFont *f = p->loadFont(engine, root, fontPath,
                                bold ? defaultBold : defaultFont);
        ImVec2 sz = f->CalcTextSizeA(
            fontSize, wrapWidth > 0.f ? wrapWidth : 10000.f, wrapWidth,
            text.c_str());
        return {sz.x, sz.y};
      },
      [this, &engine, root](const std::string &imgPath) -> glm::vec2 {
        if (const auto *t = p->loadTex(engine, root, imgPath))
          return {float(t->gpu.width), float(t->gpu.height)};
        return {0.f, 0.f};
      },
  });

  UIInputFrame input = p->collectInput(engine, vx, vy, vw, vh, interactive);
  if (ui.isListeningKey())
    input.lastKeyName = game.consumeLastKeyPressed();
  ui.update(unscaledDt, input);

  d->PushClipRect({vx, vy}, {vx + vw, vy + vh}, true);
  for (const auto &id : ui.drawOrder()) {
    if (const auto *w = ui.find(id)) {
      if (w->type == UIWidgetType::Tooltip)
        continue;
      p->drawWidget(engine, root, d, *w, ui, defaultFont, defaultBold);
    }
  }
  // Open dropdown popup above regular widgets
  if (!ui.openDropdownId().empty()) {
    if (const auto *dd = ui.find(ui.openDropdownId()))
      p->drawDropdownPopup(engine, root, d, *dd, ui, defaultFont);
  }
  // Drag ghost preview
  if (!ui.draggingId().empty()) {
    if (const auto *dw = ui.find(ui.draggingId())) {
      UIWidget ghost = *dw;
      auto dp = ui.dragPos() - ui.dragOffset();
      ghost.rect.x = dp.x;
      ghost.rect.y = dp.y;
      ghost.display.opacity *= 0.72f;
      ghost.clipRect = {vx, vy, vw, vh};
      p->drawWidget(engine, root, d, ghost, ui, defaultFont, defaultBold);
    }
  }
  // Tooltips always on top
  p->drawActiveTooltip(engine, root, d, ui, defaultFont);
  d->PopClipRect();
}

} // namespace fr
