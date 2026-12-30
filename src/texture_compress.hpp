#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>
#include <vulkan/vulkan.h>

namespace fr {

enum class TextureUsage : uint32_t {
  Albedo = 0,       // sRGB color; auto-selects BC7_SRGB (opaque) or BC3_SRGB (alpha)
  MetalRough = 1,   // linear UNORM (G=roughness, B=metallic) -> BC7_UNORM
  Normal = 2,       // tangent-space normal map (RG) -> BC5_UNORM
  Occlusion = 3,    // single-channel AO (R) -> BC4_UNORM
  Emissive = 4,     // sRGB emissive color (RGB) -> BC1_RGB_SRGB
  DetailNormal = 5, // tangent-space detail normal map (RG) -> BC5_UNORM
  LinearData = 6,   // generic linear RGBA (uncompressed fallback)
};

struct CompressedMip {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t offset = 0;
  uint32_t size = 0;
};

struct CompressedTexture {
  VkFormat format = VK_FORMAT_UNDEFINED;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t mipCount = 0;
  uint64_t contentHash = 0;
  std::vector<CompressedMip> mips;
  std::vector<uint8_t> data;
};

// Returns true if the texture is large enough to benefit from BCn compression.
bool shouldCompressTexture(uint32_t width, uint32_t height);

// Computes FNV-1a 64-bit hash over RGBA bytes + semantic usage + dimensions.
uint64_t hashTextureContent(const uint8_t *rgba, size_t byteSize,
                            uint32_t width, uint32_t height,
                            TextureUsage usage);

// Generates the full mip chain using usage-appropriate filtering:
//   - sRGB linear-space box filter for Albedo / Emissive (alpha-weighted when alpha < 250)
//   - Re-normalized tangent-space XYZ average for Normal / DetailNormal
//   - Linear box filter for MetalRough / Occlusion / LinearData
struct MipImage {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};
std::vector<MipImage> generateMipChain(const uint8_t *rgba, uint32_t width,
                                       uint32_t height, TextureUsage usage,
                                       bool hasAlpha = false);

// Block encoders (input: 16 RGBA8 pixels in row-major 4x4 order).
void encodeBC1Block(const uint8_t pixels[16 * 4], uint8_t out[8],
                    bool maskTransparent = false);
void encodeBC3Block(const uint8_t pixels[16 * 4], uint8_t out[16]);
void encodeBC4Block(const uint8_t values[16], uint8_t out[8]);
void encodeBC5Block(const uint8_t pixels[16 * 4], uint8_t out[16]);
void encodeBC7Mode6Block(const uint8_t pixels[16 * 4], uint8_t out[16],
                         bool assumeOpaque = false);

// Software block decoders (used by unit tests for round-trip verification).
void decodeBC1Block(const uint8_t in[8], uint8_t out[16 * 4]);
void decodeBC3Block(const uint8_t in[16], uint8_t out[16 * 4]);
void decodeBC4Block(const uint8_t in[8], uint8_t out[16]);
void decodeBC5Block(const uint8_t in[16], uint8_t out[16 * 4]);
void decodeBC7Mode6Block(const uint8_t in[16], uint8_t out[16 * 4]);

// Compresses an RGBA8 texture (with full pre-generated mip chain) to a specific BC format.
CompressedTexture compressTexture(const uint8_t *rgba, uint32_t width,
                                  uint32_t height, TextureUsage usage,
                                  VkFormat forceFormat = VK_FORMAT_UNDEFINED);

// Returns the default disk cache directory (%LOCALAPPDATA%\FarReach\TexCache).
std::filesystem::path defaultTextureCacheDir();

// Loads a compressed texture from disk cache, returning false on miss/corrupt/mismatch.
bool loadCompressedCache(const std::filesystem::path &cacheDir,
                         uint64_t contentHash, uint32_t width, uint32_t height,
                         CompressedTexture &out);

// Atomically writes a compressed texture to the disk cache (.tmp + rename).
bool saveCompressedCache(const std::filesystem::path &cacheDir,
                         const CompressedTexture &tex);

// Loads from disk cache or compresses and caches atomically.
CompressedTexture loadOrCompressTexture(const uint8_t *rgba, uint32_t width,
                                        uint32_t height, TextureUsage usage,
                                        uint64_t contentHash,
                                        bool *outCacheHit = nullptr);

// Optional override for isolated testing (empty resets to defaultTextureCacheDir()).
void setTextureCacheDirOverride(const std::filesystem::path &dir);

// Optional runtime stats (reset/read by tests or diagnostics).
struct TextureCacheStats {
  uint64_t hits = 0;
  uint64_t misses = 0;
  double encodeMs = 0.0;
  double cacheReadMs = 0.0;
  uint64_t rawBytes = 0;
  uint64_t compressedBytes = 0;
};
TextureCacheStats textureCacheStats();
void resetTextureCacheStats();

} // namespace fr
