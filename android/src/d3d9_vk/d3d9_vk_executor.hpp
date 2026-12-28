#pragma once
// End-to-end live Vulkan 1.1 frame executor unifying:
//   DrawBatcher -> FrameGraphCompiler -> VkImagePool / VkRenderPassCache / VkFramebufferCache
//   -> VkDescriptorManager / VkUploadRing -> VkDispatch command recording.
// 100% VK_NO_PROTOTYPES (compatible with Mali, Adreno, Xclipse, PowerVR, and Turnip).

#include <cstdint>
#include <vector>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_descriptors.hpp"
#include "d3d9_draw_batcher.hpp"
#include "d3d9_frame_graph.hpp"
#include "d3d9_image_pool.hpp"
#include "d3d9_vk_backend.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_resources.hpp"

namespace mcla::d3d9_vk {

struct ExecutionStats {
  uint64_t original_draws = 0;
  uint64_t batched_draws = 0;
  uint64_t merged_draws = 0;
  uint32_t original_passes = 0;
  uint32_t active_passes = 0;
  uint32_t elided_passes = 0;
  uint32_t elided_resolves = 0;
  uint32_t transient_depth_passes = 0;
  uint32_t dont_care_passes = 0;
  uint64_t replayed_draws = 0;
  uint64_t replayed_verts = 0;
  uint64_t replayed_tris = 0;
  uint64_t pipelines_bound = 0;
};

// Host-portable secondary command-buffer replay harness (dry-run & live Vulkan stats).
class VkReplayRecorder {
 public:
  ExecutionStats RecordPlanDryRun(const FrameExecutionPlan& plan) const;
};

struct FrameExecutionPlan {
  std::vector<DrawCmd> batched_cmds;
  FrameGraphStats fg_stats{};
  DrawBatchStats batch_stats{};
};

// Pure host-portable frame compiler: batches contiguous draws, runs TBDR frame-graph analysis,
// and drops elided redundant resolves before touching Vulkan.
FrameExecutionPlan BuildFrameExecutionPlan(const D3D9CmdQueue& queue);

#ifdef D3D9_VK_HAS_VULKAN
class VkFrameExecutor {
 public:
  VkFrameExecutor(const VkDispatch* dispatch, VkRenderPassCache* rp_cache,
                  VkFramebufferCache* fb_cache, VkImagePool* image_pool);

  // Compiles & executes a D3D9CmdQueue directly onto a live VkCommandBuffer via VkDispatch.
  ExecutionStats ExecuteFrame(VkCommandBuffer cmd, const D3D9CmdQueue& queue,
                              const VkResourceProvider& extra_provider = {});

 private:
  const VkDispatch* dispatch_ = nullptr;
  VkRenderPassCache* rp_cache_ = nullptr;
  VkFramebufferCache* fb_cache_ = nullptr;
  VkImagePool* image_pool_ = nullptr;
};
#endif

}  // namespace mcla::d3d9_vk
