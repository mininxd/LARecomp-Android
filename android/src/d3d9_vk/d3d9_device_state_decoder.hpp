#pragma once
// Direct Xbox 360 IDirect3DDevice9 struct decoder from guest RAM (default.xex verified offsets).
// Eliminates Xenos PM4 register parsing (which currently consumes ~57% of draw CPU in driver_log.txt).

#include <cstdint>

#include "d3d9_hooks.hpp"
#include "d3d9_state.hpp"
#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

struct DecodedDeviceSnapshot {
  bool valid = false;
  uint64_t dirty_vs_consts = 0;   // dev + 0x00
  uint64_t dirty_ps_consts = 0;   // dev + 0x08
  uint64_t dirty_state_0 = 0;     // dev + 0x10 (bit 0x80000 = vertex decl)
  uint64_t dirty_state_1 = 0;     // dev + 0x18
  uint64_t dirty_state_2 = 0;     // dev + 0x20
  uint32_t ring_write_ptr = 0;    // dev + 0x30
  uint32_t ring_write_limit = 0;  // dev + 0x38
  uint8_t pending_flags = 0;      // dev + 0x2ABC
  uint32_t vertex_decl_ptr = 0;   // dev + 0x2E2C
  uint32_t color_rt0_ptr = 0;     // dev + 0x3098 (falls back to +0x30A8)
  uint32_t default_rt0_ptr = 0;   // dev + 0x30A8
  uint32_t flush_state = 0;       // dev + 0x31B0
  D3D9Viewport viewport{};        // dev + 0x3168..0x317C (6 big-endian floats)
};

// Reads 64-bit big-endian value from guest memory.
uint64_t ReadBe64(const uint8_t* mem, uint32_t offset);

// Decodes live IDirect3DDevice9 struct fields directly from guest RAM using verified offsets.
DecodedDeviceSnapshot DecodeGuestDevice(const GuestMemoryView& mem, uint32_t device_va);

// Applies dirty device snapshot fields onto host D3D9State (only touching changed state).
void ApplyDeviceSnapshotToState(const DecodedDeviceSnapshot& snap, D3D9State& state);

}  // namespace mcla::d3d9_vk
