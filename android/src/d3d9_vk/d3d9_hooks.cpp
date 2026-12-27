#include "d3d9_hooks.hpp"

namespace mcla::d3d9_vk {

uint32_t ComputePrimVertexCount(D3D9PrimitiveType prim, uint32_t prim_count) {
  switch (prim) {
    case D3D9PrimitiveType::kPointList:
      return prim_count;
    case D3D9PrimitiveType::kLineList:
      return prim_count * 2u;
    case D3D9PrimitiveType::kLineStrip:
      return prim_count + 1u;
    case D3D9PrimitiveType::kTriangleList:
      return prim_count * 3u;
    case D3D9PrimitiveType::kTriangleFan:
    case D3D9PrimitiveType::kTriangleStrip:
      return prim_count + 2u;
    case D3D9PrimitiveType::kQuadList:
      return prim_count * 4u;
    case D3D9PrimitiveType::kQuadStrip:
      return prim_count * 2u + 2u;
    case D3D9PrimitiveType::kRectangleList:
      return prim_count * 3u;
    default:
      return prim_count * 3u;
  }
}

D3D9HookBridge::D3D9HookBridge(D3D9CmdQueue& queue, VertexDeclCache& vdecl_cache)
    : queue_(queue), vdecl_cache_(vdecl_cache) {}

void D3D9HookBridge::OnGrcSetVertexDecl(const GuestMemoryView& mem, uint32_t grc_decl_va) {
  if (grc_decl_va == 0) return;
  if (grc_decl_va == cached_grc_decl_va_) {
    ++stats_.skipped_duplicate_decl;
    return;
  }
  cached_grc_decl_va_ = grc_decl_va;

  uint32_t off = 0;
  uint32_t d3d_decl_va = grc_decl_va;
  if (mem.Translate(grc_decl_va, 4u, off)) {
    d3d_decl_va = ReadBe32(mem.base, off);
  }
  OnD3DSetVertexDecl(d3d_decl_va);
}

void D3D9HookBridge::OnD3DSetVertexDecl(uint32_t d3d_decl_va, const GuestMemoryView* mem,
                                        uint32_t elements_va) {
  ++stats_.set_vertex_decl;
  if (mem && elements_va != 0) {
    uint32_t off = 0;
    if (mem->Translate(elements_va, 12u, off)) {
      vdecl_cache_.GetOrDecode(mem->base, mem->size, off);
    }
  }
  queue_.SetVertexDecl(d3d_decl_va);
}

D3D9PrimitiveType D3D9HookBridge::ResolveGrcPrim(const GuestMemoryView& mem, uint32_t grc_prim,
                                                 uint32_t prim_count,
                                                 uint32_t& out_vert_count) const {
  uint32_t xenos_prim_val = grc_prim;
  uint32_t remap_off = 0;
  if (mem.Translate(hook_globals::kGrcPrimRemapTable + grc_prim * 4u, 4u, remap_off)) {
    xenos_prim_val = ReadBe32(mem.base, remap_off);
  }
  const auto prim = static_cast<D3D9PrimitiveType>(xenos_prim_val);

  uint32_t tbl_off = 0;
  if (mem.Translate(hook_globals::kPrimVertexCountTable + xenos_prim_val * 8u, 8u, tbl_off)) {
    const uint32_t mul = ReadBe32(mem.base, tbl_off + 0u);
    const uint32_t add = ReadBe32(mem.base, tbl_off + 4u);
    out_vert_count = prim_count * mul + add;
  } else {
    out_vert_count = ComputePrimVertexCount(prim, prim_count);
  }
  return prim;
}

void D3D9HookBridge::OnGrcDrawPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                        uint32_t start_vertex, uint32_t prim_count) {
  ++stats_.draw_primitive;
  uint32_t vertex_count = 0;
  const D3D9PrimitiveType prim = ResolveGrcPrim(mem, grc_prim, prim_count, vertex_count);
  queue_.DrawPrimitive(prim, start_vertex, vertex_count);
}

void D3D9HookBridge::OnGrcDrawIndexedPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                                               uint32_t start_index, uint32_t prim_count,
                                               int32_t base_vertex) {
  ++stats_.draw_indexed_primitive;
  uint32_t index_count = 0;
  const D3D9PrimitiveType prim = ResolveGrcPrim(mem, grc_prim, prim_count, index_count);
  queue_.DrawIndexedPrimitive(prim, base_vertex, start_index, index_count);
}

void D3D9HookBridge::OnD3DSetViewport(const GuestMemoryView& mem, uint32_t vp_va) {
  ++stats_.set_viewport;
  uint32_t vp_off = 0;
  if (!mem.Translate(vp_va, 24u, vp_off)) return;

  D3D9Viewport vp{
      ReadBeFloat(mem.base, vp_off + 0x00u),
      ReadBeFloat(mem.base, vp_off + 0x04u),
      ReadBeFloat(mem.base, vp_off + 0x08u),
      ReadBeFloat(mem.base, vp_off + 0x0Cu),
      ReadBeFloat(mem.base, vp_off + 0x10u),
      ReadBeFloat(mem.base, vp_off + 0x14u),
  };

  uint32_t flag_off = 0;
  uint32_t scale_off = 0;
  if (mem.Translate(hook_globals::kViewportFlipFlagAddr, 4u, flag_off) &&
      ReadBe32(mem.base, flag_off) == hook_globals::kViewportFlipMagic &&
      mem.Translate(hook_globals::kViewportFlipScaleAddr, 4u, scale_off)) {
    const float f0 = ReadBeFloat(mem.base, scale_off);
    vp.min_z = f0 - vp.min_z;
    vp.max_z = f0 - vp.max_z;
  }

  queue_.SetViewport(vp);
}

void D3D9HookBridge::OnD3DEndSceneOrResolve(uint32_t dest_rt_va) {
  ++stats_.end_scene_resolve;
  queue_.Resolve(dest_rt_va);
}

}  // namespace mcla::d3d9_vk
