#include "../src/texture_compress.hpp"
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

using namespace fr;

static void expect(bool ok, const char *msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

struct ErrorStats {
  double psnr = 0.0;
  int maxErr = 0;
};

static ErrorStats measureError(const uint8_t *orig, const uint8_t *dec,
                               uint32_t w, uint32_t h, int channels,
                               const int chanList[4]) {
  double mse = 0.0;
  int maxE = 0;
  size_t count = size_t(w) * h * channels;
  for (uint32_t i = 0; i < w * h; ++i) {
    for (int k = 0; k < channels; ++k) {
      int c = chanList[k];
      int d = int(orig[i * 4 + c]) - int(dec[i * 4 + c]);
      maxE = std::max(maxE, std::abs(d));
      mse += double(d * d);
    }
  }
  mse /= double(count);
  ErrorStats s;
  s.psnr = mse > 0.0 ? 10.0 * std::log10((255.0 * 255.0) / mse) : 99.0;
  s.maxErr = maxE;
  return s;
}

static std::vector<uint8_t> decodeMip0(const CompressedTexture &ct) {
  std::vector<uint8_t> out(size_t(ct.width) * ct.height * 4, 255);
  uint32_t bxCount = (ct.width + 3u) / 4u;
  uint32_t byCount = (ct.height + 3u) / 4u;
  uint32_t bSize = (ct.format == VK_FORMAT_BC1_RGB_SRGB_BLOCK ||
                    ct.format == VK_FORMAT_BC4_UNORM_BLOCK)
                       ? 8u
                       : 16u;
  for (uint32_t by = 0; by < byCount; ++by) {
    for (uint32_t bx = 0; bx < bxCount; ++bx) {
      const uint8_t *src =
          ct.data.data() + (size_t(by) * bxCount + bx) * bSize;
      uint8_t blk[16 * 4];
      uint8_t rOnly[16];
      switch (ct.format) {
      case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
        decodeBC1Block(src, blk);
        break;
      case VK_FORMAT_BC3_SRGB_BLOCK:
      case VK_FORMAT_BC3_UNORM_BLOCK:
        decodeBC3Block(src, blk);
        break;
      case VK_FORMAT_BC4_UNORM_BLOCK:
        decodeBC4Block(src, rOnly);
        for (int i = 0; i < 16; ++i) {
          blk[i * 4 + 0] = rOnly[i];
          blk[i * 4 + 1] = rOnly[i];
          blk[i * 4 + 2] = rOnly[i];
          blk[i * 4 + 3] = 255;
        }
        break;
      case VK_FORMAT_BC5_UNORM_BLOCK:
        decodeBC5Block(src, blk);
        break;
      case VK_FORMAT_BC7_SRGB_BLOCK:
      case VK_FORMAT_BC7_UNORM_BLOCK:
        decodeBC7Mode6Block(src, blk);
        break;
      default:
        throw std::runtime_error("Unexpected BC format");
      }
      for (uint32_t py = 0; py < 4; ++py) {
        uint32_t y = by * 4u + py;
        if (y >= ct.height)
          continue;
        for (uint32_t px = 0; px < 4; ++px) {
          uint32_t x = bx * 4u + px;
          if (x >= ct.width)
            continue;
          for (int c = 0; c < 4; ++c)
            out[(size_t(y) * ct.width + x) * 4 + c] =
                blk[(py * 4u + px) * 4 + c];
        }
      }
    }
  }
  return out;
}

static std::vector<uint8_t> makeSkinGradient(uint32_t w, uint32_t h,
                                             bool withAlpha = false) {
  std::vector<uint8_t> img(size_t(w) * h * 4);
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      float u = float(x) / float(std::max(1u, w - 1u));
      float v = float(y) / float(std::max(1u, h - 1u));
      float r = 190.f + 45.f * u - 18.f * v + 6.f * std::sin(u * 9.f + v * 5.f);
      float g = 148.f + 36.f * u - 22.f * v + 5.f * std::cos(u * 7.f - v * 6.f);
      float b = 122.f + 28.f * u - 20.f * v + 4.f * std::sin(v * 11.f);
      uint8_t a = 255;
      if (withAlpha) {
        float edge = std::sin(u * 25.f) * std::cos(v * 21.f) * 0.5f + 0.5f;
        a = uint8_t(std::clamp(int(edge * 255.f), 0, 255));
      }
      auto *p = &img[(size_t(y) * w + x) * 4];
      p[0] = uint8_t(std::clamp(int(r), 0, 255));
      p[1] = uint8_t(std::clamp(int(g), 0, 255));
      p[2] = uint8_t(std::clamp(int(b), 0, 255));
      p[3] = a;
    }
  }
  return img;
}

static std::vector<uint8_t> makeNormalMap(uint32_t w, uint32_t h) {
  std::vector<uint8_t> img(size_t(w) * h * 4);
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      float u = float(x) / float(std::max(1u, w - 1u)) * 2.f - 1.f;
      float v = float(y) / float(std::max(1u, h - 1u)) * 2.f - 1.f;
      float nx = 0.45f * std::sin(u * 3.14159f * 2.f) * std::cos(v * 2.f);
      float ny = 0.45f * std::cos(u * 2.f) * std::sin(v * 3.14159f * 2.f);
      float nz = std::sqrt(std::max(0.f, 1.f - nx * nx - ny * ny));
      auto *p = &img[(size_t(y) * w + x) * 4];
      p[0] = uint8_t(std::clamp(int(std::lround((nx * 0.5f + 0.5f) * 255.f)), 0, 255));
      p[1] = uint8_t(std::clamp(int(std::lround((ny * 0.5f + 0.5f) * 255.f)), 0, 255));
      p[2] = uint8_t(std::clamp(int(std::lround((nz * 0.5f + 0.5f) * 255.f)), 0, 255));
      p[3] = 255;
    }
  }
  return img;
}

static void testMipGeneration() {
  // 1. sRGB checkerboard (0, 255) must average in linear space (~188, NOT ~127).
  std::vector<uint8_t> checker(4 * 4 * 4);
  for (uint32_t y = 0; y < 4; ++y) {
    for (uint32_t x = 0; x < 4; ++x) {
      uint8_t v = ((x + y) & 1u) ? 255 : 0;
      auto *p = &checker[(size_t(y) * 4 + x) * 4];
      p[0] = p[1] = p[2] = v;
      p[3] = 255;
    }
  }
  auto srgbMips = generateMipChain(checker.data(), 4, 4, TextureUsage::Albedo, false);
  expect(srgbMips.size() == 3 && srgbMips[2].width == 1 && srgbMips[2].height == 1,
         "Mip chain must reach 1x1");
  int mid = srgbMips[1].rgba[0];
  printf("sRGB checkerboard mip1: %d (expected ~188)\n", mid);
  expect(mid >= 184 && mid <= 192, "sRGB mip must average in linear space");

  // 2. Normal map mip re-normalization keeps unit length.
  auto norm = makeNormalMap(37, 29);
  auto normMips = generateMipChain(norm.data(), 37, 29, TextureUsage::Normal, false);
  expect(normMips.back().width == 1 && normMips.back().height == 1,
         "Non-POT normal mip chain must reach 1x1");
  for (size_t lvl = 1; lvl < normMips.size(); ++lvl) {
    const auto &m = normMips[lvl];
    for (size_t i = 0; i < size_t(m.width) * m.height; ++i) {
      float nx = m.rgba[i * 4 + 0] * (2.f / 255.f) - 1.f;
      float ny = m.rgba[i * 4 + 1] * (2.f / 255.f) - 1.f;
      float nz = m.rgba[i * 4 + 2] * (2.f / 255.f) - 1.f;
      float len = std::sqrt(nx * nx + ny * ny + nz * nz);
      expect(std::fabs(len - 1.f) < 0.04f, "Normal mip vector must remain unit length");
    }
  }
}

static void testFormats() {
  const int rgb[4] = {0, 1, 2, 0};
  const int rgba[4] = {0, 1, 2, 3};
  const int rOnly[4] = {0, 0, 0, 0};
  const int rg[4] = {0, 1, 0, 0};

  // Smooth skin gradient (non-multiple-of-4: 37x29 and 64x64)
  auto skin = makeSkinGradient(64, 64, false);
  auto ctBC1 = compressTexture(skin.data(), 64, 64, TextureUsage::Emissive,
                               VK_FORMAT_BC1_RGB_SRGB_BLOCK);
  auto decBC1 = decodeMip0(ctBC1);
  auto errBC1 = measureError(skin.data(), decBC1.data(), 64, 64, 3, rgb);

  auto ctBC7 = compressTexture(skin.data(), 64, 64, TextureUsage::Albedo,
                               VK_FORMAT_BC7_SRGB_BLOCK);
  auto decBC7 = decodeMip0(ctBC7);
  auto errBC7 = measureError(skin.data(), decBC7.data(), 64, 64, 3, rgb);

  printf("Skin BC1: PSNR=%.2f dB max=%d | BC7m6: PSNR=%.2f dB max=%d\n",
         errBC1.psnr, errBC1.maxErr, errBC7.psnr, errBC7.maxErr);
  expect(errBC1.psnr > 34.0, "BC1 PSNR too low");
  expect(errBC7.psnr > 42.0 && errBC7.psnr > errBC1.psnr + 4.0,
         "BC7 Mode 6 must clearly outperform BC1 on smooth skin gradients");

  // BC3 with alpha
  auto alphaTex = makeSkinGradient(37, 29, true);
  auto ctBC3 = compressTexture(alphaTex.data(), 37, 29, TextureUsage::Albedo);
  expect(ctBC3.format == VK_FORMAT_BC3_SRGB_BLOCK, "Alpha albedo must select BC3_SRGB");
  expect(ctBC3.mips.back().width == 1 && ctBC3.mips.back().height == 1,
         "BC3 NPOT mip tail must reach 1x1");
  auto decBC3 = decodeMip0(ctBC3);
  auto errBC3 = measureError(alphaTex.data(), decBC3.data(), 37, 29, 4, rgba);
  const int aCh[4] = {3, 0, 0, 0};
  auto errBC3A = measureError(alphaTex.data(), decBC3.data(), 37, 29, 1, aCh);
  printf("Alpha BC3 (37x29): RGBA PSNR=%.2f dB max=%d | Alpha PSNR=%.2f dB max=%d\n",
         errBC3.psnr, errBC3.maxErr, errBC3A.psnr, errBC3A.maxErr);
  // High-frequency 0..255 wave spans full range per block (BC4 step ~36 => max err <= 18).
  expect(errBC3.psnr > 32.0 && errBC3A.psnr > 30.0 && errBC3A.maxErr <= 18,
         "BC3 quality too low");

  // BC4 occlusion with 0/255 extremes + smooth ramp
  std::vector<uint8_t> occ(37 * 29 * 4);
  for (uint32_t y = 0; y < 29; ++y) {
    for (uint32_t x = 0; x < 37; ++x) {
      uint8_t v = (x == 0) ? 0 : (x == 36) ? 255 : uint8_t((x * 255) / 36);
      auto *p = &occ[(size_t(y) * 37 + x) * 4];
      p[0] = p[1] = p[2] = v;
      p[3] = 255;
    }
  }
  auto ctBC4 = compressTexture(occ.data(), 37, 29, TextureUsage::Occlusion);
  expect(ctBC4.format == VK_FORMAT_BC4_UNORM_BLOCK, "Occlusion must select BC4");
  auto decBC4 = decodeMip0(ctBC4);
  auto errBC4 = measureError(occ.data(), decBC4.data(), 37, 29, 1, rOnly);
  printf("Occ BC4 (37x29): PSNR=%.2f dB max=%d\n", errBC4.psnr, errBC4.maxErr);
  expect(errBC4.psnr > 42.0, "BC4 PSNR too low");

  // BC5 normal map + angular error check
  auto nrm = makeNormalMap(37, 29);
  auto ctBC5 = compressTexture(nrm.data(), 37, 29, TextureUsage::Normal);
  expect(ctBC5.format == VK_FORMAT_BC5_UNORM_BLOCK, "Normal must select BC5");
  auto decBC5 = decodeMip0(ctBC5);
  auto errBC5 = measureError(nrm.data(), decBC5.data(), 37, 29, 2, rg);
  double maxDeg = 0.0, avgDeg = 0.0;
  for (uint32_t i = 0; i < 37 * 29; ++i) {
    auto unpack = [](const uint8_t *p, bool reconstructZ) {
      float x = p[0] * (2.f / 255.f) - 1.f;
      float y = p[1] * (2.f / 255.f) - 1.f;
      float z = reconstructZ ? std::sqrt(std::max(0.f, 1.f - x * x - y * y))
                             : (p[2] * (2.f / 255.f) - 1.f);
      float l = std::sqrt(x * x + y * y + z * z);
      return std::array<float, 3>{x / l, y / l, z / l};
    };
    auto a = unpack(&nrm[i * 4], false);
    auto b = unpack(&decBC5[i * 4], true);
    float dot = std::clamp(a[0] * b[0] + a[1] * b[1] + a[2] * b[2], -1.f, 1.f);
    double deg = std::acos(double(dot)) * (180.0 / 3.141592653589793);
    avgDeg += deg;
    maxDeg = std::max(maxDeg, deg);
  }
  avgDeg /= double(37 * 29);
  printf("Normal BC5 (37x29): RG PSNR=%.2f dB max=%d | angle avg=%.3f deg max=%.3f deg\n",
         errBC5.psnr, errBC5.maxErr, avgDeg, maxDeg);
  expect(errBC5.psnr > 42.0 && avgDeg < 0.8 && maxDeg < 3.0,
         "BC5 normal accuracy too low");

  // Solid constant block edge case across all formats
  std::vector<uint8_t> solid(16 * 16 * 4);
  for (size_t i = 0; i < 16 * 16; ++i) {
    solid[i * 4 + 0] = 128;
    solid[i * 4 + 1] = 128;
    solid[i * 4 + 2] = 255;
    solid[i * 4 + 3] = 255;
  }
  auto sBC5 = compressTexture(solid.data(), 16, 16, TextureUsage::Normal);
  auto sDec = decodeMip0(sBC5);
  expect(sDec[0] == 128 && sDec[1] == 128, "BC5 flat normal must be exact");
  auto sBC7 = compressTexture(solid.data(), 16, 16, TextureUsage::Albedo);
  auto sDec7 = decodeMip0(sBC7);
  expect(std::abs(int(sDec7[0]) - 128) <= 1 && sDec7[3] == 255,
         "BC7 solid block must be near-exact with opaque alpha");
}

static void testDiskCache() {
  auto dir = std::filesystem::temp_directory_path() /
             ("fr-texcache-test-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  setTextureCacheDirOverride(dir);
  resetTextureCacheStats();

  auto skin = makeSkinGradient(32, 32, false);
  uint64_t hash = hashTextureContent(skin.data(), skin.size(), 32, 32,
                                     TextureUsage::Albedo);
  bool hit = true;
  auto first = loadOrCompressTexture(skin.data(), 32, 32, TextureUsage::Albedo,
                                     hash, &hit);
  expect(!hit, "First cache load must be a miss");

  auto second = loadOrCompressTexture(skin.data(), 32, 32, TextureUsage::Albedo,
                                      hash, &hit);
  expect(hit && second.format == first.format && second.data == first.data &&
             second.mips.size() == first.mips.size(),
         "Second cache load must hit and match bit-for-bit");

  // Corrupt the cache file header and verify recovery
  auto entries = std::filesystem::directory_iterator(dir);
  expect(entries != std::filesystem::end(entries), "Cache file must exist");
  auto filePath = entries->path();
  {
    std::ofstream bad(filePath, std::ios::binary | std::ios::trunc);
    bad << "BAD!corrupted-header-data";
  }
  CompressedTexture probe;
  expect(!loadCompressedCache(dir, hash, 32, 32, probe),
         "Corrupted cache file must be rejected");
  auto recovered = loadOrCompressTexture(skin.data(), 32, 32,
                                         TextureUsage::Albedo, hash, &hit);
  expect(!hit && recovered.data == first.data,
         "Corrupted cache file must transparently re-encode");

  setTextureCacheDirOverride({});
  std::filesystem::remove_all(dir);
}

int main() try {
  expect(!shouldCompressTexture(1, 1) && !shouldCompressTexture(8, 8) &&
             !shouldCompressTexture(15, 64) && shouldCompressTexture(16, 16),
         "shouldCompressTexture threshold mismatch");
  testMipGeneration();
  testFormats();
  testDiskCache();
  puts("PASS BC1 BC3 BC4 BC5 BC7m6 mip-chain disk-cache");
  return 0;
} catch (const std::exception &e) {
  puts(e.what());
  return 1;
}
