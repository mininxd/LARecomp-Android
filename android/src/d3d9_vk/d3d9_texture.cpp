#include "d3d9_texture.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

namespace {

inline uint32_t Bits(uint32_t word, uint32_t shift, uint32_t width) {
  return (word >> shift) & ((1u << width) - 1u);
}

// Core Vulkan 1.1 numeric format constants (identical to vulkan_core.h).
constexpr uint32_t kVkR8Unorm = 9;
constexpr uint32_t kVkR8G8Unorm = 16;
constexpr uint32_t kVkR5G6B5Unorm = 4;
constexpr uint32_t kVkA1R5G5B5Unorm = 6;
constexpr uint32_t kVkR4G4B4A4Unorm = 2;
constexpr uint32_t kVkR8G8B8A8Unorm = 37;
constexpr uint32_t kVkA2B10G10R10Unorm = 64;
constexpr uint32_t kVkR16Unorm = 70;
constexpr uint32_t kVkR16Sfloat = 76;
constexpr uint32_t kVkR16G16Unorm = 77;
constexpr uint32_t kVkR16G16Sfloat = 83;
constexpr uint32_t kVkR16G16B16A16Unorm = 91;
constexpr uint32_t kVkR16G16B16A16Sfloat = 97;
constexpr uint32_t kVkR32Sfloat = 100;
constexpr uint32_t kVkR32G32Sfloat = 103;
constexpr uint32_t kVkR32G32B32A32Sfloat = 109;
constexpr uint32_t kVkD24UnormS8Uint = 129;
constexpr uint32_t kVkBc1RgbaUnorm = 133;
constexpr uint32_t kVkBc2Unorm = 135;
constexpr uint32_t kVkBc3Unorm = 137;
constexpr uint32_t kVkBc5Unorm = 141;

}  // namespace

TextureFetchDesc DecodeTextureFetch(const std::array<uint32_t, 6>& d) {
  TextureFetchDesc out{};
  // DWORD 0: type[1:0], sign[9:2], clamp_x[12:10], clamp_y[15:13], clamp_z[18:16], pitch[30:22]
  out.clamp_x = static_cast<XenosClampMode>(Bits(d[0], 10, 3));
  out.clamp_y = static_cast<XenosClampMode>(Bits(d[0], 13, 3));
  out.clamp_z = static_cast<XenosClampMode>(Bits(d[0], 16, 3));
  out.pitch = Bits(d[0], 22, 9) * 32u;

  // DWORD 1: format[5:0], endian[7:6], request_size[9:8], stacked[10], clamp_policy[11],
  //          base_address[31:12]
  out.format = static_cast<XenosTextureFormat>(Bits(d[1], 0, 6));
  out.endian = static_cast<XenosEndian>(Bits(d[1], 6, 2));
  out.base_addr = (d[1] & 0xFFFFF000u);

  // DWORD 2: size union (1D/2D/3D/Cube). 2D: width[12:0], height[25:13].
  // Dimension is in DWORD 5 [10:9] on Xenos fetch constant.
  out.dimension = static_cast<XenosDimension>(Bits(d[5], 9, 2));
  switch (out.dimension) {
    case XenosDimension::k1D:
      out.width = Bits(d[2], 0, 24) + 1u;
      out.height = 1u;
      out.depth = 1u;
      break;
    case XenosDimension::k2D:
      out.width = Bits(d[2], 0, 13) + 1u;
      out.height = Bits(d[2], 13, 13) + 1u;
      out.depth = 1u;
      break;
    case XenosDimension::k3D:
      out.width = Bits(d[2], 0, 11) + 1u;
      out.height = Bits(d[2], 11, 11) + 1u;
      out.depth = Bits(d[2], 22, 10) + 1u;
      break;
    case XenosDimension::kCube:
      out.width = Bits(d[2], 0, 13) + 1u;
      out.height = Bits(d[2], 13, 13) + 1u;
      out.depth = 6u;
      break;
  }

  // DWORD 3: swizzle[11:0], exp_adjust[17:12], mag_filter[20:19], min_filter[22:21],
  //          mip_filter[24:23], aniso_filter[27:25]
  out.swizzle = Bits(d[3], 0, 12);
  out.mag_filter = static_cast<XenosFilterMode>(Bits(d[3], 19, 2));
  out.min_filter = static_cast<XenosFilterMode>(Bits(d[3], 21, 2));
  out.mip_filter = static_cast<XenosFilterMode>(Bits(d[3], 23, 2));

  // DWORD 4: mip_min_level[5:2], mip_max_level[9:6]
  out.min_mip = Bits(d[4], 2, 4);
  out.max_mip = Bits(d[4], 6, 4);

  // DWORD 5: packed_mips[0], dimension[10:9], tiled[8]? (Xenos DWORD1 bit 11 = tiled in header,
  //          DWORD0 bit 31 = tiled in fetch constant).
  out.tiled = Bits(d[0], 31, 1) != 0;
  out.packed_mips = Bits(d[5], 0, 1) != 0;
  out.mip_addr = d[5] & 0xFFFFF000u;

  out.key_hash = HashBytes64(d.data(), sizeof(d));
  return out;
}

TextureFetchDesc DecodeTextureFetchBe(const uint8_t* guest_mem, uint32_t mem_size,
                                      uint32_t fetch_guest_addr) {
  if (!guest_mem || fetch_guest_addr + 24u > mem_size) {
    return TextureFetchDesc{};
  }
  std::array<uint32_t, 6> dwords{};
  for (uint32_t i = 0; i < 6; ++i) {
    dwords[i] = ReadBe32(guest_mem, fetch_guest_addr + i * 4u);
  }
  return DecodeTextureFetch(dwords);
}

TextureFormatInfo GetTextureFormatInfo(XenosTextureFormat fmt) {
  switch (fmt) {
    case XenosTextureFormat::k8:
    case XenosTextureFormat::k8A:
    case XenosTextureFormat::k8B:
      return {"k8", kVkR8Unorm, kVkR8G8B8A8Unorm, 1, 1, 1, false, false};
    case XenosTextureFormat::k8_8:
      return {"k8_8", kVkR8G8Unorm, kVkR8G8B8A8Unorm, 2, 1, 1, false, false};
    case XenosTextureFormat::k1_5_5_5:
      return {"k1_5_5_5", kVkA1R5G5B5Unorm, kVkR8G8B8A8Unorm, 2, 1, 1, false, false};
    case XenosTextureFormat::k5_6_5:
      return {"k5_6_5", kVkR5G6B5Unorm, kVkR8G8B8A8Unorm, 2, 1, 1, false, false};
    case XenosTextureFormat::k4_4_4_4:
      return {"k4_4_4_4", kVkR4G4B4A4Unorm, kVkR8G8B8A8Unorm, 2, 1, 1, false, false};
    case XenosTextureFormat::k8_8_8_8:
    case XenosTextureFormat::k8_8_8_8A:
    case XenosTextureFormat::k8_8_8_8As16_16_16_16:
    case XenosTextureFormat::k8_8_8_8GammaEdram:
      return {"k8_8_8_8", kVkR8G8B8A8Unorm, kVkR8G8B8A8Unorm, 4, 1, 1, false, false};
    case XenosTextureFormat::k2_10_10_10:
    case XenosTextureFormat::k2_10_10_10As16_16_16_16:
      return {"k2_10_10_10", kVkA2B10G10R10Unorm, kVkR8G8B8A8Unorm, 4, 1, 1, false, false};
    case XenosTextureFormat::kDXT1:
    case XenosTextureFormat::kDXT1As16_16_16_16:
      return {"kDXT1", kVkBc1RgbaUnorm, kVkR8G8B8A8Unorm, 8, 4, 4, true, false};
    case XenosTextureFormat::kDXT2_3:
    case XenosTextureFormat::kDXT2_3As16_16_16_16:
      return {"kDXT2_3", kVkBc2Unorm, kVkR8G8B8A8Unorm, 16, 4, 4, true, false};
    case XenosTextureFormat::kDXT4_5:
    case XenosTextureFormat::kDXT4_5As16_16_16_16:
      return {"kDXT4_5", kVkBc3Unorm, kVkR8G8B8A8Unorm, 16, 4, 4, true, false};
    case XenosTextureFormat::kDXN:
      return {"kDXN", kVkBc5Unorm, kVkR8G8B8A8Unorm, 16, 4, 4, true, false};
    case XenosTextureFormat::k24_8:
    case XenosTextureFormat::k24_8Float:
      return {"k24_8", kVkD24UnormS8Uint, kVkD24UnormS8Uint, 4, 1, 1, false, true};
    case XenosTextureFormat::k16:
      return {"k16", kVkR16Unorm, kVkR16Unorm, 2, 1, 1, false, false};
    case XenosTextureFormat::k16_16:
      return {"k16_16", kVkR16G16Unorm, kVkR16G16Unorm, 4, 1, 1, false, false};
    case XenosTextureFormat::k16_16_16_16:
      return {"k16_16_16_16", kVkR16G16B16A16Unorm, kVkR16G16B16A16Unorm, 8, 1, 1, false, false};
    case XenosTextureFormat::k16Float:
      return {"k16Float", kVkR16Sfloat, kVkR16Sfloat, 2, 1, 1, false, false};
    case XenosTextureFormat::k16_16Float:
      return {"k16_16Float", kVkR16G16Sfloat, kVkR16G16Sfloat, 4, 1, 1, false, false};
    case XenosTextureFormat::k16_16_16_16Float:
    case XenosTextureFormat::k16_16_16_16Edram:
      return {"k16_16_16_16Float", kVkR16G16B16A16Sfloat, kVkR16G16B16A16Sfloat, 8, 1, 1, false,
              false};
    case XenosTextureFormat::k32Float:
      return {"k32Float", kVkR32Sfloat, kVkR32Sfloat, 4, 1, 1, false, false};
    case XenosTextureFormat::k32_32Float:
      return {"k32_32Float", kVkR32G32Sfloat, kVkR32G32Sfloat, 8, 1, 1, false, false};
    case XenosTextureFormat::k32_32_32_32Float:
      return {"k32_32_32_32Float", kVkR32G32B32A32Sfloat, kVkR32G32B32A32Sfloat, 16, 1, 1, false,
              false};
    default:
      return {"unknown", kVkR8G8B8A8Unorm, kVkR8G8B8A8Unorm, 4, 1, 1, false, false};
  }
}

uint32_t ChooseUniversalVkFormat(XenosTextureFormat fmt, bool has_bc_compression) {
  const TextureFormatInfo info = GetTextureFormatInfo(fmt);
  if (info.is_compressed && !has_bc_compression) {
    return info.fallback_vk_format;
  }
  return info.vk_format;
}

void ApplyXenosEndianSwap(uint8_t* data, size_t byte_count, XenosEndian endian) {
  if (!data || endian == XenosEndian::kNone) return;
  switch (endian) {
    case XenosEndian::k8in16:
      for (size_t i = 0; i + 1 < byte_count; i += 2) {
        std::swap(data[i], data[i + 1]);
      }
      break;
    case XenosEndian::k8in32:
      for (size_t i = 0; i + 3 < byte_count; i += 4) {
        std::swap(data[i], data[i + 3]);
        std::swap(data[i + 1], data[i + 2]);
      }
      break;
    case XenosEndian::k16in32:
      for (size_t i = 0; i + 3 < byte_count; i += 4) {
        std::swap(data[i], data[i + 2]);
        std::swap(data[i + 1], data[i + 3]);
      }
      break;
    case XenosEndian::kNone:
      break;
  }
}

uint32_t Tiled2DBlockOffset(uint32_t bx, uint32_t by, uint32_t pitch_blocks,
                            uint32_t bytes_per_block) {
  // Standard Xenos 32x32 macro-tile addressing (matching Xbox 360 XGAddress2DTiledOffset).
  const uint32_t aligned_pitch = (pitch_blocks + 31u) & ~31u;
  uint32_t log_bpp = 0;
  uint32_t b = bytes_per_block;
  while (b > 1u) {
    b >>= 1;
    ++log_bpp;
  }
  const uint32_t macro = ((bx >> 5) + (by >> 5) * (aligned_pitch >> 5)) << (log_bpp + 7);
  const uint32_t micro = (((bx & 7u) + ((by & 6u) << 2)) << log_bpp);
  const uint32_t offset = macro + ((micro & ~15u) << 1) + (micro & 15u) + ((by & 8u) << (3 + log_bpp)) +
                          ((by & 1u) << 4);
  return (((offset & ~511u) << 3) + ((offset & 448u) << 2) + (offset & 63u) +
          ((by & 16u) << 7) + (((((by & 8u) >> 2) + (bx >> 3)) & 3u) << 6));
}

void Untile2DLevel(const uint8_t* src, uint8_t* dst, uint32_t width_px, uint32_t height_px,
                   const TextureFormatInfo& info, XenosEndian endian) {
  if (!src || !dst || width_px == 0 || height_px == 0) return;
  const uint32_t blocks_x = (width_px + info.block_width - 1u) / info.block_width;
  const uint32_t blocks_y = (height_px + info.block_height - 1u) / info.block_height;
  const uint32_t pitch_blocks = (blocks_x + 31u) & ~31u;
  const uint32_t bpb = info.bytes_per_block;

  for (uint32_t by = 0; by < blocks_y; ++by) {
    for (uint32_t bx = 0; bx < blocks_x; ++bx) {
      const uint32_t src_off = Tiled2DBlockOffset(bx, by, pitch_blocks, bpb);
      const uint32_t dst_off = (by * blocks_x + bx) * bpb;
      std::memcpy(dst + dst_off, src + src_off, bpb);
    }
  }
  ApplyXenosEndianSwap(dst, size_t(blocks_x) * size_t(blocks_y) * bpb, endian);
}

GrcTextureInfo DecodeGrcTextureXenonBe(const uint8_t* guest_mem, uint32_t mem_size,
                                       uint32_t grc_tex_va, uint32_t fetch_offset_in_d3d,
                                       bool has_bc_compression) {
  GrcTextureInfo out{};
  out.grc_tex_va = grc_tex_va;
  if (!guest_mem || grc_tex_va == 0u || uint64_t(grc_tex_va) + 32u > mem_size) {
    return out;
  }
  const uint8_t* gp = guest_mem + grc_tex_va + 28u;
  const uint32_t d3d_va = (uint32_t(gp[0]) << 24) | (uint32_t(gp[1]) << 16) |
                          (uint32_t(gp[2]) << 8) | uint32_t(gp[3]);
  out.d3d_tex_va = d3d_va;
  if (d3d_va == 0u || uint64_t(d3d_va) + fetch_offset_in_d3d + 24u > mem_size) {
    return out;
  }
  out.fetch = DecodeTextureFetchBe(guest_mem, mem_size, d3d_va + fetch_offset_in_d3d);
  out.format_info = GetTextureFormatInfo(out.fetch.format);
  out.needs_bc_fallback = out.format_info.is_compressed && !has_bc_compression;
  out.valid = (out.fetch.width > 0u && out.fetch.height > 0u);
  return out;
}

std::string FormatTextureLogLine(const GrcTextureInfo& info) {
  char buf[256]{};
  std::snprintf(
      buf, sizeof(buf),
      "[TEX] grc=%08X d3d=%08X base=%08X fmt=%s %ux%ux%u pitch=%u mips=%u..%u "
      "tiled=%d bc_fallback=%d valid=%d",
      info.grc_tex_va, info.d3d_tex_va, info.fetch.base_addr,
      info.format_info.name ? info.format_info.name : "unknown",
      info.fetch.width, info.fetch.height, info.fetch.depth, info.fetch.pitch,
      info.fetch.min_mip, info.fetch.max_mip,
      info.fetch.tiled ? 1 : 0, info.needs_bc_fallback ? 1 : 0, info.valid ? 1 : 0);
  return std::string(buf);
}

#ifdef D3D9_VK_HAS_VULKAN
VkSamplerAddressMode ToVkAddressMode(XenosClampMode mode) {
  switch (mode) {
    case XenosClampMode::kRepeat:
      return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case XenosClampMode::kMirroredRepeat:
      return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case XenosClampMode::kClampToEdge:
    case XenosClampMode::kClampToHalfway:
    case XenosClampMode::kMirrorOnceToEdge:
    case XenosClampMode::kMirrorOnceToHalfway:
      return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case XenosClampMode::kClampToBorder:
    case XenosClampMode::kMirrorOnceToBorder:
      return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  }
  return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

VkFilter ToVkFilter(XenosFilterMode mode) {
  return (mode == XenosFilterMode::kPoint) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerMipmapMode ToVkMipmapMode(XenosFilterMode mode) {
  return (mode == XenosFilterMode::kPoint) ? VK_SAMPLER_MIPMAP_MODE_NEAREST
                                           : VK_SAMPLER_MIPMAP_MODE_LINEAR;
}
#endif

}  // namespace mcla::d3d9_vk
