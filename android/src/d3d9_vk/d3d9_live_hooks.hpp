#pragma once
// Drop-in zero-risk shadow-capture harness for default.xex grcDevice/D3D9 wrappers.
// Defaults to OFF (zero overhead, zero behavior change) until explicitly armed.

#include <atomic>
#include <cstdint>
#include <string>

#include "d3d9_runtime_bridge.hpp"

namespace mcla::d3d9_vk::live_hooks {

// Enables or disables live shadow-capture interception (default: false).
void SetShadowEnabled(bool enabled);
bool IsShadowEnabled();

// Single-line drop-in hooks matching verified default.xex entry points:
//   sub_82178430: Hook_SetVertexDecl(base, size, grc_decl_va)
//   sub_821795F8: Hook_DrawPrimitive(base, size, grc_prim, start_vertex, prim_count)
//   sub_82179588: Hook_DrawIndexedPrimitive(base, size, grc_prim, start_index, prim_count)
//   sub_82177B80: Hook_SetViewport(base, size, vp_va)
//   sub_8241C7C0: Hook_EndSceneResolve(dest_rt_va)
void Hook_SetVertexDecl(const uint8_t* guest_base, uint32_t guest_size, uint32_t grc_decl_va);
void Hook_DrawPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                        uint32_t grc_prim, uint32_t start_vertex, uint32_t prim_count);
void Hook_DrawIndexedPrimitive(const uint8_t* guest_base, uint32_t guest_size,
                               uint32_t grc_prim, uint32_t start_index, uint32_t prim_count);
void Hook_SetViewport(const uint8_t* guest_base, uint32_t guest_size, uint32_t vp_va);
void Hook_EndSceneResolve(uint32_t dest_rt_va);

// Ends the current frame, records telemetry, and resets per-frame state.
std::string FinishFrameAndFormatTelemetry();

}  // namespace mcla::d3d9_vk::live_hooks
