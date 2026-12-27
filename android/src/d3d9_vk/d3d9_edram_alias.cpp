#include "d3d9_edram_alias.hpp"

#include <algorithm>

namespace mcla::d3d9_vk {

uint32_t EdramAliasTracker::ComputeTileCount(uint32_t width, uint32_t height, uint32_t format,
                                             uint32_t msaa_samples) {
  const uint32_t samples = std::max(1u, msaa_samples);
  // 64bpp formats (HDR 7e3 / FP16x4 = fmt 3) consume 2x EDRAM tiles per pixel.
  const uint32_t bpp_mul = (format == 3u) ? 2u : 1u;
  const uint32_t tiles_x = (std::max(1u, width) + 79u) / 80u;
  const uint32_t tiles_y = (std::max(1u, height) + 15u) / 16u;
  return tiles_x * tiles_y * bpp_mul * samples;
}

void EdramAliasTracker::RecordSurfaceWrite(const EdramSurfaceRegion& region, uint64_t frame_index) {
  for (auto it = surfaces_.begin(); it != surfaces_.end();) {
    if (it->edram_base_tile == region.edram_base_tile &&
        it->tile_count == region.tile_count &&
        it->width == region.width && it->height == region.height &&
        it->format == region.format && it->is_depth == region.is_depth) {
      it->last_written_frame = frame_index;
      if (region.guest_resolve_addr != 0) {
        it->guest_resolve_addr = region.guest_resolve_addr;
      }
      ++stats_.exact_hits;
      return;
    }
    if (it->Overlaps(region)) {
      it = surfaces_.erase(it);
      ++stats_.alias_invalidations;
    } else {
      ++it;
    }
  }
  EdramSurfaceRegion copy = region;
  copy.last_written_frame = frame_index;
  surfaces_.push_back(copy);
  stats_.active_surfaces = static_cast<uint32_t>(surfaces_.size());
}

bool EdramAliasTracker::BindResolveDestination(uint32_t edram_base_tile, uint32_t guest_dest_addr) {
  if (guest_dest_addr == 0) return false;
  for (auto& s : surfaces_) {
    if (s.edram_base_tile == edram_base_tile) {
      s.guest_resolve_addr = guest_dest_addr;
      ++stats_.resolve_bindings;
      return true;
    }
  }
  return false;
}

const EdramSurfaceRegion* EdramAliasTracker::FindByResolveAddr(uint32_t guest_addr) const {
  if (guest_addr == 0) return nullptr;
  const EdramSurfaceRegion* best = nullptr;
  for (const auto& s : surfaces_) {
    if (s.guest_resolve_addr == guest_addr) {
      if (!best || s.last_written_frame >= best->last_written_frame) {
        best = &s;
      }
    }
  }
  return best;
}

bool EdramAliasTracker::HasOverlap(uint32_t edram_base_tile, uint32_t tile_count) const {
  EdramSurfaceRegion probe{};
  probe.edram_base_tile = edram_base_tile;
  probe.tile_count = tile_count;
  for (const auto& s : surfaces_) {
    if (s.Overlaps(probe)) return true;
  }
  return false;
}

void EdramAliasTracker::Clear() {
  surfaces_.clear();
  stats_.active_surfaces = 0;
}

}  // namespace mcla::d3d9_vk
