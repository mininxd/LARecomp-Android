#include "d3d9_buffer_cache.hpp"

#include <cstring>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace mcla::d3d9_vk {

void ByteSwap16Buffer(const uint8_t* src, uint8_t* dst, size_t byte_count) {
  if (!src || !dst || byte_count < 2) return;
  size_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
  for (; i + 16 <= byte_count; i += 16) {
    uint8x16_t v = vld1q_u8(src + i);
    vst1q_u8(dst + i, vrev16q_u8(v));
  }
#endif
  for (; i + 1 < byte_count; i += 2) {
    const uint8_t a = src[i];
    const uint8_t b = src[i + 1];
    dst[i] = b;
    dst[i + 1] = a;
  }
  if (i < byte_count) dst[i] = src[i];
}

void ByteSwap32Buffer(const uint8_t* src, uint8_t* dst, size_t byte_count) {
  if (!src || !dst || byte_count < 4) return;
  size_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
  for (; i + 16 <= byte_count; i += 16) {
    uint8x16_t v = vld1q_u8(src + i);
    vst1q_u8(dst + i, vrev32q_u8(v));
  }
#endif
  for (; i + 3 < byte_count; i += 4) {
    const uint8_t b0 = src[i + 0];
    const uint8_t b1 = src[i + 1];
    const uint8_t b2 = src[i + 2];
    const uint8_t b3 = src[i + 3];
    dst[i + 0] = b3;
    dst[i + 1] = b2;
    dst[i + 2] = b1;
    dst[i + 3] = b0;
  }
  for (; i < byte_count; ++i) dst[i] = src[i];
}

void TranslateVertexBufferFlat32(const uint8_t* src, uint8_t* dst, size_t byte_count) {
  ByteSwap32Buffer(src, dst, byte_count);
}

uint32_t ComputeSwappedTexcoordMask(const DecodedVertexDecl& decl) {
  uint32_t mask = 0;
  for (const auto& el : decl.elements) {
    if (el.usage == DeclUsage::kTexCoord && el.needs_be_swap16 && el.usage_index < 32u) {
      mask |= (1u << el.usage_index);
    }
  }
  return mask;
}

void TranslateVertexStreamBe(const uint8_t* src, uint8_t* dst, uint32_t vertex_count,
                             uint32_t stride, const DecodedVertexDecl& decl, uint32_t stream_idx) {
  if (!src || !dst || vertex_count == 0 || stride == 0) return;
  const size_t total = size_t(vertex_count) * size_t(stride);
  if (src != dst) {
    std::memcpy(dst, src, total);
  }
  for (uint32_t v = 0; v < vertex_count; ++v) {
    const uint8_t* sv = src + size_t(v) * stride;
    uint8_t* dv = dst + size_t(v) * stride;
    for (const auto& el : decl.elements) {
      if (el.stream != stream_idx || el.byte_size == 0) continue;
      if (el.offset + el.byte_size > stride) continue;
      if (el.needs_be_swap32) {
        ByteSwap32Buffer(sv + el.offset, dv + el.offset, el.byte_size);
      } else if (el.needs_be_swap16) {
        ByteSwap16Buffer(sv + el.offset, dv + el.offset, el.byte_size);
      }
    }
  }
}

const CachedBufferEntry* BufferContentCache::GetOrTranslateIndexBuffer(
    uint32_t guest_addr, const uint8_t* src, uint32_t byte_size, uint32_t index_stride,
    uint32_t frame_index) {
  if (!src || byte_size == 0) return nullptr;
  const uint64_t content_hash = HashBytes64(src, byte_size);
  const uint64_t key = content_hash ^ (uint64_t(guest_addr) << 1) ^ uint64_t(index_stride);

  auto it = entries_.find(key);
  if (it != entries_.end() && it->second.byte_size == byte_size) {
    it->second.last_frame_used = frame_index;
    ++stats_.hits;
    stats_.bytes_saved += byte_size;
    return &it->second;
  }

  CachedBufferEntry entry{};
  entry.content_hash = content_hash;
  entry.byte_size = byte_size;
  entry.last_frame_used = frame_index;
  entry.translated_bytes.resize(byte_size);
  if (index_stride == 4) {
    ByteSwap32Buffer(src, entry.translated_bytes.data(), byte_size);
  } else {
    ByteSwap16Buffer(src, entry.translated_bytes.data(), byte_size);
  }
  ++stats_.misses;
  stats_.bytes_translated += byte_size;
  auto [ins, _] = entries_.insert_or_assign(key, std::move(entry));
  stats_.cached_entries = static_cast<uint32_t>(entries_.size());
  return &ins->second;
}

const CachedBufferEntry* BufferContentCache::GetOrTranslateVertexStream(
    uint32_t guest_addr, const uint8_t* src, uint32_t vertex_count, uint32_t stride,
    const DecodedVertexDecl& decl, uint32_t stream_idx, uint32_t frame_index) {
  if (!src || vertex_count == 0 || stride == 0) return nullptr;
  const uint32_t byte_size = vertex_count * stride;
  const uint64_t content_hash = HashBytes64(src, byte_size, decl.layout_hash);
  const uint64_t key = content_hash ^ (uint64_t(guest_addr) << 2) ^ uint64_t(stream_idx);

  auto it = entries_.find(key);
  if (it != entries_.end() && it->second.byte_size == byte_size) {
    it->second.last_frame_used = frame_index;
    ++stats_.hits;
    stats_.bytes_saved += byte_size;
    return &it->second;
  }

  CachedBufferEntry entry{};
  entry.content_hash = content_hash;
  entry.byte_size = byte_size;
  entry.last_frame_used = frame_index;
  entry.translated_bytes.resize(byte_size);
  TranslateVertexStreamBe(src, entry.translated_bytes.data(), vertex_count, stride, decl,
                          stream_idx);
  ++stats_.misses;
  stats_.bytes_translated += byte_size;
  auto [ins, _] = entries_.insert_or_assign(key, std::move(entry));
  stats_.cached_entries = static_cast<uint32_t>(entries_.size());
  return &ins->second;
}

void BufferContentCache::EvictOlderThan(uint32_t frame_index, uint32_t max_age_frames) {
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (frame_index > it->second.last_frame_used &&
        (frame_index - it->second.last_frame_used) > max_age_frames) {
      it = entries_.erase(it);
    } else {
      ++it;
    }
  }
  stats_.cached_entries = static_cast<uint32_t>(entries_.size());
}

void BufferContentCache::Clear() {
  entries_.clear();
  stats_.cached_entries = 0;
}

DynamicBufferArena::DynamicBufferArena(uint32_t capacity_bytes)
    : storage_(capacity_bytes ? capacity_bytes : 4096u, 0u) {
  stats_.capacity_bytes = static_cast<uint32_t>(storage_.size());
}

DynamicArenaAllocation DynamicBufferArena::Allocate(uint32_t byte_size, uint32_t alignment) {
  DynamicArenaAllocation out{};
  if (byte_size == 0u || byte_size > stats_.capacity_bytes) return out;
  const uint32_t align = alignment ? alignment : 1u;
  const uint32_t mask = align - 1u;
  uint32_t aligned = (head_ + mask) & ~mask;
  if (aligned + byte_size > stats_.capacity_bytes) {
    aligned = 0u;
    out.wrapped = true;
    ++stats_.wrap_count;
  }
  out.offset = aligned;
  out.size = byte_size;
  out.ptr = storage_.data() + aligned;
  head_ = aligned + byte_size;
  stats_.used_bytes = head_;
  if (head_ > stats_.peak_bytes) {
    stats_.peak_bytes = head_;
  }
  stats_.total_allocated_bytes += byte_size;
  ++stats_.alloc_count;
  return out;
}

void DynamicBufferArena::ResetFrame() {
  head_ = 0u;
  stats_.used_bytes = 0u;
}

}  // namespace mcla::d3d9_vk
