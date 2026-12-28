#include "d3d9_tbdr_opt.hpp"

#include <algorithm>

namespace mcla::d3d9_vk {

namespace {

uint64_t HashPageFnv1a(const uint8_t* data, size_t len) {
  uint64_t h = 14695981039346656037ULL;
  for (size_t i = 0; i < len; ++i) {
    h ^= static_cast<uint64_t>(data[i]);
    h *= 1099511628211ULL;
  }
  return h;
}

}  // namespace

void TbdrCoveragePlanner::Reset(uint32_t target_width, uint32_t target_height) {
  width_ = target_width;
  height_ = target_height;
  full_ = false;
  full_width_spans_.clear();
}

void TbdrCoveragePlanner::AddRect(const CoverageRect& rect) {
  if (full_ || width_ == 0u || height_ == 0u) return;
  if (rect.x0 <= 0 && rect.x1 >= static_cast<int64_t>(width_) && rect.y1 > rect.y0) {
    if (rect.y0 <= 0 && rect.y1 >= static_cast<int64_t>(height_)) {
      full_ = true;
      return;
    }
    const int64_t clamped_y0 = std::max<int64_t>(0, rect.y0);
    const int64_t clamped_y1 = std::min<int64_t>(static_cast<int64_t>(height_), rect.y1);
    if (clamped_y1 > clamped_y0) {
      full_width_spans_.emplace_back(clamped_y0, clamped_y1);
    }
  }
}

bool TbdrCoveragePlanner::CoversFullTarget() const {
  if (full_) return true;
  if (width_ == 0u || height_ == 0u || full_width_spans_.empty()) return false;
  std::vector<std::pair<int64_t, int64_t>> spans = full_width_spans_;
  std::sort(spans.begin(), spans.end());
  int64_t covered_y = 0;
  for (const auto& sp : spans) {
    if (sp.first > covered_y) break;
    if (sp.second > covered_y) covered_y = sp.second;
    if (covered_y >= static_cast<int64_t>(height_)) return true;
  }
  return false;
}

uint32_t TbdrCoveragePlanner::NormalizeRenderPassKey(uint32_t render_pass_key,
                                                     uint32_t dont_care_bit) {
  return render_pass_key & ~dont_care_bit;
}

bool HotPageDiffTracker::MarkPageIfDirty(uint32_t page_index, const uint8_t* page_bytes,
                                         size_t byte_len) {
  if (!page_bytes || byte_len == 0u) return false;
  ++stats_.pages_checked;
  const uint64_t h = HashPageFnv1a(page_bytes, byte_len);
  auto it = page_hashes_.find(page_index);
  if (it != page_hashes_.end() && it->second == h) {
    ++stats_.pages_skipped;
    stats_.bytes_skipped += byte_len;
    return false;
  }
  page_hashes_[page_index] = h;
  stats_.tracked_pages = static_cast<uint32_t>(page_hashes_.size());
  ++stats_.pages_dirty;
  stats_.bytes_uploaded += byte_len;
  return true;
}

void HotPageDiffTracker::Reset() {
  page_hashes_.clear();
  stats_ = {};
}

PipelineSeedRegistry::PipelineSeedRegistry() {
  // Exact [PLACEHOLDER_SKIP] pairs observed in /sdcard/mcla/diag_watchdog.txt (15:07 run).
  RecordPair(0x655715E3FCFA8DD8ULL, 0x318F3EE4E6A33CACULL, "diag_1507_placeholder_skip");
  RecordPair(0x9A20518C475B144BULL, 0xF10DE4E9F0432A69ULL, "diag_1507_placeholder_skip");
}

void PipelineSeedRegistry::RecordPair(uint64_t vs_hash, uint64_t ps_hash,
                                      const char* source_tag) {
  for (auto& p : pairs_) {
    if (p.vs_hash == vs_hash && p.ps_hash == ps_hash) {
      ++p.hits;
      return;
    }
  }
  pairs_.push_back(PipelineSeedPair{vs_hash, ps_hash, source_tag ? source_tag : "live", 1u});
}

bool PipelineSeedRegistry::IsKnownPlaceholderPair(uint64_t vs_hash, uint64_t ps_hash) const {
  for (const auto& p : pairs_) {
    if (p.vs_hash == vs_hash && p.ps_hash == ps_hash) return true;
  }
  return false;
}

}  // namespace mcla::d3d9_vk
