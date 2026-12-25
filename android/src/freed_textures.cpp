// Freed-texture slot safety for grcEffect::SetTexture (sub_82189CE0) and ~grcTextureXenon (sub_82184ED0).
// Clears stale destroyed texture pointers from tracked effect slots before SetTexture can AddRef/Release them.

#include "generated/default/mcla_init.h"
#include "freed_textures.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <mutex>

REXCVAR_DEFINE_BOOL(mcla_freed_textures_guard, true, "MCLA",
                    "Guard grcEffect::SetTexture against stale pointers to destroyed textures");

namespace {

class AndroidGuestMemory {
 public:
  AndroidGuestMemory(uint8_t* base, rex::memory::Memory* mem) : base_(base), mem_(mem) {}

  bool Writable(uint32_t address) const {
    if (!base_ || !mem_ || address < 0x10000u || address >= 0xE0000000u) return false;
    auto* heap = mem_->LookupHeap(address);
    if (!heap) return false;
    rex::memory::HeapAllocationInfo info{};
    if (!heap->QueryRegionInfo(address, &info)) return false;
    constexpr uint32_t kRW = rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite;
    return (info.state & rex::memory::kMemoryAllocationCommit) != 0 && (info.protect & kRW) == kRW;
  }

  uint32_t Read(uint32_t address) const {
    uint32_t v = 0;
    std::memcpy(&v, base_ + address, sizeof(v));
    return __builtin_bswap32(v);
  }

  void Write(uint32_t address, uint32_t value) const {
    const uint32_t be = __builtin_bswap32(value);
    std::memcpy(base_ + address, &be, sizeof(be));
  }

 private:
  uint8_t* base_;
  rex::memory::Memory* mem_;
};

mc::freed_textures::Registry g_registry;
std::mutex g_mutex;
std::atomic<int> g_emptied_count{0};

}  // namespace

extern "C" REX_FUNC(sub_82184ED0) {
  if (REXCVAR_GET(mcla_freed_textures_guard)) {
    auto* runtime = rex::Runtime::instance();
    AndroidGuestMemory mem(base, runtime ? runtime->memory() : nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (const int emptied = g_registry.Dying(mem, ctx.r3.u32)) {
      const int total = g_emptied_count.fetch_add(emptied, std::memory_order_relaxed) + emptied;
      if (total <= 10 || (total & 63) == 0) {
        REXLOG_WARN("[TEXTURES] cleared {} stale slot(s) for destroyed texture {:#010x} (total={})",
                    emptied, ctx.r3.u32, total);
      }
    }
  }
  __imp__sub_82184ED0(ctx, base);
}

extern "C" REX_FUNC(sub_82189CE0) {
  if (!REXCVAR_GET(mcla_freed_textures_guard)) {
    __imp__sub_82189CE0(ctx, base);
    return;
  }

  auto* runtime = rex::Runtime::instance();
  AndroidGuestMemory mem(base, runtime ? runtime->memory() : nullptr);
  const uint32_t texture = ctx.r6.u32;
  const uint32_t slot = mc::freed_textures::Slot(mem, ctx.r4.u32, ctx.r5.u32);
  if (!slot || mem.Read(slot) == texture) {
    __imp__sub_82189CE0(ctx, base);
    return;
  }

  const uint64_t argument = ctx.r3.u64;
  uint32_t destroy = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_registry.Bound(mem, slot, texture);
    if (const uint32_t old = mem.Read(slot)) {
      ctx.r3.u64 = old + 8;
      __imp__sub_821CE100(ctx, base);
      if (ctx.r3.u32 == 0) {
        ctx.r3.u64 = old + 8;
        __imp__sub_821CE0D8(ctx, base);
        destroy = old;
      }
      mem.Write(slot, 0);
    }
  }
  ctx.r3.u64 = argument;
  __imp__sub_82189CE0(ctx, base);
  if (destroy) {
    const uint64_t result = ctx.r3.u64;
    ctx.r3.u64 = destroy;
    __imp__sub_82177A08(ctx, base);
    ctx.r3.u64 = result;
  }
}
