#include "d3d9_vk_backend.hpp"

#include <algorithm>
#include <cstring>

namespace mcla::d3d9_vk {

#ifdef D3D9_VK_HAS_VULKAN
VkBackend::VkBackend(VkResourceProvider provider, const VkDispatch* dispatch)
    : provider_(std::move(provider)), dispatch_(dispatch) {}

ReplaySummary VkBackend::Replay(VkCommandBuffer cmd, const D3D9CmdQueue& queue) {
  ReplaySummary summary;
  if (!dispatch_ || !dispatch_->cmd_begin_render_pass || !dispatch_->cmd_end_render_pass ||
      !dispatch_->cmd_bind_pipeline || !dispatch_->cmd_set_viewport ||
      !dispatch_->cmd_set_scissor || !dispatch_->cmd_bind_vertex_buffers ||
      !dispatch_->cmd_bind_index_buffer || !dispatch_->cmd_clear_attachments ||
      !dispatch_->cmd_draw || !dispatch_->cmd_draw_indexed) {
    return summary;
  }
  bool in_pass = false;
  VkExtent2D active_extent{1280, 720};

  for (const DrawCmd& c : queue.commands()) {
    switch (c.type) {
      case CmdType::kBeginPass: {
        VkRenderPass rp = provider_.get_render_pass
                              ? provider_.get_render_pass(c.color0, c.depth, c.load_op_dont_care)
                              : VK_NULL_HANDLE;
        VkFramebuffer fb = (rp && provider_.get_framebuffer)
                               ? provider_.get_framebuffer(c.color0, c.depth, rp)
                               : VK_NULL_HANDLE;
        if (!rp || !fb) break;
        active_extent.width = std::max(1u, c.color0.valid() ? c.color0.width : c.depth.width);
        active_extent.height = std::max(1u, c.color0.valid() ? c.color0.height : c.depth.height);

        VkRenderPassBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        bi.renderPass = rp;
        bi.framebuffer = fb;
        bi.renderArea.offset = {0, 0};
        bi.renderArea.extent = active_extent;
        dispatch_->cmd_begin_render_pass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        in_pass = true;
        ++summary.render_passes;
        if (c.load_op_dont_care) ++summary.dont_care_passes;
        break;
      }
      case CmdType::kEndPass:
        if (in_pass) {
          dispatch_->cmd_end_render_pass(cmd);
          in_pass = false;
        }
        break;
      case CmdType::kBindPipeline: {
        if (!in_pass || !provider_.get_pipeline) break;
        VkPipeline pipe = provider_.get_pipeline(c.pipeline, static_cast<D3D9PrimitiveType>(c.u0));
        if (pipe != VK_NULL_HANDLE) {
          dispatch_->cmd_bind_pipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
          ++summary.pipelines_bound;
        }
        break;
      }
      case CmdType::kSetViewport: {
        if (!in_pass) break;
        VkViewport vp{};
        vp.x = c.viewport.x;
        vp.y = c.viewport.y;
        vp.width = c.viewport.width;
        vp.height = c.viewport.height;
        vp.minDepth = c.viewport.min_z;
        vp.maxDepth = c.viewport.max_z;
        dispatch_->cmd_set_viewport(cmd, 0, 1, &vp);
        break;
      }
      case CmdType::kSetScissor: {
        if (!in_pass) break;
        VkRect2D sc{};
        sc.offset.x = std::max<int32_t>(0, c.scissor.x);
        sc.offset.y = std::max<int32_t>(0, c.scissor.y);
        sc.extent.width = c.scissor.width ? c.scissor.width : active_extent.width;
        sc.extent.height = c.scissor.height ? c.scissor.height : active_extent.height;
        dispatch_->cmd_set_scissor(cmd, 0, 1, &sc);
        break;
      }
      case CmdType::kBindIndexBuffer: {
        if (!in_pass || !provider_.resolve_index_buffer) break;
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceSize off = 0;
        VkIndexType idx_type = VK_INDEX_TYPE_UINT16;
        if (provider_.resolve_index_buffer(c.u0, c.u1, buf, off, idx_type) && buf) {
          dispatch_->cmd_bind_index_buffer(cmd, buf, off, idx_type);
          ++summary.index_buffers_bound;
        }
        break;
      }
      case CmdType::kClear: {
        if (!in_pass) break;
        VkClearAttachment atts[2]{};
        uint32_t count = 0;
        if (c.clear.flags & 1u) {
          atts[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
          atts[count].colorAttachment = 0;
          std::memcpy(atts[count].clearValue.color.float32, c.clear.rgba, sizeof(float) * 4);
          ++count;
        }
        if (c.clear.flags & 6u) {
          atts[count].aspectMask = ((c.clear.flags & 2u) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
                                   ((c.clear.flags & 4u) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
          atts[count].clearValue.depthStencil.depth = c.clear.depth;
          atts[count].clearValue.depthStencil.stencil = c.clear.stencil;
          ++count;
        }
        if (count) {
          VkClearRect rect{};
          rect.rect.offset = {std::max<int32_t>(0, c.clear.rect.x),
                              std::max<int32_t>(0, c.clear.rect.y)};
          rect.rect.extent = {c.clear.rect.width ? c.clear.rect.width : active_extent.width,
                              c.clear.rect.height ? c.clear.rect.height : active_extent.height};
          rect.baseArrayLayer = 0;
          rect.layerCount = 1;
          dispatch_->cmd_clear_attachments(cmd, count, atts, 1, &rect);
          ++summary.clears;
        }
        break;
      }
      case CmdType::kDraw:
        if (in_pass) {
          dispatch_->cmd_draw(cmd, c.u1, 1, c.u0, 0);
          ++summary.draws;
        }
        break;
      case CmdType::kDrawIndexed:
        if (in_pass) {
          dispatch_->cmd_draw_indexed(cmd, c.u1, 1, c.u0, c.i0, 0);
          ++summary.draws;
        }
        break;
      case CmdType::kResolve:
        if (provider_.record_resolve) {
          provider_.record_resolve(cmd, c.u0);
        }
        ++summary.resolves;
        break;
      case CmdType::kPresent:
        if (provider_.on_present) {
          provider_.on_present(cmd);
        }
        ++summary.presents;
        break;
      case CmdType::kBindVertexBuffer: {
        if (!in_pass || !provider_.resolve_vertex_buffer) break;
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceSize off = 0;
        if (provider_.resolve_vertex_buffer(c.u0, c.u1, c.u2, buf, off) && buf) {
          const uint32_t slot = static_cast<uint32_t>(c.i0);
          dispatch_->cmd_bind_vertex_buffers(cmd, slot, 1, &buf, &off);
          ++summary.vertex_buffers_bound;
        }
        break;
      }
    }
  }
  if (in_pass) {
    dispatch_->cmd_end_render_pass(cmd);
  }
  return summary;
}
#else
ReplaySummary VkBackend::ReplayDryRun(const D3D9CmdQueue& queue) const {
  ReplaySummary summary;
  for (const DrawCmd& c : queue.commands()) {
    switch (c.type) {
      case CmdType::kBeginPass:
        ++summary.render_passes;
        if (c.load_op_dont_care) ++summary.dont_care_passes;
        break;
      case CmdType::kBindPipeline:
        ++summary.pipelines_bound;
        break;
      case CmdType::kBindVertexBuffer:
        ++summary.vertex_buffers_bound;
        break;
      case CmdType::kBindIndexBuffer:
        ++summary.index_buffers_bound;
        break;
      case CmdType::kDraw:
      case CmdType::kDrawIndexed:
        ++summary.draws;
        break;
      case CmdType::kClear:
        ++summary.clears;
        break;
      case CmdType::kResolve:
        ++summary.resolves;
        break;
      case CmdType::kPresent:
        ++summary.presents;
        break;
      default:
        break;
    }
  }
  return summary;
}
#endif

}  // namespace mcla::d3d9_vk
