#pragma once
// Xbox 360 mipmap chain, packed mip-tail layout, and 6-face cubemap calculator.
// Supports env-maps, reflections, and multi-mip texture streaming on universal Android Vulkan 1.1.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "d3d9_texture.hpp"

namespace mcla::d3d9_vk {

struct MipLevelLayout {
  uint32_t level = 0;
  uint32_t width = 1;
  uint32_t height = 1;
  uint32_t depth = 1;
  uint32_t blocks_x = 1;
  uint32_t blocks_y = 1;
  uint32_t byte_size = 0;
  size_t slice_offset = 0;
  bool in_packed_tail = false;
};

struct TextureLayoutPlan {
  XenosDimension dimension = XenosDimension::k2D;
  uint32_t layer_count = 1;  // 1 for 1D/2D/3D, 6 for Cubemap
  uint32_t mip_count = 1;
  uint32_t packed_tail_level = 0;
  size_t total_bytes = 0;
  std::vector<MipLevelLayout> mips;
};

// Computes Xbox 360 packed mip-tail starting level (when width or height <= 16).
uint32_t ComputePackedMipTailLevel(uint32_t width, uint32_t height);

// Computes complete mip-chain + layer layout for 1D/2D/3D/Cubemap textures.
TextureLayoutPlan BuildTextureLayoutPlan(const TextureFetchDesc& desc);

// Returns Vulkan VkImageViewType numeric enum (0=1D, 1=2D, 2=3D, 3=CUBE).
uint32_t MapXenosDimToVkViewType(XenosDimension dim);

}  // namespace mcla::d3d9_vk
