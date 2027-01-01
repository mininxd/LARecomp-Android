// Live non-invasive shadow binding for MCLA's verified grcDevice PPC wrappers.
// Always delegates to __imp__sub_* so ReXGlue rendering is 100% preserved, while mirroring
// verified D3D9/grcDevice state & draws into Mc3drGrcDeviceHle on a decoupled render thread.

#if defined(__ANDROID__)

#include "generated/default/mcla_init.h"
#include "d3d9_vk/d3d9_mc3dr_hle.hpp"
#include "d3d9_vk/d3d9_rexglue_bridge.hpp"

#include <rex/cvar.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

REX_EXTERN(__imp__sub_82178430);
REX_EXTERN(__imp__sub_821795F8);
REX_EXTERN(__imp__sub_82179588);
REX_EXTERN(__imp__sub_82178330);
REX_EXTERN(__imp__sub_82177E48);
REX_EXTERN(__imp__sub_8217BDE8);
REX_EXTERN(__imp__sub_82178950);
REX_EXTERN(__imp__sub_82178990);
REX_EXTERN(__imp__sub_82177B80);
REX_EXTERN(__imp__sub_82178C40);
REX_EXTERN(__imp__sub_82179AE0);
REX_EXTERN(__imp__sub_8217A140);

REXCVAR_DEFINE_BOOL(mcla_mc3dr_shadow, false, "MCLA",
                    "Mirror verified grcDevice PPC calls into Mc3drGrcDeviceHle shadow thread");

namespace {

constexpr uint32_t kSkipGlobalConstsAddr = 0x8283937Cu;  // -2105278464 - 27780
constexpr uint32_t kMirrorPsConstsFlagAddr = 0x827D438Cu;  // -2105737216 + 17292
constexpr uint32_t kGrcPrimLutAddr = 0x827D4310u;
constexpr uint64_t kMaxShadowBacklogBatches = 64u;

std::mutex g_hle_mu;
mcla::d3d9_vk::Mc3drGrcDeviceHle g_shadow_hle;
std::atomic<bool> g_thread_started{false};

std::atomic<uint64_t> g_calls_vdecl{0};
std::atomic<uint64_t> g_calls_draw{0};
std::atomic<uint64_t> g_calls_draw_idx{0};
std::atomic<uint64_t> g_calls_rt{0};
std::atomic<uint64_t> g_calls_ds{0};
std::atomic<uint64_t> g_calls_consts{0};
std::atomic<uint64_t> g_calls_tiling{0};
std::atomic<uint64_t> g_calls_viewport{0};
std::atomic<uint64_t> g_calls_clear{0};
std::atomic<uint64_t> g_calls_reset_rt{0};
std::atomic<uint64_t> g_calls_quad{0};
std::atomic<uint64_t> g_shadow_skips{0};

bool IsReadableGuestRange(uint32_t addr, uint32_t size) {
  auto* runtime = rex::Runtime::instance();
  auto* mem = runtime ? runtime->memory() : nullptr;
  if (!mem || addr < 0x10000u || uint64_t(addr) + size > 0xE0000000ull) {
    return false;
  }
  auto* heap = mem->LookupHeap(addr);
  if (!heap) return false;
  rex::memory::HeapAllocationInfo info{};
  if (!heap->QueryRegionInfo(addr, &info)) return false;
  return (info.state & rex::memory::kMemoryAllocationCommit) != 0 &&
         (info.protect & rex::memory::kMemoryProtectRead) != 0;
}

uint32_t ReadGuestBe32(const uint8_t* base, uint32_t addr) {
  uint32_t v = 0;
  std::memcpy(&v, base + addr, sizeof(v));
  return __builtin_bswap32(v);
}

uint32_t ResolveGuestPrimType(const uint8_t* base, uint32_t grc_prim) {
  if (!base || grc_prim > 16u) return grc_prim;
  const uint32_t addr = kGrcPrimLutAddr + grc_prim * 4u;
  if (!IsReadableGuestRange(addr, 4u)) return grc_prim;
  return ReadGuestBe32(base, addr);
}

void EnsureShadowStartedAndLocked(const std::unique_lock<std::mutex>&) {
  if (!g_thread_started.exchange(true, std::memory_order_acq_rel)) {
    g_shadow_hle.StartRenderThread();
  }
}

bool CanEnqueueShadow() {
  const auto st = g_shadow_hle.GetStats();
  if (st.batches_submitted > st.batches_executed + kMaxShadowBacklogBatches) {
    g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    return false;
  }
  return true;
}

void OnRealPresent() {
  if (!REXCVAR_GET(mcla_mc3dr_shadow)) return;
  std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
  if (!lock.owns_lock() || !g_thread_started.load(std::memory_order_acquire)) {
    return;
  }
  if (!CanEnqueueShadow()) return;
  g_shadow_hle.OnPresent();
}

__attribute__((constructor)) void RegisterMc3drPresentObserver() {
  mcla::d3d9_vk::SetRexGluePresentObserver(&OnRealPresent);
}

}  // namespace

extern "C" REX_FUNC(sub_82178430) {
  const uint32_t grc_decl_va = ctx.r3.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_vdecl.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      mcla::d3d9_vk::GuestMemoryView empty{};
      g_shadow_hle.OnSetVertexDecl(empty, grc_decl_va);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82178430(ctx, base);
}

extern "C" REX_FUNC(sub_821795F8) {
  const uint32_t grc_prim = ctx.r3.u32;
  const uint32_t start_vtx = ctx.r4.u32;
  const uint32_t prim_count = ctx.r5.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_draw.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      mcla::d3d9_vk::GuestMemoryView empty{};
      const uint32_t xenos_prim = ResolveGuestPrimType(base, grc_prim);
      g_shadow_hle.OnDrawPrimitive(empty, xenos_prim, start_vtx, prim_count);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_821795F8(ctx, base);
}

extern "C" REX_FUNC(sub_82179588) {
  const uint32_t grc_prim = ctx.r3.u32;
  const uint32_t start_idx = ctx.r4.u32;
  const uint32_t prim_count = ctx.r5.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_draw_idx.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      mcla::d3d9_vk::GuestMemoryView empty{};
      const uint32_t xenos_prim = ResolveGuestPrimType(base, grc_prim);
      g_shadow_hle.OnDrawIndexedPrimitive(empty, xenos_prim, start_idx, prim_count);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82179588(ctx, base);
}

extern "C" REX_FUNC(sub_82178330) {
  const uint32_t rt_index = ctx.r3.u32;
  const uint32_t surf_va = ctx.r4.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_rt.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnSetRenderTarget(rt_index, surf_va);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82178330(ctx, base);
}

extern "C" REX_FUNC(sub_82177E48) {
  const uint32_t ds_va = ctx.r3.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_ds.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnSetDepthStencil(ds_va);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82177E48(ctx, base);
}

extern "C" REX_FUNC(sub_8217BDE8) {
  const uint32_t block_va = ctx.r3.u32;
  if (REXCVAR_GET(mcla_mc3dr_shadow) && base) {
    g_calls_consts.fetch_add(1u, std::memory_order_relaxed);
    const bool skip =
        IsReadableGuestRange(kSkipGlobalConstsAddr, 4u) && ReadGuestBe32(base, kSkipGlobalConstsAddr) != 0u;
    if (!skip && IsReadableGuestRange(block_va + 0x80u, 256u)) {
      const bool mirror_to_ps =
          IsReadableGuestRange(kMirrorPsConstsFlagAddr, 1u) && base[kMirrorPsConstsFlagAddr] != 0u;
      std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
      if (lock.owns_lock() && CanEnqueueShadow()) {
        EnsureShadowStartedAndLocked(lock);
        mcla::d3d9_vk::GuestMemoryView view{base + block_va, 0x180u, block_va};
        g_shadow_hle.OnUploadGlobalConstants(view, block_va, mirror_to_ps);
      } else {
        g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
      }
    }
  }
  __imp__sub_8217BDE8(ctx, base);
}

extern "C" REX_FUNC(sub_82178950) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_tiling.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnBeginTiling();
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82178950(ctx, base);
}

extern "C" REX_FUNC(sub_82178990) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_tiling.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnEndTiling();
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82178990(ctx, base);
}

extern "C" REX_FUNC(sub_82177B80) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_viewport.fetch_add(1u, std::memory_order_relaxed);
  }
  __imp__sub_82177B80(ctx, base);
}

extern "C" REX_FUNC(sub_82178C40) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_clear.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnClear(ctx.r7.u32, ctx.r8.u32, static_cast<int32_t>(ctx.r3.u32),
                           static_cast<int32_t>(ctx.r4.u32), ctx.r5.u32, ctx.r6.u32, 1.0f, 0u);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82178C40(ctx, base);
}

extern "C" REX_FUNC(sub_82179AE0) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_reset_rt.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnResetRenderTargets();
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_82179AE0(ctx, base);
}

extern "C" REX_FUNC(sub_8217A140) {
  if (REXCVAR_GET(mcla_mc3dr_shadow)) {
    g_calls_quad.fetch_add(1u, std::memory_order_relaxed);
    std::unique_lock<std::mutex> lock(g_hle_mu, std::try_to_lock);
    if (lock.owns_lock() && CanEnqueueShadow()) {
      EnsureShadowStartedAndLocked(lock);
      g_shadow_hle.OnBeginVerticesQuad(8u, 4u, 28u);
    } else {
      g_shadow_skips.fetch_add(1u, std::memory_order_relaxed);
    }
  }
  __imp__sub_8217A140(ctx, base);
}

extern "C" uint32_t MclaMc3drShadow_FormatSummary(char* out_buf, uint32_t buf_size) {
  if (!out_buf || buf_size == 0u) return 0u;
  const auto hs = g_shadow_hle.GetStats();
  const int n = std::snprintf(
      out_buf, buf_size,
      "[MC3DR_SHADOW] vdecl=%llu draw=%llu draw_idx=%llu verts=%llu tris=%llu rt=%llu "
      "reset_rt=%llu ds=%llu vp=%llu clear=%llu quad=%llu consts=%llu tiling=%llu "
      "batches=%llu/%llu merged=%llu elided=%llu dirty_skips=%llu frames=%llu skips=%llu",
      static_cast<unsigned long long>(g_calls_vdecl.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_draw.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_draw_idx.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(hs.total_vertices),
      static_cast<unsigned long long>(hs.total_triangles),
      static_cast<unsigned long long>(g_calls_rt.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_reset_rt.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_ds.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_viewport.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_clear.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_quad.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_consts.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(g_calls_tiling.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(hs.batches_executed),
      static_cast<unsigned long long>(hs.batches_submitted),
      static_cast<unsigned long long>(hs.draws_merged),
      static_cast<unsigned long long>(hs.passes_elided),
      static_cast<unsigned long long>(hs.dirty_skips),
      static_cast<unsigned long long>(hs.frames_presented),
      static_cast<unsigned long long>(g_shadow_skips.load(std::memory_order_relaxed)));
  return n > 0 ? static_cast<uint32_t>(n) : 0u;
}

#endif  // defined(__ANDROID__)
