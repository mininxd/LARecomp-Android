#include "d3d9_mip_cube.hpp"

#include <algorithm>

namespace mcla::d3d9_vk {

uint32_t ComputePackedMipTailLevel(uint32_t width, uint32_t height) {
  uint32_t level = 0;
  uint32_t w = width;
  uint32_t h = height;
  while (w > 16u && h > 16u) {
    w = std::max(1u, w >> 1);
    h = std::max(1u, h >> 1);
    ++level;
  }
  return level;
}

TextureLayoutPlan BuildTextureLayoutPlan(const TextureFetchDesc& desc) {
  TextureLayoutPlan plan{};
  plan.dimension = desc.dimension;
  plan.layer_count = (desc.dimension == XenosDimension::kCube) ? 6u : 1u;

  const uint32_t base_w = std::max(1u, desc.width);
  const uint32_t base_h = std::max(1u, desc.height);
  const uint32_t base_d = (desc.dimension == XenosDimension::k3D) ? std::max(1u, desc.depth) : 1u;
  const uint32_t requested_mips =
      (desc.max_mip >= desc.min_mip) ? (desc.max_mip - desc.min_mip + 1u) : 1u;

  uint32_t max_possible = 1u;
  uint32_t max_dim = std::max({base_w, base_h, base_d});
  while (max_dim > 1u) {
    max_dim >>= 1;
    ++max_possible;
  }
  plan.mip_count = std::min(std::max(1u, requested_mips), max_possible);
  plan.packed_tail_level = desc.packed_mips ? ComputePackedMipTailLevel(base_w, base_h) : plan.mip_count;

  const TextureFormatInfo info = GetTextureFormatInfo(desc.format);
  size_t running_offset = 0;
  plan.mips.reserve(plan.mip_count);
  for (uint32_t lv = 0; lv < plan.mip_count; ++lv) {
    MipLevelLayout ml{};
    ml.level = lv;
    ml.width = std::max(1u, base_w >> lv);
    ml.height = std::max(1u, base_h >> lv);
    ml.depth = std::max(1u, base_d >> lv);
    ml.blocks_x = (ml.width + info.block_width - 1u) / info.block_width;
    ml.blocks_y = (ml.height + info.block_height - 1u) / info.block_height;
    ml.byte_size = ml.blocks_x * ml.blocks_y * ml.depth * info.bytes_per_block;
    ml.slice_offset = running_offset;
    ml.in_packed_tail = desc.packed_mips && (lv >= plan.packed_tail_level);
    running_offset += ml.byte_size;
    plan.mips.push_back(ml);
  }
  plan.total_bytes = running_offset * plan.layer_count;
  return plan;
}

uint32_t MapXenosDimToVkViewType(XenosDimension dim) {
  switch (dim) {
    case XenosDimension::k1D: return 0u;   // VK_IMAGE_VIEW_TYPE_1D
    case XenosDimension::k2D: return 1u;   // VK_IMAGE_VIEW_TYPE_2D
    case XenosDimension::k3D: return 2u;   // VK_IMAGE_VIEW_TYPE_3D
    case XenosDimension::kCube: return 3u; // VK_IMAGE_VIEW_TYPE_CUBE
  }
  return 1u;
}

}  // namespace mcla::d3d9_vk
