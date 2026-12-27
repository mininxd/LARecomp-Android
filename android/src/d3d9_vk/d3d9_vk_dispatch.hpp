#pragma once
// Dynamic VK_NO_PROTOTYPES Vulkan 1.1 function-pointer table for universal Android.
// Works seamlessly with both system Vulkan (Mali, Xclipse, PowerVR, stock Adreno)
// and custom Adreno Turnip drivers loaded via adrenotools_open_libvulkan (dlopen),
// avoiding any hard DT_NEEDED: libvulkan.so dependency on libmain.so.

#include <cstdint>

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

#ifdef D3D9_VK_HAS_VULKAN
struct VkDispatch {
  PFN_vkGetDeviceProcAddr get_device_proc_addr = nullptr;
  PFN_vkGetPhysicalDeviceMemoryProperties get_physical_device_memory_properties = nullptr;

  // Render pass & framebuffer
  PFN_vkCreateRenderPass create_render_pass = nullptr;
  PFN_vkDestroyRenderPass destroy_render_pass = nullptr;
  PFN_vkCreateFramebuffer create_framebuffer = nullptr;
  PFN_vkDestroyFramebuffer destroy_framebuffer = nullptr;

  // Pipelines & shaders
  PFN_vkCreateGraphicsPipelines create_graphics_pipelines = nullptr;
  PFN_vkDestroyPipeline destroy_pipeline = nullptr;
  PFN_vkCreateShaderModule create_shader_module = nullptr;
  PFN_vkDestroyShaderModule destroy_shader_module = nullptr;

  // Memory & buffers
  PFN_vkCreateBuffer create_buffer = nullptr;
  PFN_vkDestroyBuffer destroy_buffer = nullptr;
  PFN_vkGetBufferMemoryRequirements get_buffer_memory_requirements = nullptr;
  PFN_vkAllocateMemory allocate_memory = nullptr;
  PFN_vkFreeMemory free_memory = nullptr;
  PFN_vkBindBufferMemory bind_buffer_memory = nullptr;
  PFN_vkMapMemory map_memory = nullptr;
  PFN_vkUnmapMemory unmap_memory = nullptr;

  // Images, views & samplers
  PFN_vkCreateImage create_image = nullptr;
  PFN_vkDestroyImage destroy_image = nullptr;
  PFN_vkGetImageMemoryRequirements get_image_memory_requirements = nullptr;
  PFN_vkBindImageMemory bind_image_memory = nullptr;
  PFN_vkCreateImageView create_image_view = nullptr;
  PFN_vkDestroyImageView destroy_image_view = nullptr;
  PFN_vkCreateSampler create_sampler = nullptr;
  PFN_vkDestroySampler destroy_sampler = nullptr;

  // Descriptors & pipeline layouts
  PFN_vkCreateDescriptorSetLayout create_descriptor_set_layout = nullptr;
  PFN_vkDestroyDescriptorSetLayout destroy_descriptor_set_layout = nullptr;
  PFN_vkCreatePipelineLayout create_pipeline_layout = nullptr;
  PFN_vkDestroyPipelineLayout destroy_pipeline_layout = nullptr;
  PFN_vkCreateDescriptorPool create_descriptor_pool = nullptr;
  PFN_vkDestroyDescriptorPool destroy_descriptor_pool = nullptr;
  PFN_vkResetDescriptorPool reset_descriptor_pool = nullptr;
  PFN_vkAllocateDescriptorSets allocate_descriptor_sets = nullptr;
  PFN_vkUpdateDescriptorSets update_descriptor_sets = nullptr;

  // Command buffer recording
  PFN_vkCmdBeginRenderPass cmd_begin_render_pass = nullptr;
  PFN_vkCmdEndRenderPass cmd_end_render_pass = nullptr;
  PFN_vkCmdBindPipeline cmd_bind_pipeline = nullptr;
  PFN_vkCmdSetViewport cmd_set_viewport = nullptr;
  PFN_vkCmdSetScissor cmd_set_scissor = nullptr;
  PFN_vkCmdBindVertexBuffers cmd_bind_vertex_buffers = nullptr;
  PFN_vkCmdBindIndexBuffer cmd_bind_index_buffer = nullptr;
  PFN_vkCmdClearAttachments cmd_clear_attachments = nullptr;
  PFN_vkCmdDraw cmd_draw = nullptr;
  PFN_vkCmdDrawIndexed cmd_draw_indexed = nullptr;
  PFN_vkCmdBindDescriptorSets cmd_bind_descriptor_sets = nullptr;
  PFN_vkCmdPushConstants cmd_push_constants = nullptr;
  PFN_vkCmdPipelineBarrier cmd_pipeline_barrier = nullptr;
  PFN_vkCmdCopyBufferToImage cmd_copy_buffer_to_image = nullptr;
  PFN_vkCmdBlitImage cmd_blit_image = nullptr;

  // Pipeline cache persistence
  PFN_vkCreatePipelineCache create_pipeline_cache = nullptr;
  PFN_vkDestroyPipelineCache destroy_pipeline_cache = nullptr;
  PFN_vkGetPipelineCacheData get_pipeline_cache_data = nullptr;

  // Swapchain, command pools & sync (presenter)
  PFN_vkCreateCommandPool create_command_pool = nullptr;
  PFN_vkDestroyCommandPool destroy_command_pool = nullptr;
  PFN_vkResetCommandPool reset_command_pool = nullptr;
  PFN_vkAllocateCommandBuffers allocate_command_buffers = nullptr;
  PFN_vkBeginCommandBuffer begin_command_buffer = nullptr;
  PFN_vkEndCommandBuffer end_command_buffer = nullptr;
  PFN_vkQueueSubmit queue_submit = nullptr;
  PFN_vkCreateFence create_fence = nullptr;
  PFN_vkDestroyFence destroy_fence = nullptr;
  PFN_vkWaitForFences wait_for_fences = nullptr;
  PFN_vkResetFences reset_fences = nullptr;
  PFN_vkCreateSemaphore create_semaphore = nullptr;
  PFN_vkDestroySemaphore destroy_semaphore = nullptr;
  PFN_vkCreateSwapchainKHR create_swapchain_khr = nullptr;
  PFN_vkDestroySwapchainKHR destroy_swapchain_khr = nullptr;
  PFN_vkGetSwapchainImagesKHR get_swapchain_images_khr = nullptr;
  PFN_vkAcquireNextImageKHR acquire_next_image_khr = nullptr;
  PFN_vkQueuePresentKHR queue_present_khr = nullptr;

  // Loads all device-level functions dynamically from any VkDevice (system or Turnip).
  void LoadFromDevice(VkDevice device, PFN_vkGetDeviceProcAddr gdpa,
                      PFN_vkGetPhysicalDeviceMemoryProperties get_mem_props = nullptr);

  // Loads instance-level helper + device-level functions via vkGetInstanceProcAddr.
  void LoadFromInstanceAndDevice(VkInstance instance, VkDevice device,
                                 PFN_vkGetInstanceProcAddr gipa);

  // Returns how many required function pointers are still null.
  uint32_t MissingCount() const;
  uint32_t MissingPresenterCount() const;
  bool IsComplete() const { return MissingCount() == 0; }
};
#else
// Portable stub so host builds without Vulkan headers share the exact same type name.
struct VkDispatch {
  uint32_t MissingCount() const { return 0; }
  bool IsComplete() const { return true; }
};
#endif

}  // namespace mcla::d3d9_vk
