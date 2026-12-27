#include "d3d9_intercept_table.hpp"

namespace mcla::d3d9_vk {

namespace {
constexpr InterceptEntry kTable[] = {
    {guest_addrs::kGrcSetVertexDecl, guest_addrs::kD3DSetVertexDecl, 18,
     InterceptRole::kSetVertexDecl, "grcDevice::SetVertexDeclaration", true},
    {0x821795F8u, 0x8241D230u, 7,
     InterceptRole::kDrawPrimitive, "grcDevice::DrawPrimitive", true},
    {guest_addrs::kGrcReleaseResource, 0x824221D8u, 6,
     InterceptRole::kReleaseResource, "grcDevice::ReleaseResource", true},
    {guest_addrs::kGrcSetViewport, guest_addrs::kD3DSetViewport, 5,
     InterceptRole::kSetViewport, "grcDevice::SetViewport", true},
    {0x82179588u, 0x8241D620u, 5,
     InterceptRole::kDrawIndexedPrimitive, "grcDevice::DrawIndexedPrimitive", true},
    {guest_addrs::kGrcBeginTiling, 0u, 3,
     InterceptRole::kBeginTiledRendering, "grcDevice::BeginTiledRendering", true},
    {guest_addrs::kD3DFlushRing, 0u, 0,
     InterceptRole::kFlushRing, "IDirect3DDevice9::FlushRing", true},
    {guest_addrs::kD3DEndSceneOrResolve, 0u, 0,
     InterceptRole::kEndSceneResolve, "IDirect3DDevice9::EndSceneOrResolve", true},
};
}  // namespace

const InterceptEntry* GetInterceptTable(size_t& out_count) {
  out_count = sizeof(kTable) / sizeof(kTable[0]);
  return kTable;
}

const InterceptEntry* FindInterceptByAddr(uint32_t guest_addr) {
  for (const auto& e : kTable) {
    if (e.guest_addr == guest_addr || e.direct_target_addr == guest_addr) {
      return &e;
    }
  }
  return nullptr;
}

}  // namespace mcla::d3d9_vk
