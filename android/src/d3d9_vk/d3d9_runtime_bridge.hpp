#pragma once
// Thread-safe runtime coordinator tying every d3d9_vk subsystem together:
//   Guest grcDevice/D3D9 hooks -> D3D9HookBridge -> D3D9CmdQueue
//   -> ShaderDiskCache / Xenos->SPIR-V -> DescriptorManager / UploadRing
//   -> RenderPassCache / FramebufferCache / PipelinePool -> VkBackend (via VkDispatch)
//
// Zero edits to existing boolean switches (perf_options.cpp / mcla_app.cpp).
// Compatible with both system Vulkan (Mali/Xclipse/PowerVR/Adreno) and custom Turnip loaders.

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_descriptors.hpp"
#include "d3d9_frame_graph.hpp"
#include "d3d9_hooks.hpp"
#include "d3d9_image_pool.hpp"
#include "d3d9_shader_cache.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_backend.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_resources.hpp"
#include "d3d9_vk_shader_pipeline.hpp"
#include "d3d9_xenos_spirv.hpp"

namespace mcla::d3d9_vk {

enum class BridgeMode : uint8_t {
  kDisabled = 0,
  kShadowCapture = 1,  // Records/validates D3D9 commands & stats without taking over presents.
  kActiveVulkan = 2,   // Replays recorded command queue through Vulkan 1.1 backend.
};

struct RuntimeStats {
  BridgeMode mode = BridgeMode::kDisabled;
  uint64_t frames_presented = 0;
  uint64_t submitted_draws = 0;
  uint64_t skipped_state_cmds = 0;
  uint64_t render_passes = 0;
  uint64_t dont_care_passes = 0;
  uint64_t coalesced_passes = 0;
  uint64_t resolves = 0;
  uint64_t vdecl_cached = 0;
  uint64_t shader_disk_entries = 0;
  uint64_t hook_set_vdecl = 0;
  uint64_t hook_draw_prim = 0;
  uint64_t hook_draw_indexed = 0;
  uint64_t hook_set_viewport = 0;
  uint64_t hook_end_scene = 0;
  uint64_t hook_skipped_decl = 0;
  uint32_t vk_dispatch_missing = 0;
};

class D3D9VulkanRuntime {
 public:
  D3D9VulkanRuntime();
  ~D3D9VulkanRuntime();

  D3D9VulkanRuntime(const D3D9VulkanRuntime&) = delete;
  D3D9VulkanRuntime& operator=(const D3D9VulkanRuntime&) = delete;

  void SetMode(BridgeMode mode);
  BridgeMode mode() const;

  void SetShaderCachePath(std::string path);
  bool LoadShaderCache();
  bool SaveShaderCache() const;

#ifdef D3D9_VK_HAS_VULKAN
  // Attaches a live Vulkan 1.1 device using VK_NO_PROTOTYPES dynamic dispatch.
  bool AttachVulkanDevice(VkInstance instance, VkDevice device, VkPhysicalDevice phys_device,
                          PFN_vkGetInstanceProcAddr gipa, size_t upload_ring_bytes = 8u * 1024u * 1024u);
  void DetachVulkanDevice();
  bool ReplayFrame(VkCommandBuffer cmd);
#endif

  // Translates and caches a Xenos shader into SPIR-V (and VkShaderModule when attached).
  bool RegisterXenosShader(uint64_t hash, ShaderStage stage,
                           const uint32_t* ucode_dwords, size_t dword_count,
                           XenosTranslateResult* out_info = nullptr);

  // Compiles an entire big-endian Xbox 360 ShaderContainer (0x102A1100) into SPIR-V + VkShaderModule.
  bool RegisterShaderContainer(const uint8_t* container_be, size_t container_size,
                               const XenosTranslateOptions& opts = {},
                               CompiledXenosShader* out_compiled = nullptr);

  // Verified default.xex hook entry points.
  void OnGrcSetVertexDecl(const GuestMemoryView& mem, uint32_t grc_decl_va);
  void OnGrcDrawPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                          uint32_t start_vertex, uint32_t prim_count);
  void OnGrcDrawIndexedPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                 uint32_t start_index, uint32_t prim_count,
                                 int32_t base_vertex = 0);
  void OnD3DSetViewport(const GuestMemoryView& mem, uint32_t vp_va);
  void OnD3DEndSceneOrResolve(uint32_t dest_rt_va);
  void OnPresent();

  // Direct test/diagnostic accessors.
  void BeginFrame(uint32_t frame_index);
  RuntimeStats GetStats() const;
  void ResetFrameQueue();

 private:
  mutable std::mutex mutex_;
  BridgeMode mode_ = BridgeMode::kDisabled;
  std::string shader_cache_path_;
  uint64_t frames_presented_ = 0;
  uint32_t frame_index_ = 0;

  VkDispatch dispatch_{};
  D3D9CmdQueue queue_{};
  VertexDeclCache vdecl_cache_{};
  ShaderDiskCache disk_cache_{};
  D3D9HookBridge hook_bridge_;

#ifdef D3D9_VK_HAS_VULKAN
  VkDevice vk_device_ = VK_NULL_HANDLE;
  VkPhysicalDevice vk_phys_device_ = VK_NULL_HANDLE;
  std::unique_ptr<VkRenderPassCache> rp_cache_;
  std::unique_ptr<VkFramebufferCache> fb_cache_;
  std::unique_ptr<VkPipelinePool> pipeline_pool_;
  std::unique_ptr<VkUploadRing> upload_ring_;
  std::unique_ptr<VkDescriptorManager> desc_mgr_;
  std::unique_ptr<VkShaderModuleCache> shader_cache_;
  std::unique_ptr<VkImagePool> image_pool_;
  std::unique_ptr<VkSamplerCache> sampler_cache_;
#endif
  FrameGraphCompiler frame_graph_{};
};

// Global singleton accessor for runtime hook wiring.
D3D9VulkanRuntime& GetRuntime();

}  // namespace mcla::d3d9_vk

// C-ABI entry points matching verified default.xex grcDevice/D3D9 hooks.
extern "C" {
void MclaD3D9Vk_SetMode(uint32_t mode);
void MclaD3D9Vk_SetVertexDecl(const uint8_t* guest_base, uint32_t guest_size,
                              uint32_t base_va, uint32_t grc_decl_va);
void MclaD3D9Vk_DrawPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                              uint32_t base_va, uint32_t grc_prim,
                              uint32_t start_vertex, uint32_t prim_count);
void MclaD3D9Vk_DrawIndexedPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                                     uint32_t base_va, uint32_t grc_prim,
                                     uint32_t start_index, uint32_t prim_count,
                                     int32_t base_vertex);
void MclaD3D9Vk_SetViewport(const uint8_t* guest_base, uint32_t guest_size,
                            uint32_t base_va, uint32_t vp_va);
void MclaD3D9Vk_EndSceneResolve(uint32_t dest_rt_va);
void MclaD3D9Vk_Present();
}
