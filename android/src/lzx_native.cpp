// Native streaming LZX decompressor for XMemDecompressStream (sub_8244FEF8 / sub_8244FF20).
// Self-verifies against the recompiled PowerPC decoder on the first 64 calls across 4 completed
// streams, then runs natively on ARM64; falls back automatically on any mismatch or physical address.

#include "generated/default/mcla_init.h"
#include "lzx_stream.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>

REXCVAR_DEFINE_BOOL(mcla_lzx_native, true, "MCLA",
                    "Native ARM64 LZX resource decompressor (self-checked against recompiled decoder)");
REXCVAR_DEFINE_BOOL(mcla_lzx_native_check_all, false, "MCLA",
                    "Compare every XMemDecompressStream call against recompiled code");

namespace {

constexpr uint32_t kLowGuestLimit = 0xE0000000u;
constexpr uint32_t kGuestFloor = 0x10000u;
constexpr int kTrustCalls = 64;
constexpr int kTrustStreams = 4;
constexpr uint32_t kMaxScratch = 64u << 20;
constexpr int kSlots = 8;

enum class Mode : int { kInactive = 0, kChecked, kNative };

uint8_t* HostPtr(uint8_t* base, uint32_t addr) {
  return base + addr;
}

uint32_t LoadBe32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v >> 24);
  p[1] = static_cast<uint8_t>(v >> 16);
  p[2] = static_cast<uint8_t>(v >> 8);
  p[3] = static_cast<uint8_t>(v);
}

bool RangeOk(uint32_t addr, uint32_t size) {
  if (size == 0) return true;
  if (addr < kGuestFloor) return false;
  const uint64_t end = static_cast<uint64_t>(addr) + size;
  return end <= kLowGuestLimit;
}

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct Slot {
  std::atomic<uint32_t> key{0};
  Mode mode = Mode::kInactive;
  std::unique_ptr<lzx_native::Chunks> chunks;
  int calls = 0;
  bool clean = true;
};

Slot g_slots[kSlots];
std::mutex g_slot_mutex;

std::atomic<bool> g_off{false};
std::atomic<int> g_checked_calls{0};
std::atomic<int> g_checked_streams{0};
std::atomic<bool> g_trusted{false};
std::atomic<bool> g_logged_start{false};
std::atomic<bool> g_logged_refusal{false};
std::atomic<uint64_t> g_check_native_ns{0};
std::atomic<uint64_t> g_check_original_ns{0};
std::atomic<uint64_t> g_native_calls{0};
std::atomic<uint64_t> g_native_ns{0};
std::atomic<uint64_t> g_native_in{0};
std::atomic<uint64_t> g_native_out{0};
std::atomic<uint64_t> g_streams_native{0};
std::atomic<uint64_t> g_streams_checked{0};
std::atomic<int64_t> g_last_stats_ns{0};

Slot* FindSlot(uint32_t key) {
  if (key == 0) return nullptr;
  for (Slot& s : g_slots) {
    if (s.key.load(std::memory_order_acquire) == key) return &s;
  }
  return nullptr;
}

Slot* FindOrAddSlot(uint32_t key) {
  if (Slot* s = FindSlot(key)) return s;
  std::lock_guard<std::mutex> lock(g_slot_mutex);
  if (Slot* s = FindSlot(key)) return s;
  for (Slot& s : g_slots) {
    if (s.key.load(std::memory_order_relaxed) == 0) {
      s.mode = Mode::kInactive;
      s.chunks = std::make_unique<lzx_native::Chunks>();
      s.key.store(key, std::memory_order_release);
      return &s;
    }
  }
  return nullptr;
}

void LogStats(const char* why) {
  REXLOG_INFO("[LZX] {}: {} native calls across {} streams ({} KB in -> {} KB out, {} us)",
              why, g_native_calls.load(std::memory_order_relaxed),
              g_streams_native.load(std::memory_order_relaxed),
              g_native_in.load(std::memory_order_relaxed) / 1024,
              g_native_out.load(std::memory_order_relaxed) / 1024,
              g_native_ns.load(std::memory_order_relaxed) / 1000);
}

bool CheckedCall(Slot& s, PPCContext& ctx, uint8_t* base) {
  const uint32_t dst = ctx.r4.u32, p_dst = ctx.r5.u32, src = ctx.r6.u32, p_src = ctx.r7.u32;
  if (!RangeOk(p_dst, 4) || !RangeOk(p_src, 4)) {
    s.mode = Mode::kInactive;
    return false;
  }
  const uint32_t dst_cap = LoadBe32(HostPtr(base, p_dst));
  const uint32_t src_len = LoadBe32(HostPtr(base, p_src));
  if (!RangeOk(dst, dst_cap) || !RangeOk(src, src_len) || dst_cap > kMaxScratch) {
    s.mode = Mode::kInactive;
    return false;
  }
  std::unique_ptr<uint8_t[]> scratch(new uint8_t[dst_cap ? dst_cap : 1]);
  uint32_t n_written = 0, n_consumed = 0;
  const int64_t t0 = NowNs();
  s.chunks->Step(HostPtr(base, src), src_len, scratch.get(), dst_cap, n_written, n_consumed);
  const int64_t t1 = NowNs();
  __imp__sub_8244FF20(ctx, base);
  const int64_t t2 = NowNs();
  const uint32_t status = ctx.r3.u32;
  const uint32_t g_written = LoadBe32(HostPtr(base, p_dst));
  const uint32_t g_consumed = LoadBe32(HostPtr(base, p_src));
  g_check_native_ns.fetch_add(static_cast<uint64_t>(t1 - t0), std::memory_order_relaxed);
  g_check_original_ns.fetch_add(static_cast<uint64_t>(t2 - t1), std::memory_order_relaxed);

  const uint8_t* const guest_out = HostPtr(base, dst);
  bool same = status == 0 && g_written == n_written && g_consumed == n_consumed && n_written <= dst_cap;
  uint32_t first_diff = 0;
  if (same && n_written != 0 && std::memcmp(guest_out, scratch.get(), n_written) != 0) {
    same = false;
    while (first_diff < n_written && guest_out[first_diff] == scratch[first_diff]) ++first_diff;
  }
  if (!same) {
    g_off.store(true, std::memory_order_release);
    s.mode = Mode::kInactive;
    REXLOG_ERROR("[LZX] MISMATCH on call {} ({} in, {} room): recomp status {:#x} {}/{}, native {}/{} "
                 "(byte {}). Disabling native LZX.",
                 s.calls + 1, src_len, dst_cap, status, g_written, g_consumed, n_written,
                 n_consumed, first_diff);
    return true;
  }

  ++s.calls;
  const int done = g_checked_calls.fetch_add(1, std::memory_order_relaxed) + 1;
  const bool check_all = REXCVAR_GET(mcla_lzx_native_check_all);
  if (!check_all && !g_trusted.load(std::memory_order_relaxed) && done >= kTrustCalls &&
      g_checked_streams.load(std::memory_order_relaxed) >= kTrustStreams) {
    if (!g_trusted.exchange(true)) {
      REXLOG_INFO("[LZX] {} calls across {} streams verified byte-for-byte (native {} us vs recomp {} us); "
                  "switching new streams to native ARM64 LZX",
                  done, g_checked_streams.load(std::memory_order_relaxed),
                  g_check_native_ns.load(std::memory_order_relaxed) / 1000,
                  g_check_original_ns.load(std::memory_order_relaxed) / 1000);
    }
  }
  return true;
}

}  // namespace

extern "C" REX_FUNC(sub_8244FEF8) {
  const uint32_t gctx = ctx.r3.u32;
  __imp__sub_8244FEF8(ctx, base);
  const bool reset_ok = ctx.r3.u32 == 0;

  Slot* s = FindSlot(gctx);
  if (s && s->mode == Mode::kChecked && s->calls > 0 && s->clean) {
    g_checked_streams.fetch_add(1, std::memory_order_relaxed);
  }
  if (s) s->mode = Mode::kInactive;

  if (!REXCVAR_GET(mcla_lzx_native)) {
    if (!g_logged_start.exchange(true)) {
      REXLOG_INFO("[LZX] native decoder disabled via mcla_lzx_native=false");
    }
    return;
  }
  if (!reset_ok || g_off.load(std::memory_order_acquire) || !RangeOk(gctx, 64)) return;

  const uint8_t* g = HostPtr(base, gctx);
  if (LoadBe32(g + 4) != 1 || LoadBe32(g + 24) != lzx_native::kWindowSize ||
      LoadBe32(g + 28) != lzx_native::kWindowMask) {
    if (!g_logged_refusal.exchange(true)) {
      REXLOG_WARN("[LZX] unexpected context layout (type {}, window {:#x}, mask {:#x}), keeping recompiled",
                  LoadBe32(g + 4), LoadBe32(g + 24), LoadBe32(g + 28));
    }
    return;
  }

  s = FindOrAddSlot(gctx);
  if (!s) return;
  s->chunks->Reset();
  s->calls = 0;
  s->clean = true;
  const bool check_all = REXCVAR_GET(mcla_lzx_native_check_all);
  const bool trusted = g_trusted.load(std::memory_order_relaxed) && !check_all;
  s->mode = trusted ? Mode::kNative : Mode::kChecked;
  if (trusted) {
    g_streams_native.fetch_add(1, std::memory_order_relaxed);
  } else {
    g_streams_checked.fetch_add(1, std::memory_order_relaxed);
  }
  if (!g_logged_start.exchange(true)) {
    REXLOG_INFO("[LZX] native LZX armed (checking {} calls across {} streams before native switch)",
                kTrustCalls, kTrustStreams);
  }
}

extern "C" REX_FUNC(sub_8244FF20) {
  Slot* s = FindSlot(ctx.r3.u32);
  if (!s || s->mode == Mode::kInactive) {
    __imp__sub_8244FF20(ctx, base);
    return;
  }

  if (s->mode == Mode::kChecked) {
    if (!CheckedCall(*s, ctx, base)) __imp__sub_8244FF20(ctx, base);
    return;
  }

  const uint32_t dst = ctx.r4.u32, p_dst = ctx.r5.u32, src = ctx.r6.u32, p_src = ctx.r7.u32;
  if (!RangeOk(p_dst, 4) || !RangeOk(p_src, 4)) {
    ctx.r3.u64 = 0x80004005u;
    return;
  }
  const uint32_t dst_cap = LoadBe32(HostPtr(base, p_dst));
  const uint32_t src_len = LoadBe32(HostPtr(base, p_src));
  if (!RangeOk(dst, dst_cap) || !RangeOk(src, src_len)) {
    StoreBe32(HostPtr(base, p_dst), 0);
    StoreBe32(HostPtr(base, p_src), 0);
    ctx.r3.u64 = 0x80004005u;
    return;
  }

  uint32_t written = 0, consumed = 0;
  const int64_t t0 = NowNs();
  s->chunks->Step(HostPtr(base, src), src_len, HostPtr(base, dst), dst_cap, written, consumed);
  const int64_t t1 = NowNs();
  StoreBe32(HostPtr(base, p_dst), written);
  StoreBe32(HostPtr(base, p_src), consumed);
  ctx.r3.u64 = 0;

  g_native_ns.fetch_add(static_cast<uint64_t>(t1 - t0), std::memory_order_relaxed);
  g_native_in.fetch_add(consumed, std::memory_order_relaxed);
  g_native_out.fetch_add(written, std::memory_order_relaxed);
  const uint64_t calls = g_native_calls.fetch_add(1, std::memory_order_relaxed) + 1;
  if (s->chunks->failed() && s->clean) {
    s->clean = false;
    REXLOG_ERROR("[LZX] native stream decode error at call {} ({} bytes in)", s->calls + 1, src_len);
  }
  ++s->calls;
  if (calls == 100 || calls == 1000 || calls == 10000 || calls == 100000) {
    LogStats("native decoder");
  } else {
    int64_t last = g_last_stats_ns.load(std::memory_order_relaxed);
    if (t1 - last >= 120'000'000'000ll && g_last_stats_ns.compare_exchange_strong(last, t1)) {
      if (last != 0) LogStats("native decoder, periodic");
    }
  }
}
