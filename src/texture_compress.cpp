#include "texture_compress.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fr {
namespace {

constexpr uint32_t kCacheVersion = 1;
constexpr uint32_t kMinCompressDim = 16;

struct CacheHeader {
  char magic[4]; // "FRBC"
  uint32_t version;
  uint32_t vkFormat;
  uint32_t width;
  uint32_t height;
  uint32_t mipCount;
  uint64_t dataSize;
  uint64_t contentHash;
};
static_assert(sizeof(CacheHeader) == 40, "CacheHeader must be packed 40 bytes");

// Official BC7 4-bit interpolation weights (Khronos Data Format Specification).
constexpr std::array<int, 16> kBC7Weight4 = {
    0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// sRGB <-> linear LUTs.
const std::array<float, 256> &srgbToLinearLUT() {
  static const auto lut = [] {
    std::array<float, 256> t{};
    for (int i = 0; i < 256; ++i) {
      float s = float(i) / 255.f;
      t[i] = s <= 0.04045f ? s / 12.92f
                           : std::pow((s + 0.055f) / 1.055f, 2.4f);
    }
    return t;
  }();
  return lut;
}

inline uint8_t linearToSrgbByte(float x) {
  x = std::clamp(x, 0.f, 1.f);
  float s = x <= 0.0031308f ? x * 12.92f
                            : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f;
  return uint8_t(std::clamp(int(std::lround(s * 255.f)), 0, 255));
}

inline bool isSrgbUsage(TextureUsage usage) {
  return usage == TextureUsage::Albedo || usage == TextureUsage::Emissive;
}

inline bool isNormalUsage(TextureUsage usage) {
  return usage == TextureUsage::Normal || usage == TextureUsage::DetailNormal;
}

inline bool isSupportedBCFormat(VkFormat fmt) {
  switch (fmt) {
  case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
  case VK_FORMAT_BC1_RGB_UNORM_BLOCK:
  case VK_FORMAT_BC3_SRGB_BLOCK:
  case VK_FORMAT_BC3_UNORM_BLOCK:
  case VK_FORMAT_BC4_UNORM_BLOCK:
  case VK_FORMAT_BC5_UNORM_BLOCK:
  case VK_FORMAT_BC7_SRGB_BLOCK:
  case VK_FORMAT_BC7_UNORM_BLOCK:
    return true;
  default:
    return false;
  }
}

inline uint32_t blockSizeBytes(VkFormat fmt) {
  switch (fmt) {
  case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
  case VK_FORMAT_BC1_RGB_UNORM_BLOCK:
  case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
  case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:
  case VK_FORMAT_BC4_UNORM_BLOCK:
  case VK_FORMAT_BC4_SNORM_BLOCK:
    return 8;
  default:
    return 16;
  }
}

inline bool hasMeaningfulAlpha(const uint8_t *rgba, uint32_t width,
                               uint32_t height) {
  const size_t pixels = size_t(width) * height;
  for (size_t i = 0; i < pixels; ++i) {
    if (rgba[i * 4 + 3] < 250)
      return true;
  }
  return false;
}

inline uint16_t pack565(int r, int g, int b) {
  r = std::clamp(r, 0, 255);
  g = std::clamp(g, 0, 255);
  b = std::clamp(b, 0, 255);
  uint16_t r5 = uint16_t((r * 31 + 127) / 255);
  uint16_t g6 = uint16_t((g * 63 + 127) / 255);
  uint16_t b5 = uint16_t((b * 31 + 127) / 255);
  return uint16_t((r5 << 11) | (g6 << 5) | b5);
}

inline void unpack565(uint16_t c, int &r, int &g, int &b) {
  int r5 = (c >> 11) & 31;
  int g6 = (c >> 5) & 63;
  int b5 = c & 31;
  r = (r5 << 3) | (r5 >> 2);
  g = (g6 << 2) | (g6 >> 4);
  b = (b5 << 3) | (b5 >> 2);
}

inline void writeBits(uint8_t out[16], int &bitPos, uint32_t value, int bits) {
  for (int i = 0; i < bits; ++i) {
    if (value & (1u << i))
      out[bitPos >> 3] |= uint8_t(1u << (bitPos & 7));
    ++bitPos;
  }
}

inline uint32_t readBits(const uint8_t in[16], int &bitPos, int bits) {
  uint32_t v = 0;
  for (int i = 0; i < bits; ++i) {
    if (in[bitPos >> 3] & (1u << (bitPos & 7)))
      v |= (1u << i);
    ++bitPos;
  }
  return v;
}

std::mutex gCacheMutex;
std::filesystem::path gCacheOverride;
TextureCacheStats gStats;

uint32_t workerCountForBlocks(uint32_t totalBlocks) {
  if (totalBlocks < 4096)
    return 1;
  unsigned hw = std::thread::hardware_concurrency();
  if (hw <= 1)
    return 1;
  return std::min(4u, hw - 1u);
}

std::filesystem::path cacheFilePath(const std::filesystem::path &dir,
                                    uint64_t hash) {
  std::ostringstream ss;
  ss << std::hex << std::setfill('0') << std::setw(16) << hash << ".frbc";
  return dir / ss.str();
}

} // namespace

bool shouldCompressTexture(uint32_t width, uint32_t height) {
  return width >= kMinCompressDim && height >= kMinCompressDim;
}

uint64_t hashTextureContent(const uint8_t *rgba, size_t byteSize,
                            uint32_t width, uint32_t height,
                            TextureUsage usage) {
  uint64_t h = 14695981039346656037ULL;
  auto mixByte = [&](uint8_t b) {
    h ^= b;
    h *= 1099511628211ULL;
  };
  auto mixU32 = [&](uint32_t v) {
    mixByte(uint8_t(v & 0xFFu));
    mixByte(uint8_t((v >> 8) & 0xFFu));
    mixByte(uint8_t((v >> 16) & 0xFFu));
    mixByte(uint8_t((v >> 24) & 0xFFu));
  };
  mixU32(kCacheVersion);
  mixU32(uint32_t(usage));
  mixU32(width);
  mixU32(height);
  for (size_t i = 0; i < byteSize; ++i)
    mixByte(rgba[i]);
  return h;
}

std::vector<MipImage> generateMipChain(const uint8_t *rgba, uint32_t width,
                                       uint32_t height, TextureUsage usage,
                                       bool hasAlpha) {
  std::vector<MipImage> chain;
  const uint32_t levels = std::bit_width(std::max(width, height));
  chain.reserve(levels);

  MipImage base;
  base.width = width;
  base.height = height;
  base.rgba.assign(rgba, rgba + size_t(width) * height * 4);
  chain.push_back(std::move(base));

  const bool srgb = isSrgbUsage(usage);
  const bool normal = isNormalUsage(usage);
  const auto &s2l = srgbToLinearLUT();

  for (uint32_t lvl = 1; lvl < levels; ++lvl) {
    const auto &src = chain[lvl - 1];
    const uint32_t dw = std::max(1u, src.width / 2u);
    const uint32_t dh = std::max(1u, src.height / 2u);
    MipImage dst;
    dst.width = dw;
    dst.height = dh;
    dst.rgba.resize(size_t(dw) * dh * 4);

    for (uint32_t y = 0; y < dh; ++y) {
      const uint32_t y0 = (y * src.height) / dh;
      const uint32_t y1 =
          std::min(src.height - 1u,
                   std::max(y0, ((y + 1u) * src.height + dh - 1u) / dh - 1u));
      for (uint32_t x = 0; x < dw; ++x) {
        const uint32_t x0 = (x * src.width) / dw;
        const uint32_t x1 =
            std::min(src.width - 1u,
                     std::max(x0, ((x + 1u) * src.width + dw - 1u) / dw - 1u));
        uint8_t *out = &dst.rgba[(size_t(y) * dw + x) * 4];
        if (normal) {
          float nx = 0.f, ny = 0.f, nz = 0.f;
          float aSum = 0.f;
          int count = 0;
          for (uint32_t sy = y0; sy <= y1; ++sy) {
            for (uint32_t sx = x0; sx <= x1; ++sx) {
              const uint8_t *p = &src.rgba[(size_t(sy) * src.width + sx) * 4];
              float tx = float(p[0]) * (2.f / 255.f) - 1.f;
              float ty = float(p[1]) * (2.f / 255.f) - 1.f;
              // Reconstruct positive tangent Z when B is 0 (2-channel source).
              float tz = (p[2] > 0) ? (float(p[2]) * (2.f / 255.f) - 1.f)
                                    : std::sqrt(std::max(1.f - tx * tx - ty * ty, 0.f));
              float len = std::sqrt(tx * tx + ty * ty + tz * tz);
              if (len > 1e-6f) {
                tx /= len;
                ty /= len;
                tz /= len;
              } else {
                tx = 0.f;
                ty = 0.f;
                tz = 1.f;
              }
              nx += tx;
              ny += ty;
              nz += std::max(tz, 0.f);
              aSum += float(p[3]);
              ++count;
            }
          }
          float len = std::sqrt(nx * nx + ny * ny + nz * nz);
          if (len > 1e-6f) {
            nx /= len;
            ny /= len;
            nz /= len;
          } else {
            nx = 0.f;
            ny = 0.f;
            nz = 1.f;
          }
          out[0] = uint8_t(std::clamp(int(std::lround((nx * 0.5f + 0.5f) * 255.f)), 0, 255));
          out[1] = uint8_t(std::clamp(int(std::lround((ny * 0.5f + 0.5f) * 255.f)), 0, 255));
          out[2] = uint8_t(std::clamp(int(std::lround((nz * 0.5f + 0.5f) * 255.f)), 0, 255));
          out[3] = uint8_t(std::clamp(int(std::lround(aSum / float(count))), 0, 255));
        } else if (srgb) {
          float rSum = 0.f, gSum = 0.f, bSum = 0.f, aSum = 0.f, wSum = 0.f;
          float rRaw = 0.f, gRaw = 0.f, bRaw = 0.f;
          int count = 0;
          for (uint32_t sy = y0; sy <= y1; ++sy) {
            for (uint32_t sx = x0; sx <= x1; ++sx) {
              const uint8_t *p = &src.rgba[(size_t(sy) * src.width + sx) * 4];
              float lr = s2l[p[0]];
              float lg = s2l[p[1]];
              float lb = s2l[p[2]];
              float a = float(p[3]) / 255.f;
              rRaw += lr;
              gRaw += lg;
              bRaw += lb;
              aSum += float(p[3]);
              if (hasAlpha) {
                rSum += lr * a;
                gSum += lg * a;
                bSum += lb * a;
                wSum += a;
              }
              ++count;
            }
          }
          float inv = 1.f / float(count);
          if (hasAlpha && wSum > 1e-5f) {
            float iw = 1.f / wSum;
            out[0] = linearToSrgbByte(rSum * iw);
            out[1] = linearToSrgbByte(gSum * iw);
            out[2] = linearToSrgbByte(bSum * iw);
          } else {
            out[0] = linearToSrgbByte(rRaw * inv);
            out[1] = linearToSrgbByte(gRaw * inv);
            out[2] = linearToSrgbByte(bRaw * inv);
          }
          out[3] = uint8_t(std::clamp(int(std::lround(aSum * inv)), 0, 255));
        } else {
          uint32_t r = 0, g = 0, b = 0, a = 0;
          uint32_t count = 0;
          for (uint32_t sy = y0; sy <= y1; ++sy) {
            for (uint32_t sx = x0; sx <= x1; ++sx) {
              const uint8_t *p = &src.rgba[(size_t(sy) * src.width + sx) * 4];
              r += p[0];
              g += p[1];
              b += p[2];
              a += p[3];
              ++count;
            }
          }
          out[0] = uint8_t((r + count / 2u) / count);
          out[1] = uint8_t((g + count / 2u) / count);
          out[2] = uint8_t((b + count / 2u) / count);
          out[3] = uint8_t((a + count / 2u) / count);
        }
      }
    }
    chain.push_back(std::move(dst));
  }
  return chain;
}

void encodeBC4Block(const uint8_t values[16], uint8_t out[8]) {
  uint8_t mn = 255, mx = 0;
  uint8_t mnInt = 255, mxInt = 0;
  bool hasExtreme = false;
  for (int i = 0; i < 16; ++i) {
    uint8_t v = values[i];
    mn = std::min(mn, v);
    mx = std::max(mx, v);
    if (v == 0 || v == 255) {
      hasExtreme = true;
    } else {
      mnInt = std::min(mnInt, v);
      mxInt = std::max(mxInt, v);
    }
  }
  if (mn == mx) {
    out[0] = mn;
    out[1] = mn;
    std::memset(out + 2, 0, 6);
    return;
  }

  auto evalMode = [&](uint8_t e0, uint8_t e1, uint8_t idxOut[16]) -> uint64_t {
    uint8_t pal[8];
    pal[0] = e0;
    pal[1] = e1;
    if (e0 > e1) {
      for (int i = 1; i <= 6; ++i)
        pal[i + 1] = uint8_t(((7 - i) * int(e0) + i * int(e1) + 3) / 7);
    } else {
      for (int i = 1; i <= 4; ++i)
        pal[i + 1] = uint8_t(((5 - i) * int(e0) + i * int(e1) + 2) / 5);
      pal[6] = 0;
      pal[7] = 255;
    }
    uint64_t err = 0;
    for (int i = 0; i < 16; ++i) {
      int bestD = 1 << 30;
      uint8_t bestK = 0;
      int v = values[i];
      for (int k = 0; k < 8; ++k) {
        int d = v - int(pal[k]);
        int d2 = d * d;
        if (d2 < bestD) {
          bestD = d2;
          bestK = uint8_t(k);
        }
      }
      idxOut[i] = bestK;
      err += uint64_t(bestD);
    }
    return err;
  };

  uint8_t bestIdx[16]{};
  uint8_t bestE0 = mx, bestE1 = mn;
  uint64_t bestErr = evalMode(bestE0, bestE1, bestIdx);

  // If block mixes 0/255 extremes with an interior range, test the 6-value mode.
  if (hasExtreme && mnInt <= mxInt) {
    uint8_t idx6[16]{};
    uint64_t err6 = evalMode(mnInt, mxInt, idx6);
    if (err6 < bestErr) {
      bestErr = err6;
      bestE0 = mnInt;
      bestE1 = mxInt;
      std::memcpy(bestIdx, idx6, 16);
    }
  }

  out[0] = bestE0;
  out[1] = bestE1;
  uint64_t bits = 0;
  for (int i = 0; i < 16; ++i)
    bits |= uint64_t(bestIdx[i] & 7u) << (3 * i);
  for (int i = 0; i < 6; ++i)
    out[2 + i] = uint8_t((bits >> (8 * i)) & 0xFFu);
}

void decodeBC4Block(const uint8_t in[8], uint8_t out[16]) {
  uint8_t e0 = in[0], e1 = in[1];
  uint8_t pal[8];
  pal[0] = e0;
  pal[1] = e1;
  if (e0 > e1) {
    for (int i = 1; i <= 6; ++i)
      pal[i + 1] = uint8_t(((7 - i) * int(e0) + i * int(e1) + 3) / 7);
  } else {
    for (int i = 1; i <= 4; ++i)
      pal[i + 1] = uint8_t(((5 - i) * int(e0) + i * int(e1) + 2) / 5);
    pal[6] = 0;
    pal[7] = 255;
  }
  uint64_t bits = 0;
  for (int i = 0; i < 6; ++i)
    bits |= uint64_t(in[2 + i]) << (8 * i);
  for (int i = 0; i < 16; ++i)
    out[i] = pal[(bits >> (3 * i)) & 7u];
}

void encodeBC5Block(const uint8_t pixels[16 * 4], uint8_t out[16]) {
  uint8_t r[16], g[16];
  for (int i = 0; i < 16; ++i) {
    r[i] = pixels[i * 4 + 0];
    g[i] = pixels[i * 4 + 1];
  }
  encodeBC4Block(r, out);
  encodeBC4Block(g, out + 8);
}

void decodeBC5Block(const uint8_t in[16], uint8_t out[16 * 4]) {
  uint8_t r[16], g[16];
  decodeBC4Block(in, r);
  decodeBC4Block(in + 8, g);
  for (int i = 0; i < 16; ++i) {
    out[i * 4 + 0] = r[i];
    out[i * 4 + 1] = g[i];
    out[i * 4 + 2] = 0;
    out[i * 4 + 3] = 255;
  }
}

void encodeBC1Block(const uint8_t pixels[16 * 4], uint8_t out[8],
                    bool maskTransparent) {
  float pts[16][3];
  int activeCount = 0;
  bool active[16]{};
  float mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
  float mean[3] = {0, 0, 0};

  for (int i = 0; i < 16; ++i) {
    pts[i][0] = float(pixels[i * 4 + 0]);
    pts[i][1] = float(pixels[i * 4 + 1]);
    pts[i][2] = float(pixels[i * 4 + 2]);
    bool ok = !maskTransparent || pixels[i * 4 + 3] > 0;
    active[i] = ok;
    if (ok) {
      for (int c = 0; c < 3; ++c) {
        mn[c] = std::min(mn[c], pts[i][c]);
        mx[c] = std::max(mx[c], pts[i][c]);
        mean[c] += pts[i][c];
      }
      ++activeCount;
    }
  }
  if (activeCount == 0) {
    activeCount = 16;
    for (int i = 0; i < 16; ++i) {
      active[i] = true;
      for (int c = 0; c < 3; ++c) {
        mn[c] = std::min(mn[c], pts[i][c]);
        mx[c] = std::max(mx[c], pts[i][c]);
        mean[c] += pts[i][c];
      }
    }
  }
  for (int c = 0; c < 3; ++c)
    mean[c] /= float(activeCount);

  if (mn[0] == mx[0] && mn[1] == mx[1] && mn[2] == mx[2]) {
    uint16_t c0 = pack565(int(mn[0]), int(mn[1]), int(mn[2]));
    uint16_t c1 = c0;
    if (c0 == c1) {
      // Equal endpoints represent 3-color mode with index 0 yielding exact c0.
      std::memcpy(out, &c0, 2);
      std::memcpy(out + 2, &c1, 2);
      std::memset(out + 4, 0, 4);
      return;
    }
  }

  // 3x3 covariance + 4-step power iteration for principal axis.
  float cov[3][3]{};
  for (int i = 0; i < 16; ++i) {
    if (!active[i])
      continue;
    float d0 = pts[i][0] - mean[0];
    float d1 = pts[i][1] - mean[1];
    float d2 = pts[i][2] - mean[2];
    cov[0][0] += d0 * d0;
    cov[0][1] += d0 * d1;
    cov[0][2] += d0 * d2;
    cov[1][1] += d1 * d1;
    cov[1][2] += d1 * d2;
    cov[2][2] += d2 * d2;
  }
  cov[1][0] = cov[0][1];
  cov[2][0] = cov[0][2];
  cov[2][1] = cov[1][2];

  float axis[3] = {mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
  for (int iter = 0; iter < 4; ++iter) {
    float n0 = cov[0][0] * axis[0] + cov[0][1] * axis[1] + cov[0][2] * axis[2];
    float n1 = cov[1][0] * axis[0] + cov[1][1] * axis[1] + cov[1][2] * axis[2];
    float n2 = cov[2][0] * axis[0] + cov[2][1] * axis[1] + cov[2][2] * axis[2];
    float len = std::sqrt(n0 * n0 + n1 * n1 + n2 * n2);
    if (len < 1e-6f)
      break;
    axis[0] = n0 / len;
    axis[1] = n1 / len;
    axis[2] = n2 / len;
  }

  float minT = 1e30f, maxT = -1e30f;
  int minI = 0, maxI = 0;
  for (int i = 0; i < 16; ++i) {
    if (!active[i])
      continue;
    float t = (pts[i][0] - mean[0]) * axis[0] +
              (pts[i][1] - mean[1]) * axis[1] +
              (pts[i][2] - mean[2]) * axis[2];
    if (t < minT) {
      minT = t;
      minI = i;
    }
    if (t > maxT) {
      maxT = t;
      maxI = i;
    }
  }
  float e0[3] = {pts[maxI][0], pts[maxI][1], pts[maxI][2]};
  float e1[3] = {pts[minI][0], pts[minI][1], pts[minI][2]};

  auto assignAndError = [&](uint16_t c0, uint16_t c1, uint8_t idx[16]) -> float {
    int p[4][3];
    unpack565(c0, p[0][0], p[0][1], p[0][2]);
    unpack565(c1, p[1][0], p[1][1], p[1][2]);
    for (int c = 0; c < 3; ++c) {
      p[2][c] = (2 * p[0][c] + p[1][c] + 1) / 3;
      p[3][c] = (p[0][c] + 2 * p[1][c] + 1) / 3;
    }
    float err = 0.f;
    for (int i = 0; i < 16; ++i) {
      float bestD = 1e30f;
      uint8_t bestK = 0;
      for (int k = 0; k < 4; ++k) {
        float dr = pts[i][0] - float(p[k][0]);
        float dg = pts[i][1] - float(p[k][1]);
        float db = pts[i][2] - float(p[k][2]);
        float d2 = dr * dr + dg * dg + db * db;
        if (d2 < bestD) {
          bestD = d2;
          bestK = uint8_t(k);
        }
      }
      idx[i] = bestK;
      if (active[i])
        err += bestD;
    }
    return err;
  };

  uint16_t bestC0 = pack565(int(std::lround(e0[0])), int(std::lround(e0[1])),
                            int(std::lround(e0[2])));
  uint16_t bestC1 = pack565(int(std::lround(e1[0])), int(std::lround(e1[1])),
                            int(std::lround(e1[2])));
  if (bestC0 < bestC1)
    std::swap(bestC0, bestC1);
  uint8_t bestIdx[16]{};
  float bestErr = assignAndError(bestC0, bestC1, bestIdx);

  // 2 iterations of least-squares endpoint refit.
  static constexpr float kW0[4] = {1.f, 0.f, 2.f / 3.f, 1.f / 3.f};
  static constexpr float kW1[4] = {0.f, 1.f, 1.f / 3.f, 2.f / 3.f};
  uint8_t curIdx[16];
  std::memcpy(curIdx, bestIdx, 16);

  for (int iter = 0; iter < 2; ++iter) {
    float a00 = 0.f, a01 = 0.f, a11 = 0.f;
    float b0[3]{}, b1[3]{};
    for (int i = 0; i < 16; ++i) {
      if (!active[i])
        continue;
      float w0 = kW0[curIdx[i]];
      float w1 = kW1[curIdx[i]];
      a00 += w0 * w0;
      a01 += w0 * w1;
      a11 += w1 * w1;
      for (int c = 0; c < 3; ++c) {
        b0[c] += w0 * pts[i][c];
        b1[c] += w1 * pts[i][c];
      }
    }
    float det = a00 * a11 - a01 * a01;
    if (std::fabs(det) < 1e-5f)
      break;
    float invDet = 1.f / det;
    float ne0[3], ne1[3];
    for (int c = 0; c < 3; ++c) {
      ne0[c] = (a11 * b0[c] - a01 * b1[c]) * invDet;
      ne1[c] = (a00 * b1[c] - a01 * b0[c]) * invDet;
    }
    uint16_t nc0 = pack565(int(std::lround(ne0[0])), int(std::lround(ne0[1])),
                           int(std::lround(ne0[2])));
    uint16_t nc1 = pack565(int(std::lround(ne1[0])), int(std::lround(ne1[1])),
                           int(std::lround(ne1[2])));
    if (nc0 == nc1)
      continue;
    if (nc0 < nc1)
      std::swap(nc0, nc1);
    float nerr = assignAndError(nc0, nc1, curIdx);
    if (nerr < bestErr) {
      bestErr = nerr;
      bestC0 = nc0;
      bestC1 = nc1;
      std::memcpy(bestIdx, curIdx, 16);
    }
  }

  // Ensure c0 > c1 for 4-color opaque mode (if equal, index 0 gives exact color).
  if (bestC0 == bestC1) {
    std::memcpy(out, &bestC0, 2);
    std::memcpy(out + 2, &bestC1, 2);
    std::memset(out + 4, 0, 4);
    return;
  }
  uint32_t packedIdx = 0;
  for (int i = 0; i < 16; ++i)
    packedIdx |= uint32_t(bestIdx[i] & 3u) << (2 * i);
  std::memcpy(out, &bestC0, 2);
  std::memcpy(out + 2, &bestC1, 2);
  std::memcpy(out + 4, &packedIdx, 4);
}

void decodeBC1Block(const uint8_t in[8], uint8_t out[16 * 4]) {
  uint16_t c0, c1;
  uint32_t bits;
  std::memcpy(&c0, in, 2);
  std::memcpy(&c1, in + 2, 2);
  std::memcpy(&bits, in + 4, 4);
  int p[4][4];
  unpack565(c0, p[0][0], p[0][1], p[0][2]);
  p[0][3] = 255;
  unpack565(c1, p[1][0], p[1][1], p[1][2]);
  p[1][3] = 255;
  if (c0 > c1) {
    for (int c = 0; c < 3; ++c) {
      p[2][c] = (2 * p[0][c] + p[1][c] + 1) / 3;
      p[3][c] = (p[0][c] + 2 * p[1][c] + 1) / 3;
    }
    p[2][3] = p[3][3] = 255;
  } else {
    for (int c = 0; c < 3; ++c) {
      p[2][c] = (p[0][c] + p[1][c]) / 2;
      p[3][c] = 0;
    }
    p[2][3] = 255;
    p[3][3] = 0;
  }
  for (int i = 0; i < 16; ++i) {
    uint32_t k = (bits >> (2 * i)) & 3u;
    out[i * 4 + 0] = uint8_t(p[k][0]);
    out[i * 4 + 1] = uint8_t(p[k][1]);
    out[i * 4 + 2] = uint8_t(p[k][2]);
    out[i * 4 + 3] = uint8_t(p[k][3]);
  }
}

void encodeBC3Block(const uint8_t pixels[16 * 4], uint8_t out[16]) {
  uint8_t a[16];
  for (int i = 0; i < 16; ++i)
    a[i] = pixels[i * 4 + 3];
  encodeBC4Block(a, out);
  encodeBC1Block(pixels, out + 8, true);
}

void decodeBC3Block(const uint8_t in[16], uint8_t out[16 * 4]) {
  uint8_t a[16];
  decodeBC4Block(in, a);
  decodeBC1Block(in + 8, out);
  for (int i = 0; i < 16; ++i)
    out[i * 4 + 3] = a[i];
}

void encodeBC7Mode6Block(const uint8_t pixels[16 * 4], uint8_t out[16],
                         bool assumeOpaque) {
  std::memset(out, 0, 16);
  float pts[16][4];
  float mean[4]{};
  float mn[4] = {255, 255, 255, 255};
  float mx[4] = {0, 0, 0, 0};
  for (int i = 0; i < 16; ++i) {
    for (int c = 0; c < 4; ++c) {
      float v = (c == 3 && assumeOpaque) ? 255.f : float(pixels[i * 4 + c]);
      pts[i][c] = v;
      mean[c] += v;
      mn[c] = std::min(mn[c], v);
      mx[c] = std::max(mx[c], v);
    }
  }
  for (int c = 0; c < 4; ++c)
    mean[c] /= 16.f;

  auto packMode6 = [&](const int e0_8[4], const int e1_8[4], int p0, int p1,
                       const uint8_t idx[16]) {
    int r0 = std::clamp(e0_8[0] >> 1, 0, 127);
    int g0 = std::clamp(e0_8[1] >> 1, 0, 127);
    int b0 = std::clamp(e0_8[2] >> 1, 0, 127);
    int a0 = std::clamp(e0_8[3] >> 1, 0, 127);
    int r1 = std::clamp(e1_8[0] >> 1, 0, 127);
    int g1 = std::clamp(e1_8[1] >> 1, 0, 127);
    int b1 = std::clamp(e1_8[2] >> 1, 0, 127);
    int a1 = std::clamp(e1_8[3] >> 1, 0, 127);
    uint8_t fixIdx[16];
    std::memcpy(fixIdx, idx, 16);
    if (fixIdx[0] >= 8) {
      std::swap(r0, r1);
      std::swap(g0, g1);
      std::swap(b0, b1);
      std::swap(a0, a1);
      std::swap(p0, p1);
      for (int i = 0; i < 16; ++i)
        fixIdx[i] = uint8_t(15 - fixIdx[i]);
    }
    std::memset(out, 0, 16);
    int bit = 0;
    writeBits(out, bit, 0x40u, 7); // Mode 6 bit pattern (bit 6 set).
    writeBits(out, bit, uint32_t(r0), 7);
    writeBits(out, bit, uint32_t(r1), 7);
    writeBits(out, bit, uint32_t(g0), 7);
    writeBits(out, bit, uint32_t(g1), 7);
    writeBits(out, bit, uint32_t(b0), 7);
    writeBits(out, bit, uint32_t(b1), 7);
    writeBits(out, bit, uint32_t(a0), 7);
    writeBits(out, bit, uint32_t(a1), 7);
    writeBits(out, bit, uint32_t(p0 & 1), 1);
    writeBits(out, bit, uint32_t(p1 & 1), 1);
    writeBits(out, bit, uint32_t(fixIdx[0] & 7), 3); // Anchor index 0 (3 bits).
    for (int i = 1; i < 16; ++i)
      writeBits(out, bit, uint32_t(fixIdx[i] & 15), 4);
  };

  // Solid block fast path.
  if (mn[0] == mx[0] && mn[1] == mx[1] && mn[2] == mx[2] && mn[3] == mx[3]) {
    int bestE[4]{};
    int bestP = 0;
    int bestErr = 1 << 30;
    int pStart = assumeOpaque ? 1 : 0;
    for (int p = pStart; p <= 1; ++p) {
      int e[4];
      int err = 0;
      for (int c = 0; c < 4; ++c) {
        int q = std::clamp(int(std::lround((mn[c] - float(p)) * 0.5f)), 0, 127);
        e[c] = (q << 1) | p;
        int d = e[c] - int(mn[c]);
        err += d * d;
      }
      if (err < bestErr) {
        bestErr = err;
        bestP = p;
        std::memcpy(bestE, e, sizeof(e));
      }
    }
    uint8_t zeroIdx[16]{};
    packMode6(bestE, bestE, bestP, bestP, zeroIdx);
    return;
  }

  // 4D covariance + 4-step power iteration for principal axis.
  const int dims = assumeOpaque ? 3 : 4;
  float cov[4][4]{};
  for (int i = 0; i < 16; ++i) {
    float d[4];
    for (int c = 0; c < dims; ++c)
      d[c] = pts[i][c] - mean[c];
    for (int r = 0; r < dims; ++r)
      for (int c = r; c < dims; ++c)
        cov[r][c] += d[r] * d[c];
  }
  for (int r = 0; r < dims; ++r)
    for (int c = 0; c < r; ++c)
      cov[r][c] = cov[c][r];

  float axis[4] = {mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2],
                   assumeOpaque ? 0.f : (mx[3] - mn[3])};
  for (int iter = 0; iter < 4; ++iter) {
    float n[4]{};
    for (int r = 0; r < dims; ++r)
      for (int c = 0; c < dims; ++c)
        n[r] += cov[r][c] * axis[c];
    float len2 = 0.f;
    for (int r = 0; r < dims; ++r)
      len2 += n[r] * n[r];
    if (len2 < 1e-10f)
      break;
    float inv = 1.f / std::sqrt(len2);
    for (int r = 0; r < dims; ++r)
      axis[r] = n[r] * inv;
  }

  float minT = 1e30f, maxT = -1e30f;
  int minI = 0, maxI = 0;
  for (int i = 0; i < 16; ++i) {
    float t = 0.f;
    for (int c = 0; c < dims; ++c)
      t += (pts[i][c] - mean[c]) * axis[c];
    if (t < minT) {
      minT = t;
      minI = i;
    }
    if (t > maxT) {
      maxT = t;
      maxI = i;
    }
  }

  float e0f[4], e1f[4];
  for (int c = 0; c < 4; ++c) {
    e0f[c] = pts[minI][c];
    e1f[c] = pts[maxI][c];
  }

  auto evalPair = [&](const float a[4], const float b[4], int p0, int p1,
                      int q0Out[4], int q1Out[4], uint8_t idxOut[16]) -> float {
    for (int c = 0; c < 4; ++c) {
      if (c == 3 && assumeOpaque) {
        q0Out[c] = 255;
        q1Out[c] = 255;
      } else {
        int r0 = std::clamp(int(std::lround((a[c] - float(p0)) * 0.5f)), 0, 127);
        int r1 = std::clamp(int(std::lround((b[c] - float(p1)) * 0.5f)), 0, 127);
        q0Out[c] = (r0 << 1) | p0;
        q1Out[c] = (r1 << 1) | p1;
      }
    }
    int pal[16][4];
    for (int k = 0; k < 16; ++k) {
      int w = kBC7Weight4[k];
      int iw = 64 - w;
      for (int c = 0; c < 4; ++c)
        pal[k][c] = ((q0Out[c] * iw + q1Out[c] * w) + 32) >> 6;
    }
    float dir[4];
    float len2 = 0.f;
    for (int c = 0; c < dims; ++c) {
      dir[c] = float(q1Out[c] - q0Out[c]);
      len2 += dir[c] * dir[c];
    }
    float err = 0.f;
    for (int i = 0; i < 16; ++i) {
      int center = 0;
      if (len2 > 1e-6f) {
        float dot = 0.f;
        for (int c = 0; c < dims; ++c)
          dot += (pts[i][c] - float(q0Out[c])) * dir[c];
        center = std::clamp(int(std::lround((dot / len2) * 15.f)), 0, 15);
      }
      int lo = std::max(0, center - 2);
      int hi = std::min(15, center + 2);
      float bestD = 1e30f;
      uint8_t bestK = uint8_t(center);
      for (int k = lo; k <= hi; ++k) {
        float d2 = 0.f;
        for (int c = 0; c < dims; ++c) {
          float d = pts[i][c] - float(pal[k][c]);
          d2 += d * d;
        }
        if (d2 < bestD) {
          bestD = d2;
          bestK = uint8_t(k);
        }
      }
      idxOut[i] = bestK;
      err += bestD;
    }
    return err;
  };

  int bestQ0[4]{}, bestQ1[4]{};
  int bestP0 = 1, bestP1 = 1;
  uint8_t bestIdx[16]{};
  float bestErr = 1e30f;

  auto tryAllP = [&](const float a[4], const float b[4], uint8_t curIdxOut[16]) -> float {
    float localBest = 1e30f;
    int pMin = assumeOpaque ? 1 : 0;
    for (int p0 = pMin; p0 <= 1; ++p0) {
      for (int p1 = pMin; p1 <= 1; ++p1) {
        int q0[4], q1[4];
        uint8_t idx[16];
        float err = evalPair(a, b, p0, p1, q0, q1, idx);
        if (err < localBest) {
          localBest = err;
          std::memcpy(curIdxOut, idx, 16);
        }
        if (err < bestErr) {
          bestErr = err;
          bestP0 = p0;
          bestP1 = p1;
          std::memcpy(bestQ0, q0, sizeof(q0));
          std::memcpy(bestQ1, q1, sizeof(q1));
          std::memcpy(bestIdx, idx, 16);
        }
      }
    }
    return localBest;
  };

  uint8_t curIdx[16]{};
  tryAllP(e0f, e1f, curIdx);

  // 2 iterations of least-squares refit along the 4-bit weights.
  for (int iter = 0; iter < 2; ++iter) {
    float a00 = 0.f, a01 = 0.f, a11 = 0.f;
    float b0[4]{}, b1[4]{};
    for (int i = 0; i < 16; ++i) {
      float w1 = float(kBC7Weight4[curIdx[i]]) * (1.f / 64.f);
      float w0 = 1.f - w1;
      a00 += w0 * w0;
      a01 += w0 * w1;
      a11 += w1 * w1;
      for (int c = 0; c < 4; ++c) {
        b0[c] += w0 * pts[i][c];
        b1[c] += w1 * pts[i][c];
      }
    }
    float det = a00 * a11 - a01 * a01;
    if (std::fabs(det) < 1e-5f)
      break;
    float invDet = 1.f / det;
    float na[4], nb[4];
    for (int c = 0; c < 4; ++c) {
      na[c] = std::clamp((a11 * b0[c] - a01 * b1[c]) * invDet, 0.f, 255.f);
      nb[c] = std::clamp((a00 * b1[c] - a01 * b0[c]) * invDet, 0.f, 255.f);
    }
    if (assumeOpaque)
      na[3] = nb[3] = 255.f;
    float prevBest = bestErr;
    tryAllP(na, nb, curIdx);
    if (bestErr >= prevBest - 1e-2f)
      break;
  }

  packMode6(bestQ0, bestQ1, bestP0, bestP1, bestIdx);
}

void decodeBC7Mode6Block(const uint8_t in[16], uint8_t out[16 * 4]) {
  int bit = 0;
  uint32_t mode = readBits(in, bit, 7);
  if (mode != 0x40u) {
    std::memset(out, 0, 16 * 4);
    return;
  }
  int r0 = int(readBits(in, bit, 7));
  int r1 = int(readBits(in, bit, 7));
  int g0 = int(readBits(in, bit, 7));
  int g1 = int(readBits(in, bit, 7));
  int b0 = int(readBits(in, bit, 7));
  int b1 = int(readBits(in, bit, 7));
  int a0 = int(readBits(in, bit, 7));
  int a1 = int(readBits(in, bit, 7));
  int p0 = int(readBits(in, bit, 1));
  int p1 = int(readBits(in, bit, 1));
  int e0[4] = {(r0 << 1) | p0, (g0 << 1) | p0, (b0 << 1) | p0, (a0 << 1) | p0};
  int e1[4] = {(r1 << 1) | p1, (g1 << 1) | p1, (b1 << 1) | p1, (a1 << 1) | p1};
  for (int i = 0; i < 16; ++i) {
    int idx = int(readBits(in, bit, i == 0 ? 3 : 4));
    int w = kBC7Weight4[idx];
    int iw = 64 - w;
    for (int c = 0; c < 4; ++c)
      out[i * 4 + c] = uint8_t(((e0[c] * iw + e1[c] * w) + 32) >> 6);
  }
}

CompressedTexture compressTexture(const uint8_t *rgba, uint32_t width,
                                  uint32_t height, TextureUsage usage,
                                  VkFormat forceFormat) {
  const bool alpha = (usage == TextureUsage::Albedo)
                         ? hasMeaningfulAlpha(rgba, width, height)
                         : false;

  VkFormat fmt = forceFormat;
  if (fmt == VK_FORMAT_UNDEFINED) {
    switch (usage) {
    case TextureUsage::Albedo:
      fmt = alpha ? VK_FORMAT_BC3_SRGB_BLOCK : VK_FORMAT_BC7_SRGB_BLOCK;
      break;
    case TextureUsage::Emissive:
      fmt = VK_FORMAT_BC1_RGB_SRGB_BLOCK;
      break;
    case TextureUsage::MetalRough:
      fmt = VK_FORMAT_BC7_UNORM_BLOCK;
      break;
    case TextureUsage::Occlusion:
      fmt = VK_FORMAT_BC4_UNORM_BLOCK;
      break;
    case TextureUsage::Normal:
    case TextureUsage::DetailNormal:
      fmt = VK_FORMAT_BC5_UNORM_BLOCK;
      break;
    case TextureUsage::LinearData:
    default:
      fmt = VK_FORMAT_BC7_UNORM_BLOCK;
      break;
    }
  }

  auto mips = generateMipChain(rgba, width, height, usage, alpha);
  const uint32_t bSize = blockSizeBytes(fmt);
  const bool opaqueBC7 =
      (fmt == VK_FORMAT_BC7_SRGB_BLOCK && usage == TextureUsage::Albedo && !alpha);

  CompressedTexture out;
  out.format = fmt;
  out.width = width;
  out.height = height;
  out.mipCount = uint32_t(mips.size());
  out.mips.reserve(mips.size());

  size_t totalBytes = 0;
  for (const auto &m : mips) {
    uint32_t bx = (m.width + 3u) / 4u;
    uint32_t by = (m.height + 3u) / 4u;
    uint32_t sz = bx * by * bSize;
    out.mips.push_back({m.width, m.height, uint32_t(totalBytes), sz});
    totalBytes += sz;
  }
  out.data.resize(totalBytes);

  for (size_t lvl = 0; lvl < mips.size(); ++lvl) {
    const auto &src = mips[lvl];
    const auto &info = out.mips[lvl];
    const uint32_t bxCount = (src.width + 3u) / 4u;
    const uint32_t byCount = (src.height + 3u) / 4u;
    uint8_t *dstBase = out.data.data() + info.offset;

    auto encodeRows = [&](uint32_t yStart, uint32_t yEnd) {
      uint8_t block[16 * 4];
      uint8_t rOnly[16];
      for (uint32_t by = yStart; by < yEnd; ++by) {
        uint8_t *rowOut = dstBase + size_t(by) * bxCount * bSize;
        for (uint32_t bx = 0; bx < bxCount; ++bx) {
          for (uint32_t py = 0; py < 4; ++py) {
            uint32_t sy = std::min(by * 4u + py, src.height - 1u);
            for (uint32_t px = 0; px < 4; ++px) {
              uint32_t sx = std::min(bx * 4u + px, src.width - 1u);
              const uint8_t *p = &src.rgba[(size_t(sy) * src.width + sx) * 4];
              uint8_t *d = &block[(py * 4u + px) * 4];
              d[0] = p[0];
              d[1] = p[1];
              d[2] = p[2];
              d[3] = p[3];
            }
          }
          uint8_t *dst = rowOut + size_t(bx) * bSize;
          switch (fmt) {
          case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
          case VK_FORMAT_BC1_RGB_UNORM_BLOCK:
            encodeBC1Block(block, dst, false);
            break;
          case VK_FORMAT_BC3_SRGB_BLOCK:
          case VK_FORMAT_BC3_UNORM_BLOCK:
            encodeBC3Block(block, dst);
            break;
          case VK_FORMAT_BC4_UNORM_BLOCK:
            for (int i = 0; i < 16; ++i)
              rOnly[i] = block[i * 4];
            encodeBC4Block(rOnly, dst);
            break;
          case VK_FORMAT_BC5_UNORM_BLOCK:
            encodeBC5Block(block, dst);
            break;
          case VK_FORMAT_BC7_SRGB_BLOCK:
          case VK_FORMAT_BC7_UNORM_BLOCK:
          default:
            encodeBC7Mode6Block(block, dst, opaqueBC7);
            break;
          }
        }
      }
    };

    const uint32_t numThreads = workerCountForBlocks(bxCount * byCount);
    if (numThreads <= 1 || byCount < 4) {
      encodeRows(0, byCount);
    } else {
      std::vector<std::jthread> workers;
      workers.reserve(numThreads - 1);
      const uint32_t rowsPerThread = (byCount + numThreads - 1u) / numThreads;
      for (uint32_t t = 0; t < numThreads - 1; ++t) {
        uint32_t y0 = t * rowsPerThread;
        uint32_t y1 = std::min(byCount, y0 + rowsPerThread);
        if (y0 < y1)
          workers.emplace_back([&, y0, y1] { encodeRows(y0, y1); });
      }
      uint32_t mainStart = (numThreads - 1) * rowsPerThread;
      if (mainStart < byCount)
        encodeRows(mainStart, byCount);
    }
  }
  return out;
}

std::filesystem::path defaultTextureCacheDir() {
  {
    std::lock_guard lock(gCacheMutex);
    if (!gCacheOverride.empty())
      return gCacheOverride;
  }
#ifdef _WIN32
  wchar_t *buf = nullptr;
  size_t len = 0;
  if (_wdupenv_s(&buf, &len, L"LOCALAPPDATA") == 0 && buf && len > 1) {
    std::filesystem::path p(buf);
    std::free(buf);
    return p / "FarReach" / "TexCache";
  }
  if (buf)
    std::free(buf);
#else
  if (const char *env = std::getenv("XDG_CACHE_HOME"); env && *env)
    return std::filesystem::path(env) / "FarReach" / "TexCache";
  if (const char *home = std::getenv("HOME"); home && *home)
    return std::filesystem::path(home) / ".cache" / "FarReach" / "TexCache";
#endif
  return std::filesystem::path("FarReachTexCache");
}

void setTextureCacheDirOverride(const std::filesystem::path &dir) {
  std::lock_guard lock(gCacheMutex);
  gCacheOverride = dir;
}

bool loadCompressedCache(const std::filesystem::path &cacheDir,
                         uint64_t contentHash, uint32_t width, uint32_t height,
                         CompressedTexture &out) {
  auto path = cacheFilePath(cacheDir, contentHash);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    return false;
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  CacheHeader hdr{};
  if (!in.read(reinterpret_cast<char *>(&hdr), sizeof(hdr)))
    return false;
  if (std::memcmp(hdr.magic, "FRBC", 4) != 0 || hdr.version != kCacheVersion ||
      hdr.contentHash != contentHash || hdr.width != width ||
      hdr.height != height || hdr.mipCount == 0 || hdr.mipCount > 16 ||
      hdr.dataSize == 0)
    return false;

  const VkFormat fmt = static_cast<VkFormat>(hdr.vkFormat);
  if (!isSupportedBCFormat(fmt))
    return false;
  const uint32_t expectedMips = std::bit_width(std::max(width, height));
  if (hdr.mipCount != expectedMips)
    return false;

  const uint32_t bSize = blockSizeBytes(fmt);
  std::vector<CompressedMip> mips;
  mips.reserve(hdr.mipCount);
  uint32_t mw = width, mh = height;
  uint64_t expectedSize = 0;
  for (uint32_t i = 0; i < hdr.mipCount; ++i) {
    uint32_t bx = (mw + 3u) / 4u;
    uint32_t by = (mh + 3u) / 4u;
    uint32_t sz = bx * by * bSize;
    mips.push_back({mw, mh, uint32_t(expectedSize), sz});
    expectedSize += sz;
    mw = std::max(1u, mw / 2u);
    mh = std::max(1u, mh / 2u);
  }
  if (expectedSize != hdr.dataSize)
    return false;

  std::vector<uint8_t> data(static_cast<size_t>(hdr.dataSize));
  if (!in.read(reinterpret_cast<char *>(data.data()),
               static_cast<std::streamsize>(hdr.dataSize)))
    return false;

  out.format = fmt;
  out.width = hdr.width;
  out.height = hdr.height;
  out.mipCount = hdr.mipCount;
  out.contentHash = hdr.contentHash;
  out.mips = std::move(mips);
  out.data = std::move(data);
  return true;
}

bool saveCompressedCache(const std::filesystem::path &cacheDir,
                         const CompressedTexture &tex) {
  if (tex.data.empty() || tex.mipCount == 0 || tex.width == 0 || tex.height == 0)
    return false;
  std::error_code ec;
  std::filesystem::create_directories(cacheDir, ec);
  if (ec)
    return false;

  const auto finalPath = cacheFilePath(cacheDir, tex.contentHash);
  static std::atomic<uint64_t> seq{0};
  const uint64_t id = seq.fetch_add(1, std::memory_order_relaxed);
#ifdef _WIN32
  const uint64_t pid = uint64_t(GetCurrentProcessId());
#else
  const uint64_t pid = 0;
#endif
  const auto tmpPath =
      finalPath.string() + "." + std::to_string(pid) + "." +
      std::to_string(id) + ".tmp";

  CacheHeader hdr{};
  std::memcpy(hdr.magic, "FRBC", 4);
  hdr.version = kCacheVersion;
  hdr.vkFormat = uint32_t(tex.format);
  hdr.width = tex.width;
  hdr.height = tex.height;
  hdr.mipCount = tex.mipCount;
  hdr.dataSize = uint64_t(tex.data.size());
  hdr.contentHash = tex.contentHash;

  {
    std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
    if (!out)
      return false;
    out.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char *>(tex.data.data()),
              static_cast<std::streamsize>(tex.data.size()));
    out.flush();
    if (!out) {
      out.close();
      std::filesystem::remove(tmpPath, ec);
      return false;
    }
  }

  std::filesystem::rename(tmpPath, finalPath, ec);
  if (ec) {
    // On Windows rename may fail if destination already exists concurrently.
    std::error_code ec2;
    std::filesystem::remove(finalPath, ec2);
    ec.clear();
    std::filesystem::rename(tmpPath, finalPath, ec);
    if (ec) {
      std::filesystem::remove(tmpPath, ec2);
      return false;
    }
  }
  return true;
}

CompressedTexture loadOrCompressTexture(const uint8_t *rgba, uint32_t width,
                                        uint32_t height, TextureUsage usage,
                                        uint64_t contentHash,
                                        bool *outCacheHit) {
  const auto dir = defaultTextureCacheDir();
  using Clock = std::chrono::steady_clock;

  auto t0 = Clock::now();
  CompressedTexture cached;
  if (loadCompressedCache(dir, contentHash, width, height, cached)) {
    double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    {
      std::lock_guard lock(gCacheMutex);
      ++gStats.hits;
      gStats.cacheReadMs += ms;
      gStats.rawBytes += uint64_t(width) * height * 4;
      gStats.compressedBytes += cached.data.size();
    }
    if (outCacheHit)
      *outCacheHit = true;
    return cached;
  }

  auto t1 = Clock::now();
  CompressedTexture tex = compressTexture(rgba, width, height, usage);
  tex.contentHash = contentHash;
  double ms = std::chrono::duration<double, std::milli>(Clock::now() - t1).count();
  saveCompressedCache(dir, tex);
  {
    std::lock_guard lock(gCacheMutex);
    ++gStats.misses;
    gStats.encodeMs += ms;
    gStats.rawBytes += uint64_t(width) * height * 4;
    gStats.compressedBytes += tex.data.size();
  }
  if (outCacheHit)
    *outCacheHit = false;
  return tex;
}

TextureCacheStats textureCacheStats() {
  std::lock_guard lock(gCacheMutex);
  return gStats;
}

void resetTextureCacheStats() {
  std::lock_guard lock(gCacheMutex);
  gStats = {};
}

} // namespace fr
