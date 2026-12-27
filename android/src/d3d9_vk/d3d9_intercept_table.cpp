#include "d3d9_intercept_table.hpp"

namespace mcla::d3d9_vk {

namespace {
constexpr InterceptEntry kTable[] = {
    {guest_addrs::kGrcSetVertexDecl, guest_addrs::kD3DSetVertexDecl, 18,
     InterceptRole::kSetVertexDecl, "grcDevice::SetVertexDeclaration", true},
    {0x821795F8u, 0x8241D230u, 7,
     InterceptRole::kDrawPrimitive, "grcDevice::DrawPrimitive", true},
    {0x82179588u, 0x8241D620u, 5,
     InterceptRole::kDrawIndexedPrimitive, "grcDevice::DrawIndexedPrimitive", true},
    {guest_addrs::kGrcSetViewport, guest_addrs::kD3DSetViewport, 5,
     InterceptRole::kSetViewport, "grcDevice::SetViewport", true},
    {0x82178950u, 0x82413330u, 3,
     InterceptRole::kBeginTiledRendering, "grcDevice::BeginTiling", true},
    {0x82178990u, 0x824132F0u, 3,
     InterceptRole::kEndTiledRendering, "grcDevice::EndTiling", true},
    {guest_addrs::kD3DEndSceneOrResolve, 0u, 0,
     InterceptRole::kEndSceneResolve, "IDirect3DDevice9::EndSceneOrResolve", true},
    {guest_addrs::kD3DFlushRing, 0u, 0,
     InterceptRole::kFlushRing, "IDirect3DDevice9::FlushRing", true},
    {guest_addrs::kGrcReleaseResource, 0x824221D8u, 6,
     InterceptRole::kReleaseResource, "grcDevice::ReleaseResource", true},
    {0x821782F0u, 0x82415F78u, 0,
     InterceptRole::kGetRenderTarget, "grcDevice::GetRenderTarget", true},
    {0x82177E10u, 0x82415FC0u, 0,
     InterceptRole::kGetDepthStencil, "grcDevice::GetDepthStencilSurface", true},
    {0x82178330u, 0x82416CA8u, 34,
     InterceptRole::kSetRenderTarget, "grcDevice::SetRenderTarget", true},
    {0x82177E48u, 0x824169D0u, 10,
     InterceptRole::kSetDepthStencil, "grcDevice::SetDepthStencilSurface", true},
    {0x82179AE0u, 0x82416CA8u, 0,
     InterceptRole::kResetRenderTargets, "grcDevice::ResetRenderTargets", true},
    {0x8217BDE8u, 0x82417678u, 0,
     InterceptRole::kUploadGlobalConstants, "grcDevice::UploadGlobalConstants", true},
    {0x82178C40u, 0x824195E8u, 0,
     InterceptRole::kClear, "grcDevice::Clear", true},
    {0x82189CE0u, 0u, 137,
     InterceptRole::kSetTexture, "grcEffect::SetTexture", true},
    {0x82178CE8u, 0x82414B78u, 0,
     InterceptRole::kBeginFrameLock, "grcDevice::BeginFrameLock", true},
    {0x82178DE8u, 0x824143F8u, 0,
     InterceptRole::kSwapCachedShaderOrIb, "grcDevice::SwapCachedObj", true},
    {0x8217A140u, 0x8241CD88u, 0,
     InterceptRole::kBeginVerticesImmediate, "grcDevice::BeginVerticesQuad", true},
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
