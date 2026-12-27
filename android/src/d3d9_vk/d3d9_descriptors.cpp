#include "d3d9_descriptors.hpp"

#include <algorithm>
#include <cstring>

namespace mcla::d3d9_vk {

namespace {
constexpr size_t kConstantBankBytes = sizeof(float) * 4u * kMaxFloat4Constants;
}  // namespace

size_t AlignUniformOffset(size_t offset, size_t min_ubo_alignment) {
  const size_t align = std::max<size_t>(1, min_ubo_alignment);
  return (offset + (align - 1)) & ~(align - 1);
}

void ConstantBankCache::ResetFrame() {
  has_vs = false;
  has_ps = false;
  last_vs_hash = 0;
  last_ps_hash = 0;
  last_vs_offset = 0;
  last_ps_offset = 0;
}

bool ConstantBankCache::NeedsVsUpload(
    const std::array<std::array<float, 4>, kMaxFloat4Constants>& bank,
    uint64_t& out_hash) const {
  out_hash = HashBytes64(bank.data(), kConstantBankBytes);
  return !has_vs || out_hash != last_vs_hash;
}

bool ConstantBankCache::NeedsPsUpload(
    const std::array<std::array<float, 4>, kMaxFloat4Constants>& bank,
    uint64_t& out_hash) const {
  out_hash = HashBytes64(bank.data(), kConstantBankBytes);
  return !has_ps || out_hash != last_ps_hash;
}

void ConstantBankCache::RecordVsUploaded(uint64_t hash, size_t offset) {
  has_vs = true;
  last_vs_hash = hash;
  last_vs_offset = offset;
  ++vs_uploads;
}

void ConstantBankCache::RecordPsUploaded(uint64_t hash, size_t offset) {
  has_ps = true;
  last_ps_hash = hash;
  last_ps_offset = offset;
  ++ps_uploads;
}

void ConstantBankCache::RecordVsReused() { ++vs_reused; }
void ConstantBankCache::RecordPsReused() { ++ps_reused; }

#ifdef D3D9_VK_HAS_VULKAN

VkDescriptorManager::VkDescriptorManager(VkDevice device, const VkDispatch* dispatch,
                                         uint32_t frame_slots, uint32_t max_sets_per_frame)
    : device_(device),
      dispatch_(dispatch),
      frame_slots_(std::max(1u, frame_slots)),
      max_sets_per_frame_(std::max(64u, max_sets_per_frame)) {}

VkDescriptorManager::~VkDescriptorManager() { Destroy(); }

bool VkDescriptorManager::Init() {
  if (!device_ || !dispatch_ || !dispatch_->create_descriptor_set_layout ||
      !dispatch_->create_pipeline_layout || !dispatch_->create_descriptor_pool) {
    return false;
  }

  std::array<VkDescriptorSetLayoutBinding, 2 + descriptor_bindings::kMaxSamplers> bindings{};
  bindings[0].binding = descriptor_bindings::kVsConstants;
  bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
  bindings[0].descriptorCount = 1;
  bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

  bindings[1].binding = descriptor_bindings::kPsConstants;
  bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
  bindings[1].descriptorCount = 1;
  bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

  for (uint32_t i = 0; i < descriptor_bindings::kMaxSamplers; ++i) {
    VkDescriptorSetLayoutBinding& b = bindings[2 + i];
    b.binding = descriptor_bindings::kTextureBase + i;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  }

  VkDescriptorSetLayoutCreateInfo dsl_ci{};
  dsl_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dsl_ci.bindingCount = static_cast<uint32_t>(bindings.size());
  dsl_ci.pBindings = bindings.data();
  if (dispatch_->create_descriptor_set_layout(device_, &dsl_ci, nullptr, &set_layout_) !=
      VK_SUCCESS) {
    Destroy();
    return false;
  }

  VkPushConstantRange push_range{};
  push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  push_range.offset = 0;
  push_range.size = descriptor_bindings::kPushConstantBytes;

  VkPipelineLayoutCreateInfo pl_ci{};
  pl_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  pl_ci.setLayoutCount = 1;
  pl_ci.pSetLayouts = &set_layout_;
  pl_ci.pushConstantRangeCount = 1;
  pl_ci.pPushConstantRanges = &push_range;
  if (dispatch_->create_pipeline_layout(device_, &pl_ci, nullptr, &pipeline_layout_) !=
      VK_SUCCESS) {
    Destroy();
    return false;
  }

  const VkDescriptorPoolSize pool_sizes[2] = {
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, max_sets_per_frame_ * 2u},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
       max_sets_per_frame_ * descriptor_bindings::kMaxSamplers},
  };

  frame_pools_.resize(frame_slots_, VK_NULL_HANDLE);
  for (uint32_t i = 0; i < frame_slots_; ++i) {
    VkDescriptorPoolCreateInfo pool_ci{};
    pool_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_ci.maxSets = max_sets_per_frame_;
    pool_ci.poolSizeCount = 2;
    pool_ci.pPoolSizes = pool_sizes;
    if (dispatch_->create_descriptor_pool(device_, &pool_ci, nullptr, &frame_pools_[i]) !=
        VK_SUCCESS) {
      Destroy();
      return false;
    }
  }
  return true;
}

void VkDescriptorManager::Destroy() {
  if (device_ && dispatch_) {
    if (dispatch_->destroy_descriptor_pool) {
      for (VkDescriptorPool pool : frame_pools_) {
        if (pool != VK_NULL_HANDLE) {
          dispatch_->destroy_descriptor_pool(device_, pool, nullptr);
        }
      }
    }
    if (pipeline_layout_ != VK_NULL_HANDLE && dispatch_->destroy_pipeline_layout) {
      dispatch_->destroy_pipeline_layout(device_, pipeline_layout_, nullptr);
      pipeline_layout_ = VK_NULL_HANDLE;
    }
    if (set_layout_ != VK_NULL_HANDLE && dispatch_->destroy_descriptor_set_layout) {
      dispatch_->destroy_descriptor_set_layout(device_, set_layout_, nullptr);
      set_layout_ = VK_NULL_HANDLE;
    }
  }
  frame_pools_.clear();
  bank_cache_.ResetFrame();
}

void VkDescriptorManager::BeginFrame(uint32_t frame_index) {
  current_slot_ = frame_index % frame_slots_;
  if (device_ && dispatch_ && dispatch_->reset_descriptor_pool &&
      current_slot_ < frame_pools_.size() &&
      frame_pools_[current_slot_] != VK_NULL_HANDLE) {
    dispatch_->reset_descriptor_pool(device_, frame_pools_[current_slot_], 0);
    ++pool_resets_;
  }
  bank_cache_.ResetFrame();
}

VkDescriptorSet VkDescriptorManager::AllocateAndWrite(
    VkBuffer vs_ubo, VkDeviceSize vs_range,
    VkBuffer ps_ubo, VkDeviceSize ps_range,
    const std::array<VkDescriptorImageInfo, kMaxTextureSlots>& samplers,
    uint32_t active_sampler_mask) {
  if (!device_ || !dispatch_ || !dispatch_->allocate_descriptor_sets ||
      !dispatch_->update_descriptor_sets || set_layout_ == VK_NULL_HANDLE ||
      current_slot_ >= frame_pools_.size()) {
    return VK_NULL_HANDLE;
  }
  VkDescriptorSetAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  ai.descriptorPool = frame_pools_[current_slot_];
  ai.descriptorSetCount = 1;
  ai.pSetLayouts = &set_layout_;

  VkDescriptorSet set = VK_NULL_HANDLE;
  if (dispatch_->allocate_descriptor_sets(device_, &ai, &set) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  ++sets_allocated_;

  std::array<VkWriteDescriptorSet, 2 + descriptor_bindings::kMaxSamplers> writes{};
  uint32_t write_count = 0;

  VkDescriptorBufferInfo vs_info{vs_ubo, 0, vs_range};
  if (vs_ubo != VK_NULL_HANDLE) {
    VkWriteDescriptorSet& w = writes[write_count++];
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = descriptor_bindings::kVsConstants;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w.pBufferInfo = &vs_info;
  }

  VkDescriptorBufferInfo ps_info{ps_ubo, 0, ps_range};
  if (ps_ubo != VK_NULL_HANDLE) {
    VkWriteDescriptorSet& w = writes[write_count++];
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = descriptor_bindings::kPsConstants;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w.pBufferInfo = &ps_info;
  }

  for (uint32_t i = 0; i < descriptor_bindings::kMaxSamplers; ++i) {
    if ((active_sampler_mask & (1u << i)) == 0u) continue;
    if (samplers[i].imageView == VK_NULL_HANDLE || samplers[i].sampler == VK_NULL_HANDLE) continue;
    VkWriteDescriptorSet& w = writes[write_count++];
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = descriptor_bindings::kTextureBase + i;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &samplers[i];
  }

  if (write_count > 0) {
    dispatch_->update_descriptor_sets(device_, write_count, writes.data(), 0, nullptr);
  }
  return set;
}

bool VkDescriptorManager::PrepareConstantOffsets(
    const D3D9State& state, VkUploadRing& upload_ring, size_t min_ubo_alignment,
    uint32_t& out_vs_dyn_offset, uint32_t& out_ps_dyn_offset) {
  const size_t align = std::max<size_t>(16, min_ubo_alignment);

  uint64_t vs_hash = 0;
  if (bank_cache_.NeedsVsUpload(state.vs_constants, vs_hash)) {
    auto alloc = upload_ring.Allocate(kConstantBankBytes, align);
    if (!alloc.valid()) return false;
    std::memcpy(alloc.mapped, state.vs_constants.data(), kConstantBankBytes);
    bank_cache_.RecordVsUploaded(vs_hash, static_cast<size_t>(alloc.offset));
  } else {
    bank_cache_.RecordVsReused();
  }
  out_vs_dyn_offset = static_cast<uint32_t>(bank_cache_.last_vs_offset);

  uint64_t ps_hash = 0;
  if (bank_cache_.NeedsPsUpload(state.ps_constants, ps_hash)) {
    auto alloc = upload_ring.Allocate(kConstantBankBytes, align);
    if (!alloc.valid()) return false;
    std::memcpy(alloc.mapped, state.ps_constants.data(), kConstantBankBytes);
    bank_cache_.RecordPsUploaded(ps_hash, static_cast<size_t>(alloc.offset));
  } else {
    bank_cache_.RecordPsReused();
  }
  out_ps_dyn_offset = static_cast<uint32_t>(bank_cache_.last_ps_offset);
  return true;
}

DescriptorStats VkDescriptorManager::stats() const {
  return DescriptorStats{
      sets_allocated_,
      pool_resets_,
      bank_cache_.vs_uploads,
      bank_cache_.ps_uploads,
      bank_cache_.vs_reused,
      bank_cache_.ps_reused,
  };
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
