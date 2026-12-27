#include "d3d9_runtime_bridge.hpp"

namespace mcla::d3d9_vk {

D3D9VulkanRuntime::D3D9VulkanRuntime() : hook_bridge_(queue_, vdecl_cache_) {}

D3D9VulkanRuntime::~D3D9VulkanRuntime() {
#ifdef D3D9_VK_HAS_VULKAN
  DetachVulkanDevice();
#endif
}

void D3D9VulkanRuntime::SetMode(BridgeMode mode) {
  std::lock_guard<std::mutex> lock(mutex_);
  mode_ = mode;
}

BridgeMode D3D9VulkanRuntime::mode() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return mode_;
}

void D3D9VulkanRuntime::SetShaderCachePath(std::string path) {
  std::lock_guard<std::mutex> lock(mutex_);
  shader_cache_path_ = std::move(path);
}

bool D3D9VulkanRuntime::LoadShaderCache() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (shader_cache_path_.empty()) return false;
  return disk_cache_.LoadFromFile(shader_cache_path_);
}

bool D3D9VulkanRuntime::SaveShaderCache() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (shader_cache_path_.empty()) return false;
  return disk_cache_.SaveToFile(shader_cache_path_);
}

#ifdef D3D9_VK_HAS_VULKAN
bool D3D9VulkanRuntime::AttachVulkanDevice(VkInstance instance, VkDevice device,
                                           VkPhysicalDevice phys_device,
                                           PFN_vkGetInstanceProcAddr gipa,
                                           size_t upload_ring_bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!instance || !device || !phys_device || !gipa) return false;
  dispatch_.LoadFromInstanceAndDevice(instance, device, gipa);
  if (!dispatch_.IsComplete()) return false;

  vk_device_ = device;
  vk_phys_device_ = phys_device;
  rp_cache_ = std::make_unique<VkRenderPassCache>(device, &dispatch_);
  fb_cache_ = std::make_unique<VkFramebufferCache>(device, &dispatch_);
  pipeline_pool_ = std::make_unique<VkPipelinePool>(device, &dispatch_);
  upload_ring_ = std::make_unique<VkUploadRing>(
      device, phys_device, &dispatch_, upload_ring_bytes,
      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
          VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
      3u);
  desc_mgr_ = std::make_unique<VkDescriptorManager>(device, &dispatch_, 3u, 2048u);
  shader_cache_ = std::make_unique<VkShaderModuleCache>(device, &dispatch_, disk_cache_);
  image_pool_ = std::make_unique<VkImagePool>(device, phys_device, &dispatch_, false);
  sampler_cache_ = std::make_unique<VkSamplerCache>(device, &dispatch_);
  return true;
}

void D3D9VulkanRuntime::DetachVulkanDevice() {
  std::lock_guard<std::mutex> lock(mutex_);
  sampler_cache_.reset();
  image_pool_.reset();
  shader_cache_.reset();
  desc_mgr_.reset();
  upload_ring_.reset();
  pipeline_pool_.reset();
  fb_cache_.reset();
  rp_cache_.reset();
  vk_device_ = VK_NULL_HANDLE;
  vk_phys_device_ = VK_NULL_HANDLE;
  dispatch_ = {};
}

bool D3D9VulkanRuntime::ReplayFrame(VkCommandBuffer cmd) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!cmd || !vk_device_ || !rp_cache_ || !fb_cache_ || !pipeline_pool_) return false;
  frame_graph_.Compile(queue_);

  VkResourceProvider provider{};
  provider.get_render_pass = [this](const RenderTargetDesc& c0, const RenderTargetDesc& depth,
                                    bool dont_care) -> VkRenderPass {
    RenderPassKey key{};
    key.color0_vk_format = c0.valid() ? MapRenderTargetVkFormat(c0.format) : 0u;
    key.depth_vk_format = depth.valid() ? MapDepthTargetVkFormat(depth.format) : 0u;
    key.msaa_samples = c0.valid() ? c0.msaa_samples : 1u;
    key.load_op_dont_care = dont_care;
    key.transient_depth_discard = true;
    return rp_cache_->GetOrCreate(key);
  };
  VkBackend backend(std::move(provider), &dispatch_);
  backend.Replay(cmd, queue_);
  return true;
}
#endif

bool D3D9VulkanRuntime::RegisterXenosShader(uint64_t hash, ShaderStage stage,
                                            const uint32_t* ucode_dwords, size_t dword_count,
                                            XenosTranslateResult* out_info) {
  std::lock_guard<std::mutex> lock(mutex_);
  XenosTranslateResult res{};
  if (!TranslateXenosToSpirv(ucode_dwords, dword_count, stage, res)) {
    return false;
  }
  const ShaderKey key{hash, stage};
  if (!disk_cache_.Insert(key, res.spirv)) {
    return false;
  }
#ifdef D3D9_VK_HAS_VULKAN
  if (shader_cache_) {
    shader_cache_->CreateFromSpirv(key, res.spirv.data(), res.spirv.size());
  }
#endif
  if (out_info) {
    *out_info = std::move(res);
  }
  return true;
}

bool D3D9VulkanRuntime::RegisterShaderContainer(const uint8_t* container_be, size_t container_size,
                                                const XenosTranslateOptions& opts,
                                                CompiledXenosShader* out_compiled) {
  std::lock_guard<std::mutex> lock(mutex_);
  CompiledXenosShader comp{};
  if (!CompileShaderContainerToSpirv(container_be, container_size, opts, comp)) {
    return false;
  }
  ApplyShaderDefaultsToState(comp, queue_.state());
  const ShaderKey key{comp.hash64, comp.stage};
  if (!disk_cache_.Insert(key, comp.spirv_result.spirv)) {
    return false;
  }
#ifdef D3D9_VK_HAS_VULKAN
  if (shader_cache_) {
    shader_cache_->CreateFromSpirv(key, comp.spirv_result.spirv.data(),
                                 comp.spirv_result.spirv.size());
  }
#endif
  if (out_compiled) {
    *out_compiled = std::move(comp);
  }
  return true;
}

void D3D9VulkanRuntime::OnGrcSetVertexDecl(const GuestMemoryView& mem, uint32_t grc_decl_va) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  hook_bridge_.OnGrcSetVertexDecl(mem, grc_decl_va);
}

void D3D9VulkanRuntime::OnGrcDrawPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                           uint32_t start_vertex, uint32_t prim_count) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  hook_bridge_.OnGrcDrawPrimitive(mem, grc_prim, start_vertex, prim_count);
}

void D3D9VulkanRuntime::OnGrcDrawIndexedPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                                  uint32_t start_index, uint32_t prim_count,
                                                  int32_t base_vertex) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  hook_bridge_.OnGrcDrawIndexedPrimitive(mem, grc_prim, start_index, prim_count, base_vertex);
}

void D3D9VulkanRuntime::OnD3DSetViewport(const GuestMemoryView& mem, uint32_t vp_va) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  hook_bridge_.OnD3DSetViewport(mem, vp_va);
}

void D3D9VulkanRuntime::OnD3DEndSceneOrResolve(uint32_t dest_rt_va) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  hook_bridge_.OnD3DEndSceneOrResolve(dest_rt_va);
}

void D3D9VulkanRuntime::OnPresent() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ == BridgeMode::kDisabled) return;
  queue_.Present();
  ++frames_presented_;
}

void D3D9VulkanRuntime::BeginFrame(uint32_t frame_index) {
  std::lock_guard<std::mutex> lock(mutex_);
  frame_index_ = frame_index;
  queue_.Reset();
#ifdef D3D9_VK_HAS_VULKAN
  if (upload_ring_ && upload_ring_->ready()) upload_ring_->BeginFrame(frame_index_);
  if (desc_mgr_) desc_mgr_->BeginFrame(frame_index_);
#endif
}

void D3D9VulkanRuntime::ResetFrameQueue() {
  std::lock_guard<std::mutex> lock(mutex_);
  queue_.Reset();
}

RuntimeStats D3D9VulkanRuntime::GetStats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  const QueueStats& qs = queue_.stats();
  const HookStats& hs = hook_bridge_.stats();
  return RuntimeStats{
      mode_,
      frames_presented_,
      qs.submitted_draws,
      qs.skipped_state_cmds,
      qs.render_passes,
      qs.dont_care_passes,
      qs.coalesced_passes,
      qs.resolves,
      vdecl_cache_.size(),
      disk_cache_.size(),
      hs.set_vertex_decl,
      hs.draw_primitive,
      hs.draw_indexed_primitive,
      hs.set_viewport,
      hs.end_scene_resolve,
      hs.skipped_duplicate_decl,
      dispatch_.MissingCount(),
  };
}

D3D9VulkanRuntime& GetRuntime() {
  static D3D9VulkanRuntime g_runtime;
  return g_runtime;
}

}  // namespace mcla::d3d9_vk

extern "C" {

void MclaD3D9Vk_SetMode(uint32_t mode) {
  mcla::d3d9_vk::GetRuntime().SetMode(static_cast<mcla::d3d9_vk::BridgeMode>(mode));
}

void MclaD3D9Vk_SetVertexDecl(const uint8_t* guest_base, uint32_t guest_size,
                              uint32_t base_va, uint32_t grc_decl_va) {
  mcla::d3d9_vk::GuestMemoryView mv{guest_base, guest_size, base_va};
  mcla::d3d9_vk::GetRuntime().OnGrcSetVertexDecl(mv, grc_decl_va);
}

void MclaD3D9Vk_DrawPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                              uint32_t base_va, uint32_t grc_prim,
                              uint32_t start_vertex, uint32_t prim_count) {
  mcla::d3d9_vk::GuestMemoryView mv{guest_base, guest_size, base_va};
  mcla::d3d9_vk::GetRuntime().OnGrcDrawPrimitive(mv, grc_prim, start_vertex, prim_count);
}

void MclaD3D9Vk_DrawIndexedPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                                     uint32_t base_va, uint32_t grc_prim,
                                     uint32_t start_index, uint32_t prim_count,
                                     int32_t base_vertex) {
  mcla::d3d9_vk::GuestMemoryView mv{guest_base, guest_size, base_va};
  mcla::d3d9_vk::GetRuntime().OnGrcDrawIndexedPrimitive(mv, grc_prim, start_index, prim_count,
                                                        base_vertex);
}

void MclaD3D9Vk_SetViewport(const uint8_t* guest_base, uint32_t guest_size,
                            uint32_t base_va, uint32_t vp_va) {
  mcla::d3d9_vk::GuestMemoryView mv{guest_base, guest_size, base_va};
  mcla::d3d9_vk::GetRuntime().OnD3DSetViewport(mv, vp_va);
}

void MclaD3D9Vk_EndSceneResolve(uint32_t dest_rt_va) {
  mcla::d3d9_vk::GetRuntime().OnD3DEndSceneOrResolve(dest_rt_va);
}

void MclaD3D9Vk_Present() {
  mcla::d3d9_vk::GetRuntime().OnPresent();
}

}  // extern "C"
