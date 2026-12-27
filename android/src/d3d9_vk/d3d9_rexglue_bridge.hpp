#pragma once
// Live ReXGlue <-> mcla_d3d9_vk bridge.
// Provides C-ABI hooks invoked directly by ReXGlue's patched Vulkan renderer:
//   - TaaUpscaleDecide() -> MclaD3D9Vk_RexGlueShouldForceScaleOnly()
//   - VulkanShader::GetOrCreateShaderModule() -> MclaD3D9Vk_RexGlueOnShaderTranslated()
//   - VulkanCommandProcessor::IssueDraw() -> MclaD3D9Vk_RexGlueOnDraw()
//   - VulkanCommandProcessor::IssueSwap() -> MclaD3D9Vk_RexGlueOnPresent()
//   - BCn fallback helper -> MclaD3D9Vk_RexGlueDecodeBcn()

#include <cstdint>
#include <string>

#if defined(__GNUC__) || defined(__clang__)
#define MCLA_D3D9VK_EXPORT __attribute__((visibility("default")))
#else
#define MCLA_D3D9VK_EXPORT
#endif

namespace mcla::d3d9_vk {

using PresentObserverFn = void (*)();
void SetRexGluePresentObserver(PresentObserverFn fn);

struct RexGlueBridgeSnapshot {
  uint64_t total_draws = 0;
  uint64_t msaa4_draws = 0;
  uint64_t presents = 0;
  uint64_t resolves = 0;
  uint64_t shaders_captured = 0;
  uint64_t shaders_valid_spirv = 0;
  uint64_t spirv_raw_bytes = 0;
  uint64_t spirv_mspv_bytes = 0;
  uint64_t scale_only_forced = 0;
  uint64_t last_vs_hash = 0;
  uint64_t last_ps_hash = 0;
  uint32_t last_width = 0;
  uint32_t last_height = 0;
  uint32_t last_msaa = 1;
};

RexGlueBridgeSnapshot GetRexGlueBridgeSnapshot();
void ResetRexGlueBridgeStats();
std::string FormatRexGlueBridgeSummary();

}  // namespace mcla::d3d9_vk

extern "C" {

// Returns 1 when scale_only dynamic resolution should remain active even on 2x/4x MSAA targets
// (prevents 27 FPS -> 1.35 FPS collapse on Mali/Adreno TBDR during menu/garage/world MSAA passes).
MCLA_D3D9VK_EXPORT int MclaD3D9Vk_RexGlueShouldForceScaleOnly(uint32_t target_percent,
                                                               uint32_t msaa_samples,
                                                               uint32_t surface_pitch);

// Captures live ReXGlue-translated SPIR-V modules into d3d9_vk's ShaderDiskCache + MSPV stats.
MCLA_D3D9VK_EXPORT void MclaD3D9Vk_RexGlueOnShaderTranslated(uint64_t shader_hash, uint8_t is_pixel,
                                                             const uint32_t* spirv_words,
                                                             uint32_t word_count);

// Lock-free per-draw hook called from VulkanCommandProcessor::IssueDraw.
MCLA_D3D9VK_EXPORT void MclaD3D9Vk_RexGlueOnDraw(uint64_t vs_hash, uint64_t ps_hash,
                                                 uint32_t rt0_fmt, uint32_t depth_fmt,
                                                 uint32_t width, uint32_t height,
                                                 uint32_t msaa_samples, uint32_t prim_type,
                                                 uint32_t vert_count, uint32_t used_tex_mask);

// Frame-boundary hooks called from VulkanCommandProcessor.
MCLA_D3D9VK_EXPORT void MclaD3D9Vk_RexGlueOnResolve(uint32_t dest_guest_addr, uint32_t width,
                                                    uint32_t height);
MCLA_D3D9VK_EXPORT void MclaD3D9Vk_RexGlueOnPresent();

// Software BCn -> RGBA8 decode entry point (format_id: 1=BC1, 2=BC2, 3=BC3, 5=BC5).
MCLA_D3D9VK_EXPORT int MclaD3D9Vk_RexGlueDecodeBcn(uint32_t format_id, const uint8_t* src,
                                                   uint32_t width, uint32_t height,
                                                   uint8_t* dst_rgba);

// Writes a compact one-line status summary into out_buf (guarantees strong link pull-in).
MCLA_D3D9VK_EXPORT uint32_t MclaD3D9Vk_RexGlueFormatSummary(char* out_buf, uint32_t buf_size);

}  // extern "C"
