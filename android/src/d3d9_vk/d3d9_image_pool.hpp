#pragma once
// Core Vulkan 1.1 image, render-target, sampler cache, and layout-transition manager.
// 100% VK_NO_PROTOTYPES via VkDispatch (universal Android: Adreno, Mali, Xclipse, PowerVR, Turnip).

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "d3d9_bcn_decode.hpp"
#include "d3d9_texture.hpp"
#include "d3d9_types.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_resources.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

struct ImageKey {
  uint32_t guest_addr = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t vk_format = 0;
  uint32_t msaa_samples = 1;
  bool is_depth = false;
  bool is_render_target = false;

  bool operator==(const ImageKey& o) const {
    return guest_addr == o.guest_addr && width == o.width && height == o.height &&
           vk_format == o.vk_format && msaa_samples == o.msaa_samples &&
           is_depth == o.is_depth && is_render_target == o.is_render_target;
  }
  uint64_t Hash() const;
};

struct ImageKeyHash {
  size_t operator()(const ImageKey& k) const { return static_cast<size_t>(k.Hash()); }
};

struct SamplerKey {
  XenosClampMode clamp_x = XenosClampMode::kRepeat;
  XenosClampMode clamp_y = XenosClampMode::kRepeat;
  XenosClampMode clamp_z = XenosClampMode::kRepeat;
  XenosFilterMode min_filter = XenosFilterMode::kLinear;
  XenosFilterMode mag_filter = XenosFilterMode::kLinear;
  XenosFilterMode mip_filter = XenosFilterMode::kLinear;
  uint8_t max_mip = 0;

  bool operator==(const SamplerKey& o) const {
    return clamp_x == o.clamp_x && clamp_y == o.clamp_y && clamp_z == o.clamp_z &&
           min_filter == o.min_filter && mag_filter == o.mag_filter &&
           mip_filter == o.mip_filter && max_mip == o.max_mip;
  }
  uint64_t Hash() const;
};

struct SamplerKeyHash {
  size_t operator()(const SamplerKey& k) const { return static_cast<size_t>(k.Hash()); }
};

// Host-portable helper that prepares a linear RGBA8 or raw block buffer from Xbox 360 memory.
// Automatically applies untiling, Xenos endian swap, and software BC1/2/3/5 decode when
// has_bc_compression == false (for Mali/PowerVR universal Android compatibility).
bool PrepareTextureUploadBytes(const uint8_t* guest_src, uint32_t width, uint32_t height,
                               const TextureFetchDesc& desc, bool has_bc_compression,
                               std::vector<uint8_t>& out_bytes, uint32_t& out_vk_format);

#ifdef D3D9_VK_HAS_VULKAN

struct PooledImage {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkFormat format = VK_FORMAT_UNDEFINED;
  uint32_t width = 0;
  uint32_t height = 0;
  bool is_depth = false;
};

// Emits a core Vulkan 1.1 VkImageMemoryBarrier for layout transition.
void RecordImageLayoutBarrier(const VkDispatch& dispatch, VkCommandBuffer cmd,
                              PooledImage& img, VkImageLayout new_layout);

class VkSamplerCache {
 public:
  VkSamplerCache(VkDevice device, const VkDispatch* dispatch);
  ~VkSamplerCache();

  VkSamplerCache(const VkSamplerCache&) = delete;
  VkSamplerCache& operator=(const VkSamplerCache&) = delete;

  VkSampler GetOrCreate(const SamplerKey& key);
  void Clear();
  size_t size() const { return samplers_.size(); }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  std::unordered_map<SamplerKey, VkSampler, SamplerKeyHash> samplers_;
};

class VkImagePool {
 public:
  VkImagePool(VkDevice device, VkPhysicalDevice phys_device, const VkDispatch* dispatch,
              bool has_bc_compression = false);
  ~VkImagePool();

  VkImagePool(const VkImagePool&) = delete;
  VkImagePool& operator=(const VkImagePool&) = delete;

  PooledImage* GetOrCreateRenderTarget(const RenderTargetDesc& rt, bool is_depth);
  PooledImage* UploadTexture2D(VkCommandBuffer cmd, VkUploadRing& staging_ring,
                               const uint8_t* guest_src, const TextureFetchDesc& desc);
  PooledImage* Find(const ImageKey& key);
  void Clear();
  size_t size() const { return images_.size(); }
  uint64_t upload_count() const { return upload_count_; }

 private:
  PooledImage* CreateImageInternal(const ImageKey& key, VkImageUsageFlags usage);

  VkDevice device_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  bool has_bc_compression_ = false;
  std::unordered_map<ImageKey, PooledImage, ImageKeyHash> images_;
  uint64_t upload_count_ = 0;
};

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
