#include "d3d9_vk_dispatch.hpp"

namespace mcla::d3d9_vk {

#ifdef D3D9_VK_HAS_VULKAN

namespace {
template <typename Fn>
void LoadDevFn(Fn& out, VkDevice device, PFN_vkGetDeviceProcAddr gdpa, const char* name) {
  out = (gdpa && device) ? reinterpret_cast<Fn>(gdpa(device, name)) : nullptr;
}
}  // namespace

void VkDispatch::LoadFromDevice(VkDevice device, PFN_vkGetDeviceProcAddr gdpa,
                                PFN_vkGetPhysicalDeviceMemoryProperties get_mem_props) {
  get_device_proc_addr = gdpa;
  get_physical_device_memory_properties = get_mem_props;

  LoadDevFn(create_render_pass, device, gdpa, "vkCreateRenderPass");
  LoadDevFn(destroy_render_pass, device, gdpa, "vkDestroyRenderPass");
  LoadDevFn(create_framebuffer, device, gdpa, "vkCreateFramebuffer");
  LoadDevFn(destroy_framebuffer, device, gdpa, "vkDestroyFramebuffer");

  LoadDevFn(create_graphics_pipelines, device, gdpa, "vkCreateGraphicsPipelines");
  LoadDevFn(destroy_pipeline, device, gdpa, "vkDestroyPipeline");
  LoadDevFn(create_shader_module, device, gdpa, "vkCreateShaderModule");
  LoadDevFn(destroy_shader_module, device, gdpa, "vkDestroyShaderModule");

  LoadDevFn(create_buffer, device, gdpa, "vkCreateBuffer");
  LoadDevFn(destroy_buffer, device, gdpa, "vkDestroyBuffer");
  LoadDevFn(get_buffer_memory_requirements, device, gdpa, "vkGetBufferMemoryRequirements");
  LoadDevFn(allocate_memory, device, gdpa, "vkAllocateMemory");
  LoadDevFn(free_memory, device, gdpa, "vkFreeMemory");
  LoadDevFn(bind_buffer_memory, device, gdpa, "vkBindBufferMemory");
  LoadDevFn(map_memory, device, gdpa, "vkMapMemory");
  LoadDevFn(unmap_memory, device, gdpa, "vkUnmapMemory");

  LoadDevFn(create_image, device, gdpa, "vkCreateImage");
  LoadDevFn(destroy_image, device, gdpa, "vkDestroyImage");
  LoadDevFn(get_image_memory_requirements, device, gdpa, "vkGetImageMemoryRequirements");
  LoadDevFn(bind_image_memory, device, gdpa, "vkBindImageMemory");
  LoadDevFn(create_image_view, device, gdpa, "vkCreateImageView");
  LoadDevFn(destroy_image_view, device, gdpa, "vkDestroyImageView");
  LoadDevFn(create_sampler, device, gdpa, "vkCreateSampler");
  LoadDevFn(destroy_sampler, device, gdpa, "vkDestroySampler");

  LoadDevFn(create_descriptor_set_layout, device, gdpa, "vkCreateDescriptorSetLayout");
  LoadDevFn(destroy_descriptor_set_layout, device, gdpa, "vkDestroyDescriptorSetLayout");
  LoadDevFn(create_pipeline_layout, device, gdpa, "vkCreatePipelineLayout");
  LoadDevFn(destroy_pipeline_layout, device, gdpa, "vkDestroyPipelineLayout");
  LoadDevFn(create_descriptor_pool, device, gdpa, "vkCreateDescriptorPool");
  LoadDevFn(destroy_descriptor_pool, device, gdpa, "vkDestroyDescriptorPool");
  LoadDevFn(reset_descriptor_pool, device, gdpa, "vkResetDescriptorPool");
  LoadDevFn(allocate_descriptor_sets, device, gdpa, "vkAllocateDescriptorSets");
  LoadDevFn(update_descriptor_sets, device, gdpa, "vkUpdateDescriptorSets");

  LoadDevFn(cmd_begin_render_pass, device, gdpa, "vkCmdBeginRenderPass");
  LoadDevFn(cmd_end_render_pass, device, gdpa, "vkCmdEndRenderPass");
  LoadDevFn(cmd_bind_pipeline, device, gdpa, "vkCmdBindPipeline");
  LoadDevFn(cmd_set_viewport, device, gdpa, "vkCmdSetViewport");
  LoadDevFn(cmd_set_scissor, device, gdpa, "vkCmdSetScissor");
  LoadDevFn(cmd_bind_vertex_buffers, device, gdpa, "vkCmdBindVertexBuffers");
  LoadDevFn(cmd_bind_index_buffer, device, gdpa, "vkCmdBindIndexBuffer");
  LoadDevFn(cmd_clear_attachments, device, gdpa, "vkCmdClearAttachments");
  LoadDevFn(cmd_draw, device, gdpa, "vkCmdDraw");
  LoadDevFn(cmd_draw_indexed, device, gdpa, "vkCmdDrawIndexed");
  LoadDevFn(cmd_bind_descriptor_sets, device, gdpa, "vkCmdBindDescriptorSets");
  LoadDevFn(cmd_push_constants, device, gdpa, "vkCmdPushConstants");
  LoadDevFn(cmd_pipeline_barrier, device, gdpa, "vkCmdPipelineBarrier");
  LoadDevFn(cmd_copy_buffer_to_image, device, gdpa, "vkCmdCopyBufferToImage");
  LoadDevFn(cmd_blit_image, device, gdpa, "vkCmdBlitImage");

  LoadDevFn(create_pipeline_cache, device, gdpa, "vkCreatePipelineCache");
  LoadDevFn(destroy_pipeline_cache, device, gdpa, "vkDestroyPipelineCache");
  LoadDevFn(get_pipeline_cache_data, device, gdpa, "vkGetPipelineCacheData");

  LoadDevFn(create_command_pool, device, gdpa, "vkCreateCommandPool");
  LoadDevFn(destroy_command_pool, device, gdpa, "vkDestroyCommandPool");
  LoadDevFn(reset_command_pool, device, gdpa, "vkResetCommandPool");
  LoadDevFn(allocate_command_buffers, device, gdpa, "vkAllocateCommandBuffers");
  LoadDevFn(begin_command_buffer, device, gdpa, "vkBeginCommandBuffer");
  LoadDevFn(end_command_buffer, device, gdpa, "vkEndCommandBuffer");
  LoadDevFn(queue_submit, device, gdpa, "vkQueueSubmit");
  LoadDevFn(create_fence, device, gdpa, "vkCreateFence");
  LoadDevFn(destroy_fence, device, gdpa, "vkDestroyFence");
  LoadDevFn(wait_for_fences, device, gdpa, "vkWaitForFences");
  LoadDevFn(reset_fences, device, gdpa, "vkResetFences");
  LoadDevFn(create_semaphore, device, gdpa, "vkCreateSemaphore");
  LoadDevFn(destroy_semaphore, device, gdpa, "vkDestroySemaphore");
  LoadDevFn(create_swapchain_khr, device, gdpa, "vkCreateSwapchainKHR");
  LoadDevFn(destroy_swapchain_khr, device, gdpa, "vkDestroySwapchainKHR");
  LoadDevFn(get_swapchain_images_khr, device, gdpa, "vkGetSwapchainImagesKHR");
  LoadDevFn(acquire_next_image_khr, device, gdpa, "vkAcquireNextImageKHR");
  LoadDevFn(queue_present_khr, device, gdpa, "vkQueuePresentKHR");
}

void VkDispatch::LoadFromInstanceAndDevice(VkInstance instance, VkDevice device,
                                           PFN_vkGetInstanceProcAddr gipa) {
  if (!gipa || !instance) return;
  auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
  auto get_mem = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
      gipa(instance, "vkGetPhysicalDeviceMemoryProperties"));
  LoadFromDevice(device, gdpa, get_mem);
}

uint32_t VkDispatch::MissingCount() const {
  uint32_t missing = 0;
  auto check = [&missing](const void* p) {
    if (!p) ++missing;
  };
  check(reinterpret_cast<const void*>(get_physical_device_memory_properties));
  check(reinterpret_cast<const void*>(create_render_pass));
  check(reinterpret_cast<const void*>(destroy_render_pass));
  check(reinterpret_cast<const void*>(create_framebuffer));
  check(reinterpret_cast<const void*>(destroy_framebuffer));
  check(reinterpret_cast<const void*>(create_graphics_pipelines));
  check(reinterpret_cast<const void*>(destroy_pipeline));
  check(reinterpret_cast<const void*>(create_shader_module));
  check(reinterpret_cast<const void*>(destroy_shader_module));
  check(reinterpret_cast<const void*>(create_buffer));
  check(reinterpret_cast<const void*>(destroy_buffer));
  check(reinterpret_cast<const void*>(get_buffer_memory_requirements));
  check(reinterpret_cast<const void*>(allocate_memory));
  check(reinterpret_cast<const void*>(free_memory));
  check(reinterpret_cast<const void*>(bind_buffer_memory));
  check(reinterpret_cast<const void*>(map_memory));
  check(reinterpret_cast<const void*>(unmap_memory));
  check(reinterpret_cast<const void*>(create_image));
  check(reinterpret_cast<const void*>(destroy_image));
  check(reinterpret_cast<const void*>(get_image_memory_requirements));
  check(reinterpret_cast<const void*>(bind_image_memory));
  check(reinterpret_cast<const void*>(create_image_view));
  check(reinterpret_cast<const void*>(destroy_image_view));
  check(reinterpret_cast<const void*>(create_sampler));
  check(reinterpret_cast<const void*>(destroy_sampler));
  check(reinterpret_cast<const void*>(create_descriptor_set_layout));
  check(reinterpret_cast<const void*>(destroy_descriptor_set_layout));
  check(reinterpret_cast<const void*>(create_pipeline_layout));
  check(reinterpret_cast<const void*>(destroy_pipeline_layout));
  check(reinterpret_cast<const void*>(create_descriptor_pool));
  check(reinterpret_cast<const void*>(destroy_descriptor_pool));
  check(reinterpret_cast<const void*>(reset_descriptor_pool));
  check(reinterpret_cast<const void*>(allocate_descriptor_sets));
  check(reinterpret_cast<const void*>(update_descriptor_sets));
  check(reinterpret_cast<const void*>(cmd_begin_render_pass));
  check(reinterpret_cast<const void*>(cmd_end_render_pass));
  check(reinterpret_cast<const void*>(cmd_bind_pipeline));
  check(reinterpret_cast<const void*>(cmd_set_viewport));
  check(reinterpret_cast<const void*>(cmd_set_scissor));
  check(reinterpret_cast<const void*>(cmd_bind_vertex_buffers));
  check(reinterpret_cast<const void*>(cmd_bind_index_buffer));
  check(reinterpret_cast<const void*>(cmd_clear_attachments));
  check(reinterpret_cast<const void*>(cmd_draw));
  check(reinterpret_cast<const void*>(cmd_draw_indexed));
  check(reinterpret_cast<const void*>(cmd_bind_descriptor_sets));
  check(reinterpret_cast<const void*>(cmd_push_constants));
  check(reinterpret_cast<const void*>(cmd_pipeline_barrier));
  check(reinterpret_cast<const void*>(cmd_copy_buffer_to_image));
  check(reinterpret_cast<const void*>(cmd_blit_image));
  return missing;
}

uint32_t VkDispatch::MissingPresenterCount() const {
  uint32_t missing = 0;
  auto check = [&missing](const void* p) {
    if (!p) ++missing;
  };
  check(reinterpret_cast<const void*>(create_command_pool));
  check(reinterpret_cast<const void*>(destroy_command_pool));
  check(reinterpret_cast<const void*>(reset_command_pool));
  check(reinterpret_cast<const void*>(allocate_command_buffers));
  check(reinterpret_cast<const void*>(begin_command_buffer));
  check(reinterpret_cast<const void*>(end_command_buffer));
  check(reinterpret_cast<const void*>(queue_submit));
  check(reinterpret_cast<const void*>(create_fence));
  check(reinterpret_cast<const void*>(destroy_fence));
  check(reinterpret_cast<const void*>(wait_for_fences));
  check(reinterpret_cast<const void*>(reset_fences));
  check(reinterpret_cast<const void*>(create_semaphore));
  check(reinterpret_cast<const void*>(destroy_semaphore));
  check(reinterpret_cast<const void*>(create_swapchain_khr));
  check(reinterpret_cast<const void*>(destroy_swapchain_khr));
  check(reinterpret_cast<const void*>(get_swapchain_images_khr));
  check(reinterpret_cast<const void*>(acquire_next_image_khr));
  check(reinterpret_cast<const void*>(queue_present_khr));
  return missing;
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
