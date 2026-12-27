#include "d3d9_live_hooks.hpp"

#include "d3d9_guest_adapter.hpp"

namespace mcla::d3d9_vk::live_hooks {

namespace {
std::atomic<bool> g_shadow_enabled{false};
constexpr uint32_t kGuestBaseVa = 0x82000000u;
}  // namespace

void SetShadowEnabled(bool enabled) {
  g_shadow_enabled.store(enabled, std::memory_order_release);
  GetRuntime().SetMode(enabled ? BridgeMode::kShadowCapture : BridgeMode::kDisabled);
}

bool IsShadowEnabled() {
  return g_shadow_enabled.load(std::memory_order_acquire);
}

void Hook_SetVertexDecl(const uint8_t* guest_base, uint32_t guest_size, uint32_t grc_decl_va) {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return;
  MclaD3D9Vk_SetVertexDecl(guest_base, guest_size, kGuestBaseVa, grc_decl_va);
}

void Hook_DrawPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                        uint32_t grc_prim, uint32_t start_vertex, uint32_t prim_count) {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return;
  MclaD3D9Vk_DrawPrimitive(guest_base, guest_size, kGuestBaseVa, grc_prim, start_vertex, prim_count);
}

void Hook_DrawIndexedPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                               uint32_t grc_prim, uint32_t start_index, uint32_t prim_count) {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return;
  MclaD3D9Vk_DrawIndexedPrimitive(guest_base, guest_size, kGuestBaseVa, grc_prim,
                                  start_index, prim_count, 0);
}

void Hook_SetViewport(const uint8_t* guest_base, uint32_t guest_size, uint32_t vp_va) {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return;
  MclaD3D9Vk_SetViewport(guest_base, guest_size, kGuestBaseVa, vp_va);
}

void Hook_EndSceneResolve(uint32_t dest_rt_va) {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return;
  MclaD3D9Vk_EndSceneResolve(dest_rt_va);
}

std::string FinishFrameAndFormatTelemetry() {
  if (!g_shadow_enabled.load(std::memory_order_acquire)) return {};
  MclaD3D9Vk_Present();
  const RuntimeStats rt = GetRuntime().GetStats();
  FrameGraphStats empty_fg{};
  empty_fg.original_passes = static_cast<uint32_t>(rt.render_passes);
  empty_fg.active_passes = static_cast<uint32_t>(rt.render_passes);
  empty_fg.dont_care_load_passes = static_cast<uint32_t>(rt.dont_care_passes);
  const std::string line = FormatTelemetryLine(rt, empty_fg);
  GetRuntime().BeginFrame(static_cast<uint32_t>(rt.frames_presented));
  return line;
}

}  // namespace mcla::d3d9_vk::live_hooks
