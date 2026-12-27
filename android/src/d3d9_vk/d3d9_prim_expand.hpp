#pragma once
// Portable zero-allocation-capable primitive topology expansion for Vulkan 1.1.
// Converts Xbox 360 D3D9 kQuadList, kTriangleFan, and kRectangleList into standard
// VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST index streams supported universally across Android GPUs.

#include <cstdint>
#include <vector>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

// Returns true when Vulkan 1.1 needs index expansion to triangle-list.
constexpr bool NeedsTriangleListExpansion(D3D9PrimitiveType prim) {
  return prim == D3D9PrimitiveType::kQuadList ||
         prim == D3D9PrimitiveType::kTriangleFan ||
         prim == D3D9PrimitiveType::kRectangleList;
}

// Expands non-indexed vertex indices [0..count) into 32-bit triangle-list indices.
uint32_t ExpandNonIndexedToTriangleList(D3D9PrimitiveType prim, uint32_t vertex_count,
                                        uint32_t base_vertex, std::vector<uint32_t>& out_indices);

// Expands an existing 16-bit index array into 32-bit triangle-list indices.
uint32_t ExpandIndices16ToTriangleList(D3D9PrimitiveType prim, const uint16_t* src_indices,
                                       uint32_t count, std::vector<uint32_t>& out_indices);

// Expands an existing 32-bit index array into 32-bit triangle-list indices.
uint32_t ExpandIndices32ToTriangleList(D3D9PrimitiveType prim, const uint32_t* src_indices,
                                       uint32_t count, std::vector<uint32_t>& out_indices);

// Computes the 4th corner of an Xbox 360 D3D9 rectangle-list primitive: v3 = v1 + v2 - v0.
void ComputeRectListFourthVertex(const float v0[4], const float v1[4], const float v2[4],
                                 float out_v3[4]);

}  // namespace mcla::d3d9_vk
