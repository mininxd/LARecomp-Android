#include "d3d9_device_state_decoder.hpp"

namespace mcla::d3d9_vk {

uint64_t ReadBe64(const uint8_t* mem, uint32_t offset) {
  const uint64_t hi = ReadBe32(mem, offset);
  const uint64_t lo = ReadBe32(mem, offset + 4u);
  return (hi << 32) | lo;
}

DecodedDeviceSnapshot DecodeGuestDevice(const GuestMemoryView& mem, uint32_t device_va) {
  DecodedDeviceSnapshot out{};
  uint32_t base_off = 0;
  // Need up to offset 0x31B4 (flush state).
  if (!mem.Translate(device_va, 0x31B4u, base_off)) {
    return out;
  }
  const uint8_t* m = mem.base;
  out.valid = true;
  out.dirty_vs_consts = ReadBe64(m, base_off + 0x00u);
  out.dirty_ps_consts = ReadBe64(m, base_off + 0x08u);
  out.dirty_state_0 = ReadBe64(m, base_off + device_offsets::kDirtyFlags64);
  out.dirty_state_1 = ReadBe64(m, base_off + 0x18u);
  out.dirty_state_2 = ReadBe64(m, base_off + 0x20u);
  out.ring_write_ptr = ReadBe32(m, base_off + device_offsets::kRingWritePtr);
  out.ring_write_limit = ReadBe32(m, base_off + device_offsets::kRingWriteLimit);
  out.pending_flags = m[base_off + device_offsets::kPendingStateByte];
  out.vertex_decl_ptr = ReadBe32(m, base_off + device_offsets::kVertexDeclaration);
  out.color_rt0_ptr = ReadBe32(m, base_off + hook_globals::kDevColorRT0);
  out.default_rt0_ptr = ReadBe32(m, base_off + hook_globals::kDevDefaultRT0);
  out.flush_state = ReadBe32(m, base_off + hook_globals::kDevEndSceneFlag);
  out.viewport = DecodeViewportBe(m, base_off);
  return out;
}

void ApplyDeviceSnapshotToState(const DecodedDeviceSnapshot& snap, D3D9State& state) {
  if (!snap.valid) return;
  if (snap.vertex_decl_ptr != 0 && state.vertex_decl_guest != snap.vertex_decl_ptr) {
    state.vertex_decl_guest = snap.vertex_decl_ptr;
    state.dirty |= dirty_bits::kVertexDecl;
  }
  if (snap.viewport.width > 0.0f && snap.viewport.height > 0.0f &&
      state.viewport != snap.viewport) {
    state.viewport = snap.viewport;
    state.dirty |= dirty_bits::kViewport;
  }
}

}  // namespace mcla::d3d9_vk
