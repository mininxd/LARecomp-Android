#pragma once
// TBDR optimization helpers (items #1, #2, #3):
//   1. TbdrCoveragePlanner: exact horizontal-band interval merger for LOAD_OP_DONT_CARE +
//      Vulkan spec 8.2 render-pass compatibility key normalizer.
//   2. HotPageDiffTracker: 4 KiB page content-hash diffing to skip redundant CPU->GPU shm uploads.
//   3. PipelineSeedRegistry: pre-seeded shader pairs observed in [PLACEHOLDER_SKIP] phone logs.

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mcla::d3d9_vk {

struct CoverageRect {
  int64_t x0 = 0;
  int64_t y0 = 0;
  int64_t x1 = 0;
  int64_t y1 = 0;
};

class TbdrCoveragePlanner {
 public:
  void Reset(uint32_t target_width, uint32_t target_height);
  void AddRect(const CoverageRect& rect);
  bool CoversFullTarget() const;

  // Masks out bit 26 (ReXGlue RenderPassKey::load_op_dont_care) per Vulkan spec 8.2 so
  // LOAD_OP_DONT_CARE and LOAD_OP_LOAD share pipelines without duplicate compilation.
  static uint32_t NormalizeRenderPassKey(uint32_t render_pass_key, uint32_t dont_care_bit = 1u << 26);

 private:
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  bool full_ = false;
  std::vector<std::pair<int64_t, int64_t>> full_width_spans_;
};

struct HotPageDiffStats {
  uint64_t pages_checked = 0;
  uint64_t pages_dirty = 0;
  uint64_t pages_skipped = 0;
  uint64_t bytes_uploaded = 0;
  uint64_t bytes_skipped = 0;
  uint32_t tracked_pages = 0;
};

class HotPageDiffTracker {
 public:
  static constexpr uint32_t kPageSize = 4096u;

  // Returns true if the page content changed since last upload (or is newly seen).
  bool MarkPageIfDirty(uint32_t page_index, const uint8_t* page_bytes, size_t byte_len);

  void Reset();
  const HotPageDiffStats& stats() const { return stats_; }

 private:
  std::unordered_map<uint32_t, uint64_t> page_hashes_;
  HotPageDiffStats stats_{};
};

struct PipelineSeedPair {
  uint64_t vs_hash = 0;
  uint64_t ps_hash = 0;
  const char* source_tag = "";
  uint32_t hits = 0;
};

class PipelineSeedRegistry {
 public:
  PipelineSeedRegistry();

  // Records a shader pair observed in [PLACEHOLDER_SKIP] or live draw streams.
  void RecordPair(uint64_t vs_hash, uint64_t ps_hash, const char* source_tag = "live");
  bool IsKnownPlaceholderPair(uint64_t vs_hash, uint64_t ps_hash) const;
  const std::vector<PipelineSeedPair>& pairs() const { return pairs_; }

 private:
  std::vector<PipelineSeedPair> pairs_;
};

}  // namespace mcla::d3d9_vk
