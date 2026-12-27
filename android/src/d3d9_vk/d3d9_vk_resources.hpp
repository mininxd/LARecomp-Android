#pragma once
// Core Vulkan 1.1 resource pools & D3D9->Vulkan state translators for universal Android.
// Supports Qualcomm Adreno, ARM Mali, Samsung Xclipse, and Imagination PowerVR using
// pure Vulkan 1.1 render passes (no VK_KHR_dynamic_rendering required).

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "d3d9_state.hpp"
#include "d3d9_types.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_dispatch.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

// Key for cached Vulkan 1.1 render passes optimized for TBDR GPUs.
struct RenderPassKey {
  uint32_t color0_vk_format = 0;  // 0 = no color attachment
  uint32_t depth_vk_format = 0;   // 0 = no depth attachment
  uint32_t msaa_samples = 1;
  bool load_op_dont_care = false;        // True when full-RT clear starts the pass
  bool transient_depth_discard = true;   // STORE_OP_DONT_CARE for depth on TBDR

  bool operator==(const RenderPassKey& o) const {
    return color0_vk_format == o.color0_vk_format &&
           depth_vk_format == o.depth_vk_format &&
           msaa_samples == o.msaa_samples &&
           load_op_dont_care == o.load_op_dont_care &&
           transient_depth_discard == o.transient_depth_discard;
  }
  uint64_t Hash() const;
};

struct RenderPassKeyHash {
  size_t operator()(const RenderPassKey& k) const { return static_cast<size_t>(k.Hash()); }
};

struct FramebufferKey {
  uint64_t render_pass_handle = 0;
  uint64_t color0_view_handle = 0;
  uint64_t depth_view_handle = 0;
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const FramebufferKey& o) const {
    return render_pass_handle == o.render_pass_handle &&
           color0_view_handle == o.color0_view_handle &&
           depth_view_handle == o.depth_view_handle &&
           width == o.width && height == o.height;
  }
  uint64_t Hash() const;
};

struct FramebufferKeyHash {
  size_t operator()(const FramebufferKey& k) const { return static_cast<size_t>(k.Hash()); }
};

// Pure host-portable linear ring allocator math (used both for Vulkan upload buffers
// and unit tests without a GPU).
class LinearRingAllocator {
 public:
  LinearRingAllocator(size_t capacity_bytes, uint32_t frame_slots = 3);

  struct Slice {
    size_t offset = 0;
    size_t size = 0;
    bool valid = false;
  };

  Slice Allocate(size_t size, size_t alignment = 16);
  void BeginFrame(uint32_t frame_index);
  size_t capacity() const { return capacity_; }
  size_t used_in_frame() const { return used_in_frame_; }
  size_t peak_used() const { return peak_used_; }
  uint32_t slot_count() const { return frame_slots_; }

 private:
  size_t capacity_ = 0;
  size_t slot_capacity_ = 0;
  uint32_t frame_slots_ = 3;
  uint32_t current_slot_ = 0;
  size_t cursor_ = 0;
  size_t used_in_frame_ = 0;
  size_t peak_used_ = 0;
};

// Maps Xbox 360 D3D9 / Xenos render-target surface formats to core VkFormat IDs.
uint32_t MapRenderTargetVkFormat(uint32_t d3d_rt_format);
uint32_t MapDepthTargetVkFormat(uint32_t d3d_depth_format);

#ifdef D3D9_VK_HAS_VULKAN
VkPrimitiveTopology MapD3D9Topology(D3D9PrimitiveType prim);
VkBlendFactor MapD3D9BlendFactor(uint32_t d3d_blend);
VkBlendOp MapD3D9BlendOp(uint32_t d3d_op);
VkCompareOp MapD3D9CompareOp(uint32_t d3d_cmp);
VkSampleCountFlagBits MapMsaaSamples(uint32_t samples);

// Vulkan 1.1 render-pass cache with TBDR load/store optimization.
class VkRenderPassCache {
 public:
  VkRenderPassCache(VkDevice device, const VkDispatch* dispatch);
  ~VkRenderPassCache();

  VkRenderPassCache(const VkRenderPassCache&) = delete;
  VkRenderPassCache& operator=(const VkRenderPassCache&) = delete;

  VkRenderPass GetOrCreate(const RenderPassKey& key);
  void Clear();
  size_t size() const { return cache_.size(); }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  std::unordered_map<RenderPassKey, VkRenderPass, RenderPassKeyHash> cache_;
};

// Vulkan 1.1 framebuffer cache keyed by (render_pass, views, dimensions).
class VkFramebufferCache {
 public:
  VkFramebufferCache(VkDevice device, const VkDispatch* dispatch);
  ~VkFramebufferCache();

  VkFramebufferCache(const VkFramebufferCache&) = delete;
  VkFramebufferCache& operator=(const VkFramebufferCache&) = delete;

  VkFramebuffer GetOrCreate(VkRenderPass rp, VkImageView color0, VkImageView depth,
                            uint32_t width, uint32_t height);
  void Clear();
  size_t size() const { return cache_.size(); }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  std::unordered_map<FramebufferKey, VkFramebuffer, FramebufferKeyHash> cache_;
};

// Pipeline creation helper translating D3D9State + VertexInputLayoutDesc -> VkPipeline.
struct GraphicsPipelineCreateParams {
  VkRenderPass render_pass = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkShaderModule vs_module = VK_NULL_HANDLE;
  VkShaderModule ps_module = VK_NULL_HANDLE;
  const char* vs_entry = "main";
  const char* ps_entry = "main";
  D3D9PrimitiveType primitive = D3D9PrimitiveType::kTriangleList;
  const D3D9State* state = nullptr;
  const VertexInputLayoutDesc* vertex_input = nullptr;
  bool has_spec_flags = false;
  uint32_t vs_spec_flags = 0;
  uint32_t ps_spec_flags = 0;
};

class VkPipelinePool {
 public:
  VkPipelinePool(VkDevice device, const VkDispatch* dispatch,
                 VkPipelineCache vk_cache = VK_NULL_HANDLE);
  ~VkPipelinePool();

  VkPipelinePool(const VkPipelinePool&) = delete;
  VkPipelinePool& operator=(const VkPipelinePool&) = delete;

  VkPipeline GetOrCreate(const PipelineKey& key, const GraphicsPipelineCreateParams& params);
  void Clear();
  size_t size() const { return pipelines_.size(); }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  VkPipelineCache vk_cache_ = VK_NULL_HANDLE;
  std::unordered_map<uint64_t, VkPipeline> pipelines_;
};

// Host-visible Vulkan upload ring buffer for per-frame vertex/index/uniform streaming.
class VkUploadRing {
 public:
  VkUploadRing(VkDevice device, VkPhysicalDevice phys_device, const VkDispatch* dispatch,
               size_t capacity_bytes, VkBufferUsageFlags usage, uint32_t frame_slots = 3);
  ~VkUploadRing();

  VkUploadRing(const VkUploadRing&) = delete;
  VkUploadRing& operator=(const VkUploadRing&) = delete;

  bool Init();
  void Destroy();
  void BeginFrame(uint32_t frame_index);

  struct Allocation {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void* mapped = nullptr;
    bool valid() const { return buffer != VK_NULL_HANDLE && mapped != nullptr; }
  };

  Allocation Allocate(size_t size, size_t alignment = 16);
  VkBuffer buffer() const { return buffer_; }
  bool ready() const { return mapped_ != nullptr; }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  VkBufferUsageFlags usage_ = 0;
  LinearRingAllocator allocator_;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  uint8_t* mapped_ = nullptr;
};
#endif

}  // namespace mcla::d3d9_vk
