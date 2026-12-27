#pragma once
// Xbox 360 10 MiB EDRAM tile aliasing & resolve-target surface tracker.
// Maps Xenos (edram_base_tiles, pitch, msaa, format) + Resolve guest destination ranges
// to persistent host render-target ownership without emulating raw EDRAM RAM.

#include <cstdint>
#include <vector>

namespace mcla::d3d9_vk {

constexpr uint32_t kXenosEdramTileCount = 2048;  // 10 MiB / 5 KiB per tile (80x16 samples)

struct EdramSurfaceRegion {
  uint32_t edram_base_tile = 0;
  uint32_t tile_count = 0;
  uint32_t guest_resolve_addr = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t format = 0;
  uint32_t msaa_samples = 1;
  uint64_t last_written_frame = 0;
  bool is_depth = false;

  uint32_t end_tile() const { return edram_base_tile + tile_count; }
  bool Overlaps(const EdramSurfaceRegion& o) const {
    return edram_base_tile < o.end_tile() && o.edram_base_tile < end_tile();
  }
};

struct EdramAliasStats {
  uint32_t active_surfaces = 0;
  uint64_t exact_hits = 0;
  uint64_t alias_invalidations = 0;
  uint64_t resolve_bindings = 0;
};

class EdramAliasTracker {
 public:
  // Computes Xbox 360 EDRAM tile count required for a surface (80x16 pixels per tile at 32bpp).
  static uint32_t ComputeTileCount(uint32_t width, uint32_t height, uint32_t format,
                                   uint32_t msaa_samples);

  // Records a render/depth write into EDRAM tiles, invalidating any overlapping stale surfaces.
  void RecordSurfaceWrite(const EdramSurfaceRegion& region, uint64_t frame_index);

  // Associates a Resolve destination guest address with the active EDRAM region.
  bool BindResolveDestination(uint32_t edram_base_tile, uint32_t guest_dest_addr);

  // Looks up the most recently written surface owning a Resolve guest address.
  const EdramSurfaceRegion* FindByResolveAddr(uint32_t guest_addr) const;

  // Returns true if another surface currently overlaps [base, base+count).
  bool HasOverlap(uint32_t edram_base_tile, uint32_t tile_count) const;

  void Clear();
  const EdramAliasStats& stats() const { return stats_; }

 private:
  std::vector<EdramSurfaceRegion> surfaces_;
  EdramAliasStats stats_{};
};

}  // namespace mcla::d3d9_vk
