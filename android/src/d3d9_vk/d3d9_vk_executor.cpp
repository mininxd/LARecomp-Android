#include "d3d9_vk_executor.hpp"

#include <unordered_set>

namespace mcla::d3d9_vk {

FrameExecutionPlan BuildFrameExecutionPlan(const D3D9CmdQueue& queue) {
  FrameExecutionPlan plan{};
  FrameGraphCompiler fg;
  fg.Compile(queue);
  plan.fg_stats = fg.stats();

  const auto& elided_res = fg.elided_resolve_indices();
  std::unordered_set<uint32_t> skip_indices(elided_res.begin(), elided_res.end());

  const auto& raw = queue.commands();
  std::vector<DrawCmd> filtered;
  filtered.reserve(raw.size());
  for (uint32_t i = 0; i < static_cast<uint32_t>(raw.size()); ++i) {
    if (skip_indices.count(i) != 0) continue;
    filtered.push_back(raw[i]);
  }

  DrawBatcher batcher;
  plan.batched_cmds = batcher.Batch(filtered);
  plan.batch_stats = batcher.stats();
  return plan;
}

ExecutionStats VkReplayRecorder::RecordPlanDryRun(const FrameExecutionPlan& plan) const {
  ExecutionStats stats{};
  stats.original_draws = plan.batch_stats.input_draws;
  stats.batched_draws = plan.batch_stats.output_draws;
  stats.merged_draws = plan.batch_stats.merged_draws;
  stats.original_passes = plan.fg_stats.original_passes;
  stats.active_passes = plan.fg_stats.active_passes;
  stats.elided_passes = plan.fg_stats.elided_passes;
  stats.elided_resolves = plan.fg_stats.elided_resolves;
  stats.transient_depth_passes = plan.fg_stats.transient_depth_passes;
  stats.dont_care_passes = plan.fg_stats.dont_care_load_passes;
  for (const DrawCmd& c : plan.batched_cmds) {
    switch (c.type) {
      case CmdType::kBindPipeline:
        ++stats.pipelines_bound;
        break;
      case CmdType::kDraw:
      case CmdType::kDrawIndexed:
        ++stats.replayed_draws;
        stats.replayed_verts += c.u1;
        stats.replayed_tris += c.u1 / 3u;
        break;
      default:
        break;
    }
  }
  return stats;
}

#ifdef D3D9_VK_HAS_VULKAN

VkFrameExecutor::VkFrameExecutor(const VkDispatch* dispatch, VkRenderPassCache* rp_cache,
                                 VkFramebufferCache* fb_cache, VkImagePool* image_pool)
    : dispatch_(dispatch), rp_cache_(rp_cache), fb_cache_(fb_cache), image_pool_(image_pool) {}

ExecutionStats VkFrameExecutor::ExecuteFrame(VkCommandBuffer cmd, const D3D9CmdQueue& queue,
                                             const VkResourceProvider& extra_provider) {
  ExecutionStats stats{};
  if (!cmd || !dispatch_ || !rp_cache_ || !fb_cache_ || !image_pool_) return stats;

  const FrameExecutionPlan plan = BuildFrameExecutionPlan(queue);
  stats.original_draws = plan.batch_stats.input_draws;
  stats.batched_draws = plan.batch_stats.output_draws;
  stats.merged_draws = plan.batch_stats.merged_draws;
  stats.original_passes = plan.fg_stats.original_passes;
  stats.active_passes = plan.fg_stats.active_passes;
  stats.elided_passes = plan.fg_stats.elided_passes;
  stats.elided_resolves = plan.fg_stats.elided_resolves;
  stats.transient_depth_passes = plan.fg_stats.transient_depth_passes;
  stats.dont_care_passes = plan.fg_stats.dont_care_load_passes;

  D3D9CmdQueue replay_q;
  replay_q.state() = queue.state();
  (void)extra_provider;

  bool in_pass = false;
  VkExtent2D extent{1280, 720};
  for (const DrawCmd& c : plan.batched_cmds) {
    switch (c.type) {
      case CmdType::kBeginPass: {
        RenderPassKey rk{};
        rk.color0_vk_format = c.color0.valid() ? MapRenderTargetVkFormat(c.color0.format) : 0u;
        rk.depth_vk_format = c.depth.valid() ? MapDepthTargetVkFormat(c.depth.format) : 0u;
        rk.msaa_samples = c.color0.valid() ? c.color0.msaa_samples : 1u;
        rk.load_op_dont_care = c.load_op_dont_care;
        rk.transient_depth_discard = true;

        VkRenderPass rp = rp_cache_->GetOrCreate(rk);
        PooledImage* cimg =
            c.color0.valid() ? image_pool_->GetOrCreateRenderTarget(c.color0, false) : nullptr;
        PooledImage* dimg =
            c.depth.valid() ? image_pool_->GetOrCreateRenderTarget(c.depth, true) : nullptr;
        if (cimg) {
          RecordImageLayoutBarrier(*dispatch_, cmd, *cimg,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        if (dimg) {
          RecordImageLayoutBarrier(*dispatch_, cmd, *dimg,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        }
        extent.width = std::max(1u, c.color0.valid() ? c.color0.width : c.depth.width);
        extent.height = std::max(1u, c.color0.valid() ? c.color0.height : c.depth.height);
        VkFramebuffer fb =
            fb_cache_->GetOrCreate(rp, cimg ? cimg->view : VK_NULL_HANDLE,
                                   dimg ? dimg->view : VK_NULL_HANDLE, extent.width, extent.height);
        if (rp && fb && dispatch_->cmd_begin_render_pass) {
          VkRenderPassBeginInfo bi{};
          bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
          bi.renderPass = rp;
          bi.framebuffer = fb;
          bi.renderArea.extent = extent;
          dispatch_->cmd_begin_render_pass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
          in_pass = true;
        }
        break;
      }
      case CmdType::kEndPass:
        if (in_pass && dispatch_->cmd_end_render_pass) {
          dispatch_->cmd_end_render_pass(cmd);
          in_pass = false;
        }
        break;
      case CmdType::kBindPipeline:
        if (in_pass && extra_provider.get_pipeline && dispatch_->cmd_bind_pipeline) {
          VkPipeline p =
              extra_provider.get_pipeline(c.pipeline, static_cast<D3D9PrimitiveType>(c.u0));
          if (p) dispatch_->cmd_bind_pipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        }
        break;
      case CmdType::kSetViewport:
        if (in_pass && dispatch_->cmd_set_viewport) {
          VkViewport vp{c.viewport.x, c.viewport.y, c.viewport.width, c.viewport.height,
                        c.viewport.min_z, c.viewport.max_z};
          dispatch_->cmd_set_viewport(cmd, 0, 1, &vp);
        }
        break;
      case CmdType::kSetScissor:
        if (in_pass && dispatch_->cmd_set_scissor) {
          VkRect2D sc{{std::max(0, c.scissor.x), std::max(0, c.scissor.y)},
                      {c.scissor.width ? c.scissor.width : extent.width,
                       c.scissor.height ? c.scissor.height : extent.height}};
          dispatch_->cmd_set_scissor(cmd, 0, 1, &sc);
        }
        break;
      case CmdType::kDraw:
        if (in_pass && dispatch_->cmd_draw) {
          dispatch_->cmd_draw(cmd, c.u1, 1, c.u0, 0);
          ++stats.replayed_draws;
        }
        break;
      case CmdType::kDrawIndexed:
        if (in_pass && dispatch_->cmd_draw_indexed) {
          dispatch_->cmd_draw_indexed(cmd, c.u1, 1, c.u0, c.i0, 0);
          ++stats.replayed_draws;
        }
        break;
      case CmdType::kResolve:
        if (extra_provider.record_resolve) extra_provider.record_resolve(cmd, c.u0);
        break;
      case CmdType::kPresent:
        if (extra_provider.on_present) extra_provider.on_present(cmd);
        break;
      default:
        break;
    }
  }
  if (in_pass && dispatch_->cmd_end_render_pass) {
    dispatch_->cmd_end_render_pass(cmd);
  }
  return stats;
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
