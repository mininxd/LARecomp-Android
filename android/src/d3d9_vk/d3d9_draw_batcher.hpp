#pragma once
// Contiguous draw-call batcher for D3D9CmdQueue.
// Directly targets MCLA's 236,060 unbatched 4-vertex UI quads/5s (vs=88F617431F7D9C9B)
// and repeated city draws sharing identical pipeline/RT/vertex/index state.

#include <cstdint>
#include <vector>

#include "d3d9_cmd_queue.hpp"

namespace mcla::d3d9_vk {

struct DrawBatchStats {
  uint64_t input_draws = 0;
  uint64_t output_draws = 0;
  uint64_t merged_draws = 0;
  uint64_t input_cmds = 0;
  uint64_t output_cmds = 0;
};

class DrawBatcher {
 public:
  // Produces a compacted command stream merging adjacent contiguous kDraw / kDrawIndexed calls
  // sharing the exact same pipeline, viewport, scissor, vertex streams, and index buffer.
  // Only merges non-interleaved triangle-list / point-list / line-list draws (safe for all GPUs).
  std::vector<DrawCmd> Batch(const std::vector<DrawCmd>& input);

  const DrawBatchStats& stats() const { return stats_; }

 private:
  DrawBatchStats stats_{};
};

}  // namespace mcla::d3d9_vk
