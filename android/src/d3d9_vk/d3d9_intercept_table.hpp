#pragma once
// Complete verified default.xex grcDevice / IDirect3DDevice9 interception descriptor table.
// Maps every verified guest address to its role, caller count, and shadow/active status.

#include <cstddef>
#include <cstdint>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

enum class InterceptRole : uint8_t {
  kSetVertexDecl,
  kDrawPrimitive,
  kDrawIndexedPrimitive,
  kSetViewport,
  kBeginTiledRendering,
  kEndSceneResolve,
  kFlushRing,
  kReleaseResource,
};

struct InterceptEntry {
  uint32_t guest_addr;
  uint32_t direct_target_addr;
  uint16_t caller_count;
  InterceptRole role;
  const char* name;
  bool verified_from_recomp_cpp;
};

// Returns the complete table of verified MCLA D3D9/grcDevice intercept points.
const InterceptEntry* GetInterceptTable(size_t& out_count);

// Finds an intercept descriptor by guest address (returns nullptr if unknown).
const InterceptEntry* FindInterceptByAddr(uint32_t guest_addr);

}  // namespace mcla::d3d9_vk
