#pragma once
// Standalone core Vulkan 1.1 Swapchain & Frame-in-Flight Presenter (100% VK_NO_PROTOTYPES).
// Eliminates ReXGlue presenter dependency once switched to kActiveVulkan mode.
// Works universally across Qualcomm Adreno, ARM Mali, Samsung Xclipse, and PowerVR.

#include <cstdint>
#include <vector>

#include "d3d9_vk_dispatch.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

struct SwapFormatCandidate {
  uint32_t vk_format = 0;
  uint32_t vk_color_space = 0;
};

// Portable universal-Android swapchain format selector (prefers B8G8R8A8_UNORM / R8G8B8A8_UNORM).
uint32_t ChooseUniversalSwapFormatIndex(const std::vector<SwapFormatCandidate>& available);

// Portable present mode selector (MAILBOX=1 preferred for low latency, FIFO=2 guaranteed fallback).
uint32_t ChooseUniversalPresentMode(const std::vector<uint32_t>& available_modes,
                                    bool prefer_mailbox = true);

struct PresenterStats {
  uint64_t frames_begun = 0;
  uint64_t frames_presented = 0;
  uint64_t swapchain_recreates = 0;
  uint64_t out_of_date_events = 0;
};

#ifdef D3D9_VK_HAS_VULKAN
struct FrameSyncSlot {
  VkCommandPool cmd_pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd_buf = VK_NULL_HANDLE;
  VkFence in_flight = VK_NULL_HANDLE;
  VkSemaphore image_available = VK_NULL_HANDLE;
  VkSemaphore render_finished = VK_NULL_HANDLE;
};

class VkPresenter {
 public:
  VkPresenter(VkDevice device, VkQueue queue, uint32_t queue_family_index,
              const VkDispatch* dispatch, uint32_t frames_in_flight = 2);
  ~VkPresenter();

  VkPresenter(const VkPresenter&) = delete;
  VkPresenter& operator=(const VkPresenter&) = delete;

  bool InitSyncSlots();
  bool CreateSwapchain(VkSurfaceKHR surface, uint32_t width, uint32_t height,
                       VkFormat format = VK_FORMAT_R8G8B8A8_UNORM,
                       VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR,
                       uint32_t min_image_count = 3);
  void DestroySwapchain();
  void DestroyAll();

  bool BeginFrame(uint32_t& out_image_index, VkCommandBuffer& out_cmd);
  bool EndFrameAndPresent(uint32_t image_index);

  VkSwapchainKHR swapchain() const { return swapchain_; }
  VkExtent2D extent() const { return extent_; }
  VkFormat format() const { return format_; }
  size_t image_count() const { return swap_images_.size(); }
  const PresenterStats& stats() const { return stats_; }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  uint32_t queue_family_index_ = 0;
  const VkDispatch* dispatch_ = nullptr;
  uint32_t frames_in_flight_ = 2;
  uint32_t current_slot_ = 0;

  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkExtent2D extent_{0, 0};
  VkFormat format_ = VK_FORMAT_R8G8B8A8_UNORM;
  std::vector<VkImage> swap_images_;
  std::vector<VkImageView> swap_views_;
  std::vector<FrameSyncSlot> slots_;
  PresenterStats stats_{};
};
#endif

}  // namespace mcla::d3d9_vk
