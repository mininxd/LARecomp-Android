// Native ARM64 replacement for zlib inflate_fast (sub_821E4B20).
// Compares the first 64 calls byte-for-byte against the recompiled decoder before running natively.

#include "generated/default/mcla_init.h"
#include "inflate_fast.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_BOOL(mcla_inflate_fast_native, true, "MCLA",
                    "Native ARM64 zlib inflate_fast (self-checked against recompiled decoder)");
REXCVAR_DEFINE_BOOL(mcla_inflate_fast_check_all, false, "MCLA",
                    "Compare every inflate_fast call against recompiled code");

namespace {

constexpr int kTrustCalls = 64;

std::atomic<bool> g_off{false};
std::atomic<int> g_checked{0};
std::atomic<bool> g_trusted{false};
std::atomic<bool> g_logged_start{false};
std::atomic<uint64_t> g_native_calls{0};
std::atomic<uint64_t> g_check_native_ns{0};
std::atomic<uint64_t> g_check_original_ns{0};

}  // namespace

extern "C" REX_FUNC(sub_821E4B20) {
  if (!REXCVAR_GET(mcla_inflate_fast_native) || g_off.load(std::memory_order_acquire)) {
    __imp__sub_821E4B20(ctx, base);
    return;
  }

  inflate_fast::GuestCall call;
  if (!inflate_fast::LoadCall(base, ctx.r3.u32, ctx.r4.u32, call)) {
    __imp__sub_821E4B20(ctx, base);
    return;
  }

  if (!g_logged_start.exchange(true)) {
    REXLOG_INFO("[ZLIB] native inflate_fast armed (checking {} calls before switching)", kTrustCalls);
  }

  const bool check_all = REXCVAR_GET(mcla_inflate_fast_check_all);
  if (!g_trusted.load(std::memory_order_acquire) || check_all) {
    const inflate_fast::CheckReport rep =
        inflate_fast::RunChecked(base, call, [&] { __imp__sub_821E4B20(ctx, base); });
    if (!rep.ok) {
      g_off.store(true, std::memory_order_release);
      REXLOG_ERROR("[ZLIB] inflate_fast MISMATCH: {}; disabling native inflate_fast", rep.what);
      return;
    }
    if (!rep.skipped) {
      g_check_native_ns.fetch_add(static_cast<uint64_t>(rep.native_ns), std::memory_order_relaxed);
      g_check_original_ns.fetch_add(static_cast<uint64_t>(rep.original_ns),
                                    std::memory_order_relaxed);
      const int done = g_checked.fetch_add(1, std::memory_order_relaxed) + 1;
      if (!check_all && done >= kTrustCalls && !g_trusted.exchange(true)) {
        REXLOG_INFO("[ZLIB] {} inflate_fast calls verified (native {} us vs recomp {} us); switching to native",
                    done, g_check_native_ns.load(std::memory_order_relaxed) / 1000,
                    g_check_original_ns.load(std::memory_order_relaxed) / 1000);
      }
    }
    return;
  }

  inflate_fast::RunNative(base, call);
  const uint64_t count = g_native_calls.fetch_add(1, std::memory_order_relaxed) + 1;
  if (count == 1000 || count == 10000 || count == 100000) {
    REXLOG_INFO("[ZLIB] inflate_fast: {} native calls completed", count);
  }
}
