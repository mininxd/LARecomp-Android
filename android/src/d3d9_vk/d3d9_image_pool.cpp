#include "d3d9_image_pool.hpp"

#include <algorithm>
#include <cstring>

namespace mcla::d3d9_vk {

uint64_t ImageKey::Hash() const { return HashBytes64(this, sizeof(*this)); }
uint64_t SamplerKey::Hash() const { return HashBytes64(this, sizeof(*this)); }

bool PrepareTextureUploadBytes(const uint8_t* guest_src, uint32_t width, uint32_t height,
                               const TextureFetchDesc& desc, bool has_bc_compression,
                               std::vector<uint8_t>& out_bytes, uint32_t& out_vk_format) {
  if (!guest_src || width == 0 || height == 0) return false;
  const TextureFormatInfo info = GetTextureFormatInfo(desc.format);
  const uint32_t blocks_x = (width + info.block_width - 1u) / info.block_width;
  const uint32_t blocks_y = (height + info.block_height - 1u) / info.block_height;
  const size_t linear_bytes = size_t(blocks_x) * size_t(blocks_y) * size_t(info.bytes_per_block);

  std::vector<uint8_t> linear(linear_bytes, 0);
  if (desc.tiled) {
    Untile2DLevel(guest_src, linear.data(), width, height, info, desc.endian);
  } else {
    std::memcpy(linear.data(), guest_src, linear_bytes);
    ApplyXenosEndianSwap(linear.data(), linear.size(), desc.endian);
  }

  out_vk_format = ChooseUniversalVkFormat(desc.format, has_bc_compression);
  if (info.is_compressed && !has_bc_compression) {
    out_bytes.resize(size_t(width) * size_t(height) * 4u, 0);
    switch (desc.format) {
      case XenosTextureFormat::kDXT1:
      case XenosTextureFormat::kDXT1As16_16_16_16:
        DecodeBc1ToRgba8(linear.data(), width, height, out_bytes.data());
        break;
      case XenosTextureFormat::kDXT2_3:
      case XenosTextureFormat::kDXT2_3As16_16_16_16:
        DecodeBc2ToRgba8(linear.data(), width, height, out_bytes.data());
        break;
      case XenosTextureFormat::kDXT4_5:
      case XenosTextureFormat::kDXT4_5As16_16_16_16:
        DecodeBc3ToRgba8(linear.data(), width, height, out_bytes.data());
        break;
      case XenosTextureFormat::kDXN:
        DecodeBc5ToRgba8(linear.data(), width, height, out_bytes.data());
        break;
      default:
        out_bytes = std::move(linear);
        break;
    }
    return true;
  }

  out_bytes = std::move(linear);
  return true;
}

#ifdef D3D9_VK_HAS_VULKAN

namespace {

uint32_t FindImgMemType(VkPhysicalDevice phys, const VkDispatch* dispatch, uint32_t type_filter,
                        VkMemoryPropertyFlags properties) {
  if (!dispatch || !dispatch->get_physical_device_memory_properties) return UINT32_MAX;
  VkPhysicalDeviceMemoryProperties props{};
  dispatch->get_physical_device_memory_properties(phys, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if ((type_filter & (1u << i)) &&
        (props.memoryTypes[i].propertyFlags & properties) == properties) {
      return i;
    }
  }
  return UINT32_MAX;
}

void AccessMaskForLayout(VkImageLayout layout, VkAccessFlags& access, VkPipelineStageFlags& stage) {
  switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
      access = 0;
      stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      break;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
      access = VK_ACCESS_TRANSFER_WRITE_BIT;
      stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
      access = VK_ACCESS_TRANSFER_READ_BIT;
      stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      break;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
      access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      break;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
      access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
      break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
      access = VK_ACCESS_SHADER_READ_BIT;
      stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
      break;
    default:
      access = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
      stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      break;
  }
}

}  // namespace

void RecordImageLayoutBarrier(const VkDispatch& dispatch, VkCommandBuffer cmd,
                              PooledImage& img, VkImageLayout new_layout) {
  if (!dispatch.cmd_pipeline_barrier || img.image == VK_NULL_HANDLE || img.layout == new_layout) {
    return;
  }
  VkImageMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout = img.layout;
  barrier.newLayout = new_layout;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = img.image;
  barrier.subresourceRange.aspectMask =
      img.is_depth ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                   : VK_IMAGE_ASPECT_COLOR_BIT;
  barrier.subresourceRange.levelCount = 1;
  barrier.subresourceRange.layerCount = 1;

  VkPipelineStageFlags src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
  VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  AccessMaskForLayout(img.layout, barrier.srcAccessMask, src_stage);
  AccessMaskForLayout(new_layout, barrier.dstAccessMask, dst_stage);

  dispatch.cmd_pipeline_barrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
  img.layout = new_layout;
}

VkSamplerCache::VkSamplerCache(VkDevice device, const VkDispatch* dispatch)
    : device_(device), dispatch_(dispatch) {}

VkSamplerCache::~VkSamplerCache() { Clear(); }

VkSampler VkSamplerCache::GetOrCreate(const SamplerKey& key) {
  auto it = samplers_.find(key);
  if (it != samplers_.end()) return it->second;
  if (!device_ || !dispatch_ || !dispatch_->create_sampler) return VK_NULL_HANDLE;

  VkSamplerCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  ci.magFilter = ToVkFilter(key.mag_filter);
  ci.minFilter = ToVkFilter(key.min_filter);
  ci.mipmapMode = ToVkMipmapMode(key.mip_filter);
  ci.addressModeU = ToVkAddressMode(key.clamp_x);
  ci.addressModeV = ToVkAddressMode(key.clamp_y);
  ci.addressModeW = ToVkAddressMode(key.clamp_z);
  ci.maxLod = static_cast<float>(std::max<uint8_t>(1, key.max_mip));
  ci.maxAnisotropy = 1.0f;

  VkSampler samp = VK_NULL_HANDLE;
  if (dispatch_->create_sampler(device_, &ci, nullptr, &samp) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  samplers_.emplace(key, samp);
  return samp;
}

void VkSamplerCache::Clear() {
  if (device_ && dispatch_ && dispatch_->destroy_sampler) {
    for (auto& [_, s] : samplers_) {
      if (s != VK_NULL_HANDLE) dispatch_->destroy_sampler(device_, s, nullptr);
    }
  }
  samplers_.clear();
}

VkImagePool::VkImagePool(VkDevice device, VkPhysicalDevice phys_device,
                         const VkDispatch* dispatch, bool has_bc_compression)
    : device_(device),
      phys_device_(phys_device),
      dispatch_(dispatch),
      has_bc_compression_(has_bc_compression) {}

VkImagePool::~VkImagePool() { Clear(); }

PooledImage* VkImagePool::Find(const ImageKey& key) {
  auto it = images_.find(key);
  return (it != images_.end()) ? &it->second : nullptr;
}

PooledImage* VkImagePool::CreateImageInternal(const ImageKey& key, VkImageUsageFlags usage) {
  if (!device_ || !phys_device_ || !dispatch_ || !dispatch_->create_image ||
      !dispatch_->get_image_memory_requirements || !dispatch_->allocate_memory ||
      !dispatch_->bind_image_memory || !dispatch_->create_image_view) {
    return nullptr;
  }

  VkImageCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.imageType = VK_IMAGE_TYPE_2D;
  ici.format = static_cast<VkFormat>(key.vk_format);
  ici.extent = {std::max(1u, key.width), std::max(1u, key.height), 1};
  ici.mipLevels = 1;
  ici.arrayLayers = 1;
  ici.samples = MapMsaaSamples(key.msaa_samples);
  ici.tiling = VK_IMAGE_TILING_OPTIMAL;
  ici.usage = usage;
  ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

  PooledImage out{};
  out.format = ici.format;
  out.width = ici.extent.width;
  out.height = ici.extent.height;
  out.is_depth = key.is_depth;

  if (dispatch_->create_image(device_, &ici, nullptr, &out.image) != VK_SUCCESS) {
    return nullptr;
  }
  VkMemoryRequirements req{};
  dispatch_->get_image_memory_requirements(device_, out.image, &req);
  const uint32_t mem_type = FindImgMemType(phys_device_, dispatch_, req.memoryTypeBits,
                                           VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (mem_type == UINT32_MAX) {
    if (dispatch_->destroy_image) dispatch_->destroy_image(device_, out.image, nullptr);
    return nullptr;
  }
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = req.size;
  mai.memoryTypeIndex = mem_type;
  if (dispatch_->allocate_memory(device_, &mai, nullptr, &out.memory) != VK_SUCCESS ||
      dispatch_->bind_image_memory(device_, out.image, out.memory, 0) != VK_SUCCESS) {
    if (out.memory && dispatch_->free_memory) dispatch_->free_memory(device_, out.memory, nullptr);
    if (dispatch_->destroy_image) dispatch_->destroy_image(device_, out.image, nullptr);
    return nullptr;
  }

  VkImageViewCreateInfo ivci{};
  ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  ivci.image = out.image;
  ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
  ivci.format = out.format;
  ivci.subresourceRange.aspectMask = key.is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                  : VK_IMAGE_ASPECT_COLOR_BIT;
  ivci.subresourceRange.levelCount = 1;
  ivci.subresourceRange.layerCount = 1;
  if (dispatch_->create_image_view(device_, &ivci, nullptr, &out.view) != VK_SUCCESS) {
    if (dispatch_->free_memory) dispatch_->free_memory(device_, out.memory, nullptr);
    if (dispatch_->destroy_image) dispatch_->destroy_image(device_, out.image, nullptr);
    return nullptr;
  }

  auto [ins, _] = images_.emplace(key, out);
  return &ins->second;
}

PooledImage* VkImagePool::GetOrCreateRenderTarget(const RenderTargetDesc& rt, bool is_depth) {
  if (!rt.valid()) return nullptr;
  ImageKey key{};
  key.guest_addr = rt.guest_addr;
  key.width = rt.width;
  key.height = rt.height;
  key.vk_format = is_depth ? MapDepthTargetVkFormat(rt.format) : MapRenderTargetVkFormat(rt.format);
  key.msaa_samples = rt.msaa_samples;
  key.is_depth = is_depth;
  key.is_render_target = true;

  if (auto* existing = Find(key)) return existing;
  const VkImageUsageFlags usage =
      is_depth
          ? (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
          : (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
             VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  return CreateImageInternal(key, usage);
}

PooledImage* VkImagePool::UploadTexture2D(VkCommandBuffer cmd, VkUploadRing& staging_ring,
                                          const uint8_t* guest_src, const TextureFetchDesc& desc) {
  if (!guest_src || !dispatch_ || !dispatch_->cmd_copy_buffer_to_image ||
      desc.width == 0 || desc.height == 0) {
    return nullptr;
  }
  std::vector<uint8_t> pixels;
  uint32_t vk_fmt = 0;
  if (!PrepareTextureUploadBytes(guest_src, desc.width, desc.height, desc, has_bc_compression_,
                                 pixels, vk_fmt)) {
    return nullptr;
  }
  ImageKey key{};
  key.guest_addr = desc.base_addr;
  key.width = desc.width;
  key.height = desc.height;
  key.vk_format = vk_fmt;
  key.msaa_samples = 1;
  key.is_depth = false;
  key.is_render_target = false;

  PooledImage* img = Find(key);
  if (!img) {
    img = CreateImageInternal(key, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    if (!img) return nullptr;
  }

  auto staging = staging_ring.Allocate(pixels.size(), 16);
  if (!staging.valid()) return nullptr;
  std::memcpy(staging.mapped, pixels.data(), pixels.size());

  RecordImageLayoutBarrier(*dispatch_, cmd, *img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkBufferImageCopy region{};
  region.bufferOffset = staging.offset;
  region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.imageSubresource.layerCount = 1;
  region.imageExtent = {desc.width, desc.height, 1};
  dispatch_->cmd_copy_buffer_to_image(cmd, staging.buffer, img->image,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  RecordImageLayoutBarrier(*dispatch_, cmd, *img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  ++upload_count_;
  return img;
}

void VkImagePool::Clear() {
  if (device_ && dispatch_) {
    for (auto& [_, img] : images_) {
      if (img.view && dispatch_->destroy_image_view) {
        dispatch_->destroy_image_view(device_, img.view, nullptr);
      }
      if (img.image && dispatch_->destroy_image) {
        dispatch_->destroy_image(device_, img.image, nullptr);
      }
      if (img.memory && dispatch_->free_memory) {
        dispatch_->free_memory(device_, img.memory, nullptr);
      }
    }
  }
  images_.clear();
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
