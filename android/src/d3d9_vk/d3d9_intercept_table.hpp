#pragma once
// Complete verified default.xex grcDevice / IDirect3DDevice9 interception descriptor table.
// Every address and global offset is derived directly from MCLA's PowerPC machine code
// (la_rev/raw/out/all_functions.s.gz).

#include <cstddef>
#include <cstdint>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

// Verified MCLA global D3D9 state addresses from PowerPC lis/lwz sequences.
namespace mcla_d3d9_globals {
constexpr uint32_t kD3DDevicePtr = 0x82839254u;         // -0x6dac(0x82840000): IDirect3DDevice9*
constexpr uint32_t kPresentParams = 0x828391C0u;        // D3DPRESENT_PARAMETERS
constexpr uint32_t kCachedVertexDecl = 0x828393A8u;     // -0x6c58(0x82840000): grcVertexDeclaration*
constexpr uint32_t kCachedRt0 = 0x828393ACu;            // Backbuffer / RT0 surface
constexpr uint32_t kCachedRt1 = 0x828393B0u;            // Backbuffer / RT1 surface
constexpr uint32_t kCachedDepth = 0x82839250u;          // Depth-stencil surface
constexpr uint32_t kCachedShaderOrIb = 0x828393BCu;     // -0x6c44(0x82840000): cached obj
constexpr uint32_t kFrameLockRefcount = 0x8283923Cu;    // BeginFrame/PresentLock refcount
constexpr uint32_t kViewportYFlipMagic = 0x827D42ACu;   // == 0x1A220197 enables Y-flip
constexpr uint32_t kViewportYFlipSentinel = 0x1A220197u;
constexpr uint32_t kUploadPsConstsFlag = 0x827D438Cu;   // != 0 mirrors +0x80 block to PS c0..c15
constexpr uint32_t kPrimTypeLut = 0x827D4310u;          // grcPrim -> Xenos D3DPT LUT
constexpr uint32_t kPrimVertexMultTable = 0x82000BF8u;  // (stride, bias) per Xenos prim
}  // namespace mcla_d3d9_globals

enum class InterceptRole : uint8_t {
  kSetVertexDecl,
  kDrawPrimitive,
  kDrawIndexedPrimitive,
  kSetViewport,
  kBeginTiledRendering,
  kEndTiledRendering,
  kEndSceneResolve,
  kFlushRing,
  kReleaseResource,
  kGetRenderTarget,
  kGetDepthStencil,
  kSetRenderTarget,
  kSetDepthStencil,
  kResetRenderTargets,
  kUploadGlobalConstants,
  kClear,
  kSetTexture,
  kBeginFrameLock,
  kSwapCachedShaderOrIb,
  kBeginVerticesImmediate,
  kDeviceMethodVerified,
};

struct InterceptEntry {
  uint32_t guest_addr;
  uint32_t direct_target_addr;
  uint16_t caller_count;
  InterceptRole role;
  const char* name;
  bool verified_from_recomp_cpp;
};

// Returns the complete table of verified MCLA D3D9/grcDevice intercept points.
const InterceptEntry* GetInterceptTable(size_t& out_count);

// Finds an intercept descriptor by guest address (returns nullptr if unknown).
const InterceptEntry* FindInterceptByAddr(uint32_t guest_addr);

}  // namespace mcla::d3d9_vk
