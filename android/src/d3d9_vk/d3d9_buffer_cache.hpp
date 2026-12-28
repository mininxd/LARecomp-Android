#pragma once
// Host vertex/index stream translator & content-hash buffer cache with ARM64 NEON byte-swap.
// Converts Xbox 360 big-endian 16/32-bit index buffers and vertex streams once and keeps
// static meshes hot across frames without per-draw CPU swapping.

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "d3d9_types.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_resources.hpp"

namespace mcla::d3d9_vk {

// ARM64 NEON-accelerated (with portable C++ fallback) big-endian <-> little-endian bulk swaps.
void ByteSwap16Buffer(const uint8_t* src, uint8_t* dst, size_t byte_count);
void ByteSwap32Buffer(const uint8_t* src, uint8_t* dst, size_t byte_count);

// XenosRecomp-style flat 32-bit NEON vertex swap (avoids per-element CPU branching).
// Caller passes ComputeSwappedTexcoordMask(decl) into the vertex shader so 16-bit TEXCOORD
// elements are re-swizzled (.yxwz) on the GPU in zero extra cycles.
void TranslateVertexBufferFlat32(const uint8_t* src, uint8_t* dst, size_t byte_count);
uint32_t ComputeSwappedTexcoordMask(const DecodedVertexDecl& decl);

// Translates a vertex stream according to DecodedVertexDecl (swaps BE16/BE32 fields, keeps D3DCOLOR).
void TranslateVertexStreamBe(const uint8_t* src, uint8_t* dst, uint32_t vertex_count,
                             uint32_t stride, const DecodedVertexDecl& decl, uint32_t stream_idx);

struct CachedBufferEntry {
  uint64_t content_hash = 0;
  uint32_t byte_size = 0;
  uint32_t last_frame_used = 0;
  std::vector<uint8_t> translated_bytes;  // Host-side translated copy (or staging source)
};

struct BufferCacheStats {
  uint64_t hits = 0;
  uint64_t misses = 0;
  uint64_t bytes_translated = 0;
  uint64_t bytes_saved = 0;
  uint32_t cached_entries = 0;
};

class BufferContentCache {
 public:
  // Translates and caches a big-endian index buffer (stride = 2 or 4).
  const CachedBufferEntry* GetOrTranslateIndexBuffer(uint32_t guest_addr, const uint8_t* src,
                                                     uint32_t byte_size, uint32_t index_stride,
                                                     uint32_t frame_index);

  // Translates and caches a big-endian vertex stream.
  const CachedBufferEntry* GetOrTranslateVertexStream(uint32_t guest_addr, const uint8_t* src,
                                                      uint32_t vertex_count, uint32_t stride,
                                                      const DecodedVertexDecl& decl,
                                                      uint32_t stream_idx, uint32_t frame_index);

  void EvictOlderThan(uint32_t frame_index, uint32_t max_age_frames = 300);
  void Clear();
  const BufferCacheStats& stats() const { return stats_; }

 private:
  std::unordered_map<uint64_t, CachedBufferEntry> entries_;
  BufferCacheStats stats_{};
};

// Dynamic bump-allocating VB/IB ring arena for BeginVerticesQuad, UP draws, and particles.
struct DynamicArenaAllocation {
  uint32_t offset = 0;
  uint32_t size = 0;
  uint8_t* ptr = nullptr;
  bool wrapped = false;
  bool valid() const { return ptr != nullptr; }
};

struct DynamicArenaStats {
  uint32_t capacity_bytes = 0;
  uint32_t used_bytes = 0;
  uint32_t peak_bytes = 0;
  uint64_t total_allocated_bytes = 0;
  uint64_t alloc_count = 0;
  uint64_t wrap_count = 0;
};

class DynamicBufferArena {
 public:
  explicit DynamicBufferArena(uint32_t capacity_bytes = 4u * 1024u * 1024u);

  DynamicArenaAllocation Allocate(uint32_t byte_size, uint32_t alignment = 16u);
  void ResetFrame();
  const DynamicArenaStats& stats() const { return stats_; }

 private:
  std::vector<uint8_t> storage_;
  uint32_t head_ = 0;
  DynamicArenaStats stats_{};
};

}  // namespace mcla::d3d9_vk
