#pragma once
// Universal Android TBDR Frame-Graph Pass Compiler for D3D9CmdQueue.
// Eliminates redundant EDRAM-style resolves, marks transient depth attachments with
// STORE_OP_DONT_CARE, detects pass merge opportunities, and tracks per-image layouts
// to skip duplicate VkImageMemoryBarrier emissions on Adreno, Mali, Xclipse, and PowerVR.

#include <cstdint>
#include <vector>

#include "d3d9_cmd_queue.hpp"

namespace mcla::d3d9_vk {

struct CompiledPass {
  uint32_t begin_cmd_index = 0;
  uint32_t end_cmd_index = 0;
  RenderTargetDesc color0{};
  RenderTargetDesc depth{};
  bool load_op_dont_care = false;
  bool depth_store_dont_care = false;
  bool elided = false;
  uint32_t draw_count = 0;
  uint32_t clear_count = 0;
};

struct FrameGraphStats {
  uint32_t original_passes = 0;
  uint32_t active_passes = 0;
  uint32_t elided_passes = 0;
  uint32_t elided_resolves = 0;
  uint32_t transient_depth_passes = 0;
  uint32_t dont_care_load_passes = 0;
  uint32_t barriers_needed = 0;
  uint32_t barriers_skipped = 0;
};

class FrameGraphCompiler {
 public:
  // Analyzes a recorded D3D9CmdQueue and builds an optimized TBDR execution plan.
  void Compile(const D3D9CmdQueue& queue);

  const std::vector<CompiledPass>& passes() const { return passes_; }
  const std::vector<uint32_t>& elided_resolve_indices() const { return elided_resolves_; }
  const FrameGraphStats& stats() const { return stats_; }

 private:
  std::vector<CompiledPass> passes_;
  std::vector<uint32_t> elided_resolves_;
  FrameGraphStats stats_{};
};

}  // namespace mcla::d3d9_vk
