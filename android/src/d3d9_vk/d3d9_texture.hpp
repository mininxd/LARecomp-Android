#pragma once
// Xbox 360 Xenos GPUTEXTURE_FETCH_CONSTANT decoder and universal Android texture translator.
// Handles big-endian byte-swap rules, Morton/tiled address decoding, and Vulkan 1.1 format mapping
// with software-decode fallback flags for BCn formats absent on some mobile GPUs (e.g. Mali/PowerVR).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

// Subset of Xenos GPUTEXTUREFORMAT values encountered in Xbox 360 D3D9 titles.
enum class XenosTextureFormat : uint8_t {
  k1Reverse = 0,
  k1 = 1,
  k8 = 2,
  k1_5_5_5 = 3,
  k5_6_5 = 4,
  k6_5_5 = 5,
  k8_8_8_8 = 6,
  k2_10_10_10 = 7,
  k8A = 8,
  k8B = 9,
  k8_8 = 10,
  kCrY1CbY0Rep = 11,
  kY1CrY0CbRep = 12,
  k16_16Edram = 13,
  k8_8_8_8A = 14,
  k4_4_4_4 = 15,
  k10_11_11 = 16,
  k11_11_10 = 17,
  kDXT1 = 18,
  kDXT2_3 = 19,
  kDXT4_5 = 20,
  k16_16_16_16Edram = 21,
  k24_8 = 22,
  k24_8Float = 23,
  k16 = 24,
  k16_16 = 25,
  k16_16_16_16 = 26,
  k16Expand = 27,
  k16_16Expand = 28,
  k16_16_16_16Expand = 29,
  k16Float = 30,
  k16_16Float = 31,
  k16_16_16_16Float = 32,
  k32 = 33,
  k32_32 = 34,
  k32_32_32_32 = 35,
  k32Float = 36,
  k32_32Float = 37,
  k32_32_32_32Float = 38,
  k32As8 = 39,
  k32As8_8 = 40,
  k16Mpeg = 41,
  k16_16Mpeg = 42,
  k8Interlaced = 43,
  k32As8Interlaced = 44,
  k32As8_8Interlaced = 45,
  k16Interlaced = 46,
  k16MpegInterlaced = 47,
  k16_16MpegInterlaced = 48,
  kDXN = 49,
  k8_8_8_8As16_16_16_16 = 50,
  kDXT1As16_16_16_16 = 51,
  kDXT2_3As16_16_16_16 = 52,
  kDXT4_5As16_16_16_16 = 53,
  k2_10_10_10As16_16_16_16 = 54,
  k10_11_11As16_16_16_16 = 55,
  k11_11_10As16_16_16_16 = 56,
  k32_32_32Float = 57,
  kDXT3A = 58,
  kDXT5A = 59,
  kCTX1 = 60,
  kDXT3AAs1_1_1_1 = 61,
  k8_8_8_8GammaEdram = 62,
  k2_10_10_10FloatEdram = 63,
};

enum class XenosEndian : uint8_t {
  kNone = 0,
  k8in16 = 1,
  k8in32 = 2,
  k16in32 = 3,
};

enum class XenosDimension : uint8_t {
  k1D = 0,
  k2D = 1,
  k3D = 2,
  kCube = 3,
};

enum class XenosClampMode : uint8_t {
  kRepeat = 0,
  kMirroredRepeat = 1,
  kClampToEdge = 2,
  kMirrorOnceToEdge = 3,
  kClampToHalfway = 4,
  kMirrorOnceToHalfway = 5,
  kClampToBorder = 6,
  kMirrorOnceToBorder = 7,
};

enum class XenosFilterMode : uint8_t {
  kPoint = 0,
  kLinear = 1,
  kKeepMip = 2,
  kUseFetchConst = 3,
};

struct TextureFetchDesc {
  uint32_t base_addr = 0;       // Guest physical address (base_address << 12)
  uint32_t mip_addr = 0;        // Guest physical mip tail address
  uint32_t width = 0;           // Pixels (1..8192)
  uint32_t height = 0;          // Pixels (1..8192)
  uint32_t depth = 1;           // Slices (1 for 1D/2D, 6 for Cube)
  uint32_t pitch = 0;           // Row pitch in pixels
  uint32_t min_mip = 0;
  uint32_t max_mip = 0;
  bool tiled = false;
  bool packed_mips = false;
  bool srgb_hint = false;
  XenosTextureFormat format = XenosTextureFormat::k8_8_8_8;
  XenosEndian endian = XenosEndian::kNone;
  XenosDimension dimension = XenosDimension::k2D;
  XenosClampMode clamp_x = XenosClampMode::kRepeat;
  XenosClampMode clamp_y = XenosClampMode::kRepeat;
  XenosClampMode clamp_z = XenosClampMode::kRepeat;
  XenosFilterMode min_filter = XenosFilterMode::kLinear;
  XenosFilterMode mag_filter = XenosFilterMode::kLinear;
  XenosFilterMode mip_filter = XenosFilterMode::kLinear;
  uint32_t swizzle = 0x688u;    // Default identity XYZW swizzle
  uint64_t key_hash = 0;
};

struct TextureFormatInfo {
  const char* name = "unknown";
  uint32_t vk_format = 0;             // Core VkFormat numeric value (preferred native)
  uint32_t fallback_vk_format = 37;   // VK_FORMAT_R8G8B8A8_UNORM fallback for universal Android
  uint8_t bytes_per_block = 4;
  uint8_t block_width = 1;
  uint8_t block_height = 1;
  bool is_compressed = false;
  bool is_depth = false;
};

// Decodes a 6-dword (24-byte) Xenos GPUTEXTURE_FETCH_CONSTANT from 6 host uint32 words.
TextureFetchDesc DecodeTextureFetch(const std::array<uint32_t, 6>& dwords);

// Decodes directly from Xbox 360 big-endian guest memory.
TextureFetchDesc DecodeTextureFetchBe(const uint8_t* guest_mem, uint32_t mem_size,
                                      uint32_t fetch_guest_addr);

// Returns universal Android format metadata (native VkFormat + uncompressed fallback).
TextureFormatInfo GetTextureFormatInfo(XenosTextureFormat fmt);

// Chooses VkFormat honoring runtime GPU feature support (e.g. textureCompressionBC).
uint32_t ChooseUniversalVkFormat(XenosTextureFormat fmt, bool has_bc_compression);

// In-place Xbox 360 GPU endian swap helpers.
void ApplyXenosEndianSwap(uint8_t* data, size_t byte_count, XenosEndian endian);

// Computes Xbox 360 32x32 macro-tiled texel byte offset for a linear pixel/block coordinate.
uint32_t Tiled2DBlockOffset(uint32_t bx, uint32_t by, uint32_t pitch_blocks,
                            uint32_t bytes_per_block);

// Untiles a 2D texture level into a tightly-packed linear destination buffer.
void Untile2DLevel(const uint8_t* src, uint8_t* dst, uint32_t width_px, uint32_t height_px,
                   const TextureFormatInfo& info, XenosEndian endian);

// High-level decoder for MCLA's grcTextureXenon object (reads D3DTexture* at +28, then
// decodes its 6-dword Xenos GPUTEXTURE_FETCH_CONSTANT at +28/+32 depending on header layout).
struct GrcTextureInfo {
  uint32_t grc_tex_va = 0;
  uint32_t d3d_tex_va = 0;
  TextureFetchDesc fetch{};
  TextureFormatInfo format_info{};
  bool valid = false;
  bool needs_bc_fallback = false;
};

GrcTextureInfo DecodeGrcTextureXenonBe(const uint8_t* guest_mem, uint32_t mem_size,
                                       uint32_t grc_tex_va, uint32_t fetch_offset_in_d3d = 0x1Cu,
                                       bool has_bc_compression = false);

std::string FormatTextureLogLine(const GrcTextureInfo& info);

#ifdef D3D9_VK_HAS_VULKAN
VkSamplerAddressMode ToVkAddressMode(XenosClampMode mode);
VkFilter ToVkFilter(XenosFilterMode mode);
VkSamplerMipmapMode ToVkMipmapMode(XenosFilterMode mode);
inline VkFormat ToVkFormat(uint32_t vk_fmt) { return static_cast<VkFormat>(vk_fmt); }
#endif

}  // namespace mcla::d3d9_vk
