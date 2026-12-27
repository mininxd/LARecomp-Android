#pragma once
// Core Vulkan 1.1 constant-buffer, sampler descriptor, and pipeline-layout manager.
// Avoids per-draw constant uploads via bank hashing + dynamic UBO offsets backed by VkUploadRing.
// Designed for universal Android (Adreno, Mali, Xclipse, PowerVR) — zero bindless requirements.

#include <array>
#include <cstddef>
#include <cstdint>

#include "d3d9_state.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_resources.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

// Fixed descriptor layout matching Xenos vertex/pixel constant banks + 16 texture slots.
namespace descriptor_bindings {
constexpr uint32_t kVsConstants = 0;   // VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
constexpr uint32_t kPsConstants = 1;   // VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
constexpr uint32_t kTextureBase = 2;   // bindings 2..17: VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
constexpr uint32_t kMaxSamplers = kMaxTextureSlots;
constexpr uint32_t kPushConstantBytes = 16;  // Per-draw metadata (base_vertex, flags, rt_scale)
}  // namespace descriptor_bindings

struct DrawPushConstants {
  uint32_t flags = 0;
  int32_t base_vertex = 0;
  float viewport_scale_x = 1.0f;
  float viewport_scale_y = 1.0f;
};
static_assert(sizeof(DrawPushConstants) == descriptor_bindings::kPushConstantBytes);

// Host-portable dirty tracker for Xenos VS/PS float4[256] constant banks.
// Reuses the last dynamic UBO slice when a bank hash has not changed.
struct ConstantBankCache {
  uint64_t last_vs_hash = 0;
  uint64_t last_ps_hash = 0;
  size_t last_vs_offset = 0;
  size_t last_ps_offset = 0;
  bool has_vs = false;
  bool has_ps = false;
  uint64_t vs_uploads = 0;
  uint64_t ps_uploads = 0;
  uint64_t vs_reused = 0;
  uint64_t ps_reused = 0;

  void ResetFrame();

  // Returns true if the bank must be uploaded into the ring buffer, updating cached hash/offset.
  bool NeedsVsUpload(const std::array<std::array<float, 4>, kMaxFloat4Constants>& bank,
                     uint64_t& out_hash) const;
  bool NeedsPsUpload(const std::array<std::array<float, 4>, kMaxFloat4Constants>& bank,
                     uint64_t& out_hash) const;
  void RecordVsUploaded(uint64_t hash, size_t offset);
  void RecordPsUploaded(uint64_t hash, size_t offset);
  void RecordVsReused();
  void RecordPsReused();
};

// Portable helper mirroring Vulkan's maxUniformBufferRange / minUniformBufferOffsetAlignment.
size_t AlignUniformOffset(size_t offset, size_t min_ubo_alignment);

// Portable stats for descriptor/constant activity.
struct DescriptorStats {
  uint64_t sets_allocated = 0;
  uint64_t pool_resets = 0;
  uint64_t vs_uploads = 0;
  uint64_t ps_uploads = 0;
  uint64_t vs_reused = 0;
  uint64_t ps_reused = 0;
};

#ifdef D3D9_VK_HAS_VULKAN
// Core Vulkan 1.1 descriptor & pipeline-layout manager with frame-ringed pools.
class VkDescriptorManager {
 public:
  VkDescriptorManager(VkDevice device, const VkDispatch* dispatch,
                      uint32_t frame_slots = 3, uint32_t max_sets_per_frame = 2048);
  ~VkDescriptorManager();

  VkDescriptorManager(const VkDescriptorManager&) = delete;
  VkDescriptorManager& operator=(const VkDescriptorManager&) = delete;

  bool Init();
  void Destroy();
  void BeginFrame(uint32_t frame_index);

  VkDescriptorSetLayout set_layout() const { return set_layout_; }
  VkPipelineLayout pipeline_layout() const { return pipeline_layout_; }

  // Allocates a descriptor set from the active frame's pool and writes UBO + sampler bindings.
  VkDescriptorSet AllocateAndWrite(
      VkBuffer vs_ubo, VkDeviceSize vs_range,
      VkBuffer ps_ubo, VkDeviceSize ps_range,
      const std::array<VkDescriptorImageInfo, kMaxTextureSlots>& samplers,
      uint32_t active_sampler_mask);

  // Uploads dirty VS/PS constant banks into upload_ring and returns dynamic UBO offsets.
  bool PrepareConstantOffsets(
      const D3D9State& state, VkUploadRing& upload_ring, size_t min_ubo_alignment,
      uint32_t& out_vs_dyn_offset, uint32_t& out_ps_dyn_offset);

  DescriptorStats stats() const;

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  uint32_t frame_slots_ = 3;
  uint32_t max_sets_per_frame_ = 2048;
  uint32_t current_slot_ = 0;

  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  std::vector<VkDescriptorPool> frame_pools_;
  ConstantBankCache bank_cache_{};
  uint64_t sets_allocated_ = 0;
  uint64_t pool_resets_ = 0;
};
#endif

}  // namespace mcla::d3d9_vk
