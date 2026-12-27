#pragma once
// Core Vulkan 1.1 backend for D3D9CmdQueue (universal Android TBDR compatible:
// works on Qualcomm Adreno, ARM Mali, Samsung Xclipse, and Imagination PowerVR
// without requiring VK_KHR_dynamic_rendering or vertexPipelineStoresAndAtomics).

#include <cstdint>
#include <functional>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_vk_dispatch.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

struct ReplaySummary {
  uint64_t render_passes = 0;
  uint64_t dont_care_passes = 0;
  uint64_t pipelines_bound = 0;
  uint64_t vertex_buffers_bound = 0;
  uint64_t index_buffers_bound = 0;
  uint64_t draws = 0;
  uint64_t clears = 0;
  uint64_t resolves = 0;
  uint64_t presents = 0;
};

#ifdef D3D9_VK_HAS_VULKAN
// Callback hooks connecting the pure D3D9 HLE layer to host Vulkan resource pools.
struct VkResourceProvider {
  std::function<VkRenderPass(const RenderTargetDesc&, const RenderTargetDesc&, bool load_dont_care)>
      get_render_pass;
  std::function<VkFramebuffer(const RenderTargetDesc&, const RenderTargetDesc&, VkRenderPass)>
      get_framebuffer;
  std::function<VkPipeline(const PipelineKey&, D3D9PrimitiveType)> get_pipeline;
  std::function<bool(uint32_t guest_addr, uint32_t stride, VkBuffer& buf, VkDeviceSize& off,
                     VkIndexType& type)>
      resolve_index_buffer;
  std::function<bool(uint32_t guest_addr, uint32_t offset, uint32_t stride, VkBuffer& buf,
                     VkDeviceSize& off)>
      resolve_vertex_buffer;
  std::function<void(VkCommandBuffer, uint32_t dest_guest_addr)> record_resolve;
  std::function<void(VkCommandBuffer)> on_present;
};

class VkBackend {
 public:
  VkBackend(VkResourceProvider provider, const VkDispatch* dispatch = nullptr);
  ReplaySummary Replay(VkCommandBuffer cmd, const D3D9CmdQueue& queue);

 private:
  VkResourceProvider provider_;
  const VkDispatch* dispatch_ = nullptr;
};
#else
// Host-side dry-run backend used for unit tests without the Android NDK Vulkan SDK.
class VkBackend {
 public:
  ReplaySummary ReplayDryRun(const D3D9CmdQueue& queue) const;
};
#endif

}  // namespace mcla::d3d9_vk
