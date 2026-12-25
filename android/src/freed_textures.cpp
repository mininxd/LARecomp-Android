// Freed-texture slot safety for grcEffect::SetTexture (sub_82189CE0) and ~grcTextureXenon (sub_82184ED0).
// Clears stale destroyed texture pointers from tracked effect slots before SetTexture can AddRef/Release them.

#include "generated/default/mcla_init.h"
#include "freed_textures.h"
#include "android_log.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

REX_EXTERN(__imp__sub_821841B0);
REX_EXTERN(__imp__sub_82184458);

namespace mcla::objdiag {
void OnTextureDestroyed(uint32_t texture);
}

REXCVAR_DEFINE_BOOL(mcla_freed_textures_guard, true, "MCLA",
                    "Guard grcEffect::SetTexture against stale pointers to destroyed textures");

namespace {

class AndroidGuestMemory {
 public:
  AndroidGuestMemory(uint8_t* base, rex::memory::Memory* mem) : base_(base), mem_(mem) {}

  bool Readable(uint32_t address, uint32_t bytes = 4) const {
    if (!base_ || !mem_ || address < 0x10000u || uint64_t(address) + bytes > 0xE0000000ull) {
      return false;
    }
    auto* heap = mem_->LookupHeap(address);
    if (!heap) return false;
    rex::memory::HeapAllocationInfo info{};
    if (!heap->QueryRegionInfo(address, &info)) return false;
    return (info.state & rex::memory::kMemoryAllocationCommit) != 0 &&
           (info.protect & rex::memory::kMemoryProtectRead) != 0;
  }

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

  std::string ReadAscii(uint32_t ea, size_t max_len = 128) const {
    std::string out;
    if (!base_ || !mem_ || ea < 0x10000u || ea >= 0xE0000000u) return out;
    for (size_t i = 0; i < max_len; ++i) {
      const uint32_t at = ea + static_cast<uint32_t>(i);
      if (i == 0 || (at & 0xFFFu) == 0) {
        if (!Readable(at, 1)) break;
      }
      const char c = static_cast<char>(base_[at]);
      if (!c) break;
      if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) {
        return {};
      }
      out.push_back(c);
    }
    return out;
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
std::unordered_map<uint32_t, std::string> g_tex_names;
std::atomic<int> g_emptied_count{0};

std::string LookupTexNameLocked(uint32_t texture) {
  auto it = g_tex_names.find(texture);
  return it != g_tex_names.end() ? it->second : std::string("unnamed");
}

}  // namespace

extern "C" REX_FUNC(sub_821841B0) {
  const uint32_t tex = ctx.r3.u32;
  const uint32_t name_va = ctx.r4.u32;
  __imp__sub_821841B0(ctx, base);
  auto* runtime = rex::Runtime::instance();
  AndroidGuestMemory mem(base, runtime ? runtime->memory() : nullptr);
  if (tex) {
    const std::string name = mem.ReadAscii(name_va);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_tex_names[tex] = "runtime/" + (name.empty() ? std::string("unnamed") : name);
  }
}

extern "C" REX_FUNC(sub_82184458) {
  const uint32_t tex = ctx.r3.u32;
  const uint32_t r13 = ctx.r13.u32;
  __imp__sub_82184458(ctx, base);
  auto* runtime = rex::Runtime::instance();
  AndroidGuestMemory mem(base, runtime ? runtime->memory() : nullptr);
  if (tex && mem.Readable(tex + 24u, 4)) {
    const std::string name = mem.ReadAscii(mem.Read(tex + 24u));
    std::string dict;
    if (mem.Readable(r13 + 60u, 4)) {
      const uint32_t rsc = mem.Read(r13 + 60u);
      if (mem.Readable(rsc + 8u, 4)) {
        dict = mem.ReadAscii(mem.Read(rsc + 8u));
      }
    }
    if (!name.empty() || !dict.empty()) {
      std::lock_guard<std::mutex> lock(g_mutex);
      g_tex_names[tex] = (dict.empty() ? std::string("stream") : dict) + "/" +
                         (name.empty() ? std::string("unnamed") : name);
    }
  }
}

extern "C" REX_FUNC(sub_82184ED0) {
  mcla::objdiag::OnTextureDestroyed(ctx.r3.u32);
  if (REXCVAR_GET(mcla_freed_textures_guard)) {
    auto* runtime = rex::Runtime::instance();
    AndroidGuestMemory mem(base, runtime ? runtime->memory() : nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    const std::string tname = LookupTexNameLocked(ctx.r3.u32);
    if (const int emptied = g_registry.Dying(mem, ctx.r3.u32)) {
      const int total = g_emptied_count.fetch_add(emptied, std::memory_order_relaxed) + emptied;
      mcla::logx::WriteObject(
          mcla::logx::ObjSeverity::Warn, "TEXTURE",
          "cleared %d stale slot(s) for destroyed texture %s (0x%08X)", emptied, tname.c_str(),
          ctx.r3.u32);
      if (total <= 10 || (total & 63) == 0) {
        REXLOG_WARN("[TEXTURES] cleared {} stale slot(s) for destroyed texture {} ({:#010x}) (total={})",
                    emptied, tname, ctx.r3.u32, total);
      }
    }
    g_tex_names.erase(ctx.r3.u32);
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

  if (texture && mem.Readable(texture + 28u, 4) && mem.Read(texture + 28u) == 0) {
    std::lock_guard<std::mutex> lock(g_mutex);
    const std::string tname = LookupTexNameLocked(texture);
    mcla::logx::WriteObject(mcla::logx::ObjSeverity::Error, "TEXTURE",
                            "grcEffect::SetTexture bound '%s' (0x%08X) with null D3DTexture",
                            tname.c_str(), texture);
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
