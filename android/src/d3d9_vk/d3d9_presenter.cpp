#include "d3d9_presenter.hpp"

#include <algorithm>

namespace mcla::d3d9_vk {

uint32_t ChooseUniversalSwapFormatIndex(const std::vector<SwapFormatCandidate>& available) {
  if (available.empty()) return 0;
  // Prefer R8G8B8A8_UNORM (37) or B8G8R8A8_UNORM (44) with SRGB_NONLINEAR (0).
  for (uint32_t i = 0; i < static_cast<uint32_t>(available.size()); ++i) {
    if ((available[i].vk_format == 37u || available[i].vk_format == 44u) &&
        available[i].vk_color_space == 0u) {
      return i;
    }
  }
  return 0;
}

uint32_t ChooseUniversalPresentMode(const std::vector<uint32_t>& available_modes,
                                    bool prefer_mailbox) {
  if (prefer_mailbox) {
    for (uint32_t m : available_modes) {
      if (m == 1u) return 1u;  // VK_PRESENT_MODE_MAILBOX_KHR
    }
  }
  return 2u;  // VK_PRESENT_MODE_FIFO_KHR (guaranteed by Vulkan 1.1 spec)
}

#ifdef D3D9_VK_HAS_VULKAN

VkPresenter::VkPresenter(VkDevice device, VkQueue queue, uint32_t queue_family_index,
                         const VkDispatch* dispatch, uint32_t frames_in_flight)
    : device_(device),
      queue_(queue),
      queue_family_index_(queue_family_index),
      dispatch_(dispatch),
      frames_in_flight_(std::clamp(frames_in_flight, 1u, 3u)) {}

VkPresenter::~VkPresenter() { DestroyAll(); }

bool VkPresenter::InitSyncSlots() {
  if (!device_ || !dispatch_ || dispatch_->MissingPresenterCount() != 0) return false;
  slots_.resize(frames_in_flight_);
  for (auto& s : slots_) {
    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.queueFamilyIndex = queue_family_index_;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (dispatch_->create_command_pool(device_, &cpci, nullptr, &s.cmd_pool) != VK_SUCCESS) {
      DestroyAll();
      return false;
    }
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = s.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (dispatch_->allocate_command_buffers(device_, &cbai, &s.cmd_buf) != VK_SUCCESS) {
      DestroyAll();
      return false;
    }
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (dispatch_->create_fence(device_, &fci, nullptr, &s.in_flight) != VK_SUCCESS ||
        dispatch_->create_semaphore(device_, &sci, nullptr, &s.image_available) != VK_SUCCESS ||
        dispatch_->create_semaphore(device_, &sci, nullptr, &s.render_finished) != VK_SUCCESS) {
      DestroyAll();
      return false;
    }
  }
  return true;
}

bool VkPresenter::CreateSwapchain(VkSurfaceKHR surface, uint32_t width, uint32_t height,
                                  VkFormat format, VkPresentModeKHR present_mode,
                                  uint32_t min_image_count) {
  if (!device_ || !dispatch_ || !dispatch_->create_swapchain_khr ||
      !dispatch_->get_swapchain_images_khr || !dispatch_->create_image_view) {
    return false;
  }
  VkSwapchainKHR old_swapchain = swapchain_;
  VkSwapchainCreateInfoKHR sci{};
  sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  sci.surface = surface;
  sci.minImageCount = std::max(2u, min_image_count);
  sci.imageFormat = format;
  sci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
  sci.imageExtent = {std::max(1u, width), std::max(1u, height)};
  sci.imageArrayLayers = 1;
  sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  sci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  sci.presentMode = present_mode;
  sci.clipped = VK_TRUE;
  sci.oldSwapchain = old_swapchain;

  VkSwapchainKHR next = VK_NULL_HANDLE;
  if (dispatch_->create_swapchain_khr(device_, &sci, nullptr, &next) != VK_SUCCESS) {
    return false;
  }
  DestroySwapchain();
  swapchain_ = next;
  extent_ = sci.imageExtent;
  format_ = format;

  uint32_t count = 0;
  dispatch_->get_swapchain_images_khr(device_, swapchain_, &count, nullptr);
  swap_images_.resize(count, VK_NULL_HANDLE);
  dispatch_->get_swapchain_images_khr(device_, swapchain_, &count, swap_images_.data());
  swap_views_.resize(count, VK_NULL_HANDLE);
  for (uint32_t i = 0; i < count; ++i) {
    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = swap_images_[i];
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = format_;
    ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    ivci.subresourceRange.levelCount = 1;
    ivci.subresourceRange.layerCount = 1;
    if (dispatch_->create_image_view(device_, &ivci, nullptr, &swap_views_[i]) != VK_SUCCESS) {
      DestroySwapchain();
      return false;
    }
  }
  ++stats_.swapchain_recreates;
  return true;
}

void VkPresenter::DestroySwapchain() {
  if (device_ && dispatch_) {
    if (dispatch_->destroy_image_view) {
      for (VkImageView v : swap_views_) {
        if (v != VK_NULL_HANDLE) dispatch_->destroy_image_view(device_, v, nullptr);
      }
    }
    if (swapchain_ != VK_NULL_HANDLE && dispatch_->destroy_swapchain_khr) {
      dispatch_->destroy_swapchain_khr(device_, swapchain_, nullptr);
    }
  }
  swap_views_.clear();
  swap_images_.clear();
  swapchain_ = VK_NULL_HANDLE;
}

void VkPresenter::DestroyAll() {
  DestroySwapchain();
  if (device_ && dispatch_) {
    for (auto& s : slots_) {
      if (s.image_available && dispatch_->destroy_semaphore) {
        dispatch_->destroy_semaphore(device_, s.image_available, nullptr);
      }
      if (s.render_finished && dispatch_->destroy_semaphore) {
        dispatch_->destroy_semaphore(device_, s.render_finished, nullptr);
      }
      if (s.in_flight && dispatch_->destroy_fence) {
        dispatch_->destroy_fence(device_, s.in_flight, nullptr);
      }
      if (s.cmd_pool && dispatch_->destroy_command_pool) {
        dispatch_->destroy_command_pool(device_, s.cmd_pool, nullptr);
      }
    }
  }
  slots_.clear();
}

bool VkPresenter::BeginFrame(uint32_t& out_image_index, VkCommandBuffer& out_cmd) {
  if (!swapchain_ || slots_.empty() || !dispatch_) return false;
  FrameSyncSlot& slot = slots_[current_slot_];
  dispatch_->wait_for_fences(device_, 1, &slot.in_flight, VK_TRUE, UINT64_MAX);

  const VkResult acq = dispatch_->acquire_next_image_khr(
      device_, swapchain_, UINT64_MAX, slot.image_available, VK_NULL_HANDLE, &out_image_index);
  if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
    ++stats_.out_of_date_events;
    return false;
  }
  if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return false;

  dispatch_->reset_fences(device_, 1, &slot.in_flight);
  dispatch_->reset_command_pool(device_, slot.cmd_pool, 0);
  VkCommandBufferBeginInfo bi{};
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (dispatch_->begin_command_buffer(slot.cmd_buf, &bi) != VK_SUCCESS) return false;
  out_cmd = slot.cmd_buf;
  ++stats_.frames_begun;
  return true;
}

bool VkPresenter::EndFrameAndPresent(uint32_t image_index) {
  if (!swapchain_ || slots_.empty() || !dispatch_) return false;
  FrameSyncSlot& slot = slots_[current_slot_];
  if (dispatch_->end_command_buffer(slot.cmd_buf) != VK_SUCCESS) return false;

  const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.waitSemaphoreCount = 1;
  si.pWaitSemaphores = &slot.image_available;
  si.pWaitDstStageMask = &wait_stage;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &slot.cmd_buf;
  si.signalSemaphoreCount = 1;
  si.pSignalSemaphores = &slot.render_finished;
  if (dispatch_->queue_submit(queue_, 1, &si, slot.in_flight) != VK_SUCCESS) return false;

  VkPresentInfoKHR pi{};
  pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  pi.waitSemaphoreCount = 1;
  pi.pWaitSemaphores = &slot.render_finished;
  pi.swapchainCount = 1;
  pi.pSwapchains = &swapchain_;
  pi.pImageIndices = &image_index;
  const VkResult pr = dispatch_->queue_present_khr(queue_, &pi);
  current_slot_ = (current_slot_ + 1u) % frames_in_flight_;
  if (pr == VK_ERROR_OUT_OF_DATE_KHR) {
    ++stats_.out_of_date_events;
    return false;
  }
  ++stats_.frames_presented;
  return (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR);
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
