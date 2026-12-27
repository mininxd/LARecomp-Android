#pragma once
// Verified default.xex grcDevice / IDirect3DDevice9 HLE hook bridge (mc3dr-style).
// Calling conventions verified directly against la/android/generated/default/*.cpp:
//   - 0x82178430 (sub_82178430): SetVertexDeclaration(grc_decl*) -> sub_82417E88(dev, *(u32*)grc_decl)
//   - 0x821795F8 (sub_821795F8): DrawPrimitive wrapper -> sub_8241D230(dev, xenos_prim, start_vtx, vtx_count)
//   - 0x82179588 (sub_82179588): DrawIndexedPrimitive wrapper -> sub_8241D620(dev, xenos_prim, 0, start_idx, idx_count)
//   - 0x82177B80 (sub_82177B80): SetViewport wrapper -> sub_82416540(dev, vp*) (flips Z if 0x827D42AC == 0x1A220197)
//   - 0x8241C7C0 (sub_8241C7C0): EndScene / Resolve -> flush + resolve active target

#include <cstdint>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_types.hpp"
#include "d3d9_vdecl.hpp"

namespace mcla::d3d9_vk {

// Verified MCLA global table addresses from disassembly of sub_821795F8 / sub_82179588 / sub_82177B80.
namespace hook_globals {
constexpr uint32_t kGrcPrimRemapTable = 0x827D4310u;  // uint32_t[grc_prim] -> Xenos D3D9PrimitiveType
constexpr uint32_t kPrimVertexCountTable = 0x82000BF8u;  // struct { u32 mul; u32 add; }[xenos_prim]
constexpr uint32_t kViewportFlipFlagAddr = 0x827D42ACu;  // == 0x1A220197 enables Z inversion
constexpr uint32_t kViewportFlipMagic = 0x1A220197u;
constexpr uint32_t kViewportFlipScaleAddr = 0x82001D14u;  // float f0 (7444 + 0x82000000)

// Verified IDirect3DDevice9 extra offsets from sub_824194C0 / sub_82417E88 / sub_8241C7C0.
constexpr uint32_t kDevColorRT0 = 0x3098u;          // 12440
constexpr uint32_t kDevDefaultRT0 = 0x30A8u;        // 12456
constexpr uint32_t kDevEndSceneFlag = 0x31B0u;      // 12720
constexpr uint64_t kDirtyVertexDeclBit = 0x80000ULL;
}  // namespace hook_globals

struct HookStats {
  uint64_t set_vertex_decl = 0;
  uint64_t set_viewport = 0;
  uint64_t draw_primitive = 0;
  uint64_t draw_indexed_primitive = 0;
  uint64_t end_scene_resolve = 0;
  uint64_t clear_calls = 0;
  uint64_t skipped_duplicate_decl = 0;
};

struct GuestMemoryView {
  const uint8_t* base = nullptr;
  uint32_t size = 0;
  uint32_t base_va = 0x82000000u;

  bool Translate(uint32_t va, uint32_t byte_len, uint32_t& out_offset) const {
    if (!base || va < base_va) return false;
    const uint64_t off = uint64_t(va) - uint64_t(base_va);
    if (off + byte_len > size) return false;
    out_offset = static_cast<uint32_t>(off);
    return true;
  }
};

// Computes vertex/index count from primitive type and primitive count (matches 0x82000BF8 table).
uint32_t ComputePrimVertexCount(D3D9PrimitiveType prim, uint32_t prim_count);

// HLE hook bridge routing verified default.xex D3D9 calls directly into D3D9CmdQueue.
class D3D9HookBridge {
 public:
  D3D9HookBridge(D3D9CmdQueue& queue, VertexDeclCache& vdecl_cache);

  // sub_82178430: r3 = grcVertexDeclaration* (loads *(u32*)(r3 + 0) -> IDirect3DVertexDeclaration9*).
  void OnGrcSetVertexDecl(const GuestMemoryView& mem, uint32_t grc_decl_va);

  // sub_82417E88: r3 = dev, r4 = IDirect3DVertexDeclaration9*.
  void OnD3DSetVertexDecl(uint32_t d3d_decl_va, const GuestMemoryView* mem = nullptr,
                          uint32_t elements_va = 0);

  // sub_821795F8 -> sub_8241D230: DrawPrimitive(xenos_prim, start_vertex, prim_count).
  void OnGrcDrawPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                          uint32_t start_vertex, uint32_t prim_count);

  // sub_82179588 -> sub_8241D620: DrawIndexedPrimitive(xenos_prim, base_vertex=0, start_index, prim_count).
  void OnGrcDrawIndexedPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                 uint32_t start_index, uint32_t prim_count,
                                 int32_t base_vertex = 0);

  // sub_82177B80 -> sub_82416540: SetViewport (honors Z-flip flag at 0x827D42AC).
  void OnD3DSetViewport(const GuestMemoryView& mem, uint32_t vp_va);

  // sub_8241C7C0: EndScene / Resolve.
  void OnD3DEndSceneOrResolve(uint32_t dest_rt_va);

  void ResetStats() {
    stats_ = {};
    cached_grc_decl_va_ = 0;
  }
  const HookStats& stats() const { return stats_; }

 private:
  D3D9PrimitiveType ResolveGrcPrim(const GuestMemoryView& mem, uint32_t grc_prim,
                                   uint32_t prim_count, uint32_t& out_vert_count) const;

  D3D9CmdQueue& queue_;
  VertexDeclCache& vdecl_cache_;
  HookStats stats_{};
  uint32_t cached_grc_decl_va_ = 0;
};

}  // namespace mcla::d3d9_vk
