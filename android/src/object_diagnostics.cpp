// Guest object, asset, physics, vehicle-damage, and RAGE fatal probes.
// Increases object_logs.txt visibility by intercepting silent RAGE errors,
// missing streamed/file assets, dropped physics bound nodes, corrupt resource
// fixups, destroyed car-damage textures, and guest GPU hang checks.

#include "generated/default/mcla_init.h"
#include "android_log.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>

REX_EXTERN(__imp__sub_821BD618);  // RAGE fatal error (silent infinite loop in retail)
REX_EXTERN(__imp__sub_821D2378);  // datResource fixup error
REX_EXTERN(__imp__sub_821BCE68);  // pgStreamer::Open(path, ...)
REX_EXTERN(__imp__sub_821BDF20);  // fiDevice::Open(path, read_only)
REX_EXTERN(__imp__sub_82574FF8);  // physics bound-node test(query, node, mask)
REX_EXTERN(__imp__sub_823095A8);  // mcVertDamageTexture ctor
REX_EXTERN(__imp__sub_82309FE8);  // mcVertDamageTexture dtor
REX_EXTERN(__imp__sub_8235AC78);  // car part draw (sets current car context)
REX_EXTERN(__imp__sub_82309238);  // mcVertDamageTexture draw
REX_EXTERN(__imp__sub_82425C18);  // D3D/GPU hang detector

namespace {

uint8_t* GuestBase(rex::memory::Memory** mem_out = nullptr) {
  auto* runtime = rex::Runtime::instance();
  if (mem_out) {
    *mem_out = runtime ? runtime->memory() : nullptr;
  }
  return runtime ? runtime->virtual_membase() : nullptr;
}

bool IsReadable(const uint8_t* base, rex::memory::Memory* mem, uint32_t ea, uint32_t bytes = 4) {
  if (!base || !mem || ea < 0x10000u || uint64_t(ea) + bytes > 0xE0000000ull) {
    return false;
  }
  auto* heap = mem->LookupHeap(ea);
  if (!heap) return false;
  rex::memory::HeapAllocationInfo info{};
  if (!heap->QueryRegionInfo(ea, &info)) return false;
  return (info.state & rex::memory::kMemoryAllocationCommit) != 0 &&
         (info.protect & rex::memory::kMemoryProtectRead) != 0;
}

bool IsWritable(const uint8_t* base, rex::memory::Memory* mem, uint32_t ea, uint32_t bytes = 4) {
  if (!base || !mem || ea < 0x10000u || uint64_t(ea) + bytes > 0xE0000000ull) {
    return false;
  }
  auto* heap = mem->LookupHeap(ea);
  if (!heap) return false;
  rex::memory::HeapAllocationInfo info{};
  if (!heap->QueryRegionInfo(ea, &info)) return false;
  constexpr uint32_t kRW = rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite;
  return (info.state & rex::memory::kMemoryAllocationCommit) != 0 && (info.protect & kRW) == kRW;
}

uint32_t ReadBe32(const uint8_t* base, uint32_t ea) {
  uint32_t v = 0;
  std::memcpy(&v, base + ea, sizeof(v));
  return __builtin_bswap32(v);
}

void WriteBe32(uint8_t* base, uint32_t ea, uint32_t value) {
  const uint32_t be = __builtin_bswap32(value);
  std::memcpy(base + ea, &be, sizeof(be));
}

std::string ReadAscii(const uint8_t* base, rex::memory::Memory* mem, uint32_t ea,
                      size_t max_len = 256) {
  std::string out;
  if (!base || !mem || ea < 0x10000u || ea >= 0xE0000000u) return out;
  for (size_t i = 0; i < max_len; ++i) {
    const uint32_t at = ea + static_cast<uint32_t>(i);
    if (i == 0 || (at & 0xFFFu) == 0) {
      if (!IsReadable(base, mem, at, 1)) break;
    }
    const char c = static_cast<char>(base[at]);
    if (!c) break;
    if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) {
      return {};
    }
    out.push_back(c);
  }
  return out;
}

bool IsDevDriveProbe(const std::string& path) {
  std::string norm;
  norm.reserve(path.size());
  for (unsigned char ch : path) {
    if (ch == '\\') {
      norm.push_back('/');
    } else if (ch >= 'A' && ch <= 'Z') {
      norm.push_back(static_cast<char>(ch + ('a' - 'A')));
    } else {
      norm.push_back(static_cast<char>(ch));
    }
  }
  if (norm.size() >= 2 && norm[0] == 't' && norm[1] == ':') {
    return true;
  }
  // Retail MCLA speculatively probes dev files, alternate archives, optional icons,
  // ambience banks, and metadata files (.dcl/.loc/.lst/.mcform/.fonttex/rpf.xml).
  auto ends_with = [&norm](const char* suffix, size_t len) {
    return norm.size() >= len && norm.compare(norm.size() - len, len, suffix) == 0;
  };
  return norm.find("/dcl/") != std::string::npos ||
         norm.find("tune/race/test_") != std::string::npos ||
         norm.find("icon_ingame") != std::string::npos ||
         norm.find("ambience_stream") != std::string::npos ||
         norm.find("$/audio/") != std::string::npos ||
         norm.find("rpf.xml") != std::string::npos ||
         ends_with(".dcl", 4) || ends_with(".loc", 4) || ends_with(".lst", 4) ||
         ends_with(".mcform", 7) || ends_with(".fonttex", 8);
}

// --- Car damage texture tracking (mcVertDamageTexture) -----------------------
std::mutex g_damage_mu;
std::unordered_map<uint32_t, uint32_t> g_damage_tex;  // damage_obj -> tex_va
thread_local uint32_t g_current_car_draw = 0;
constexpr uint32_t kDamageObjectVtable = 0x82042E44u;
constexpr uint32_t kDamageObjectTextureOffset = 2032u;

std::mutex g_seen_mu;
std::unordered_set<uint32_t> g_seen_vehicle_configs;
std::unordered_set<uint64_t> g_seen_assets;

bool IsNotableAssetPath(const std::string& path) {
  auto has_ext = [&path](const char* ext, size_t n) {
    if (path.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
      char a = path[path.size() - n + i];
      if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a' - 'A'));
      if (a != ext[i]) return false;
    }
    return true;
  };
  return has_ext(".xdr", 4) || has_ext(".xtd", 4) || has_ext(".xvd", 4) || has_ext(".xft", 4) ||
         has_ext(".gfx", 4) || has_ext(".cty", 4) || has_ext(".fxc", 4) || has_ext(".rpf", 4) ||
         has_ext(".dds", 4) || has_ext(".xex", 4);
}

uint32_t CarTypeDamageTexture(const uint8_t* base, rex::memory::Memory* mem, uint32_t car,
                              uint32_t obj) {
  if (!car || !IsReadable(base, mem, car + 1020u, 4) || ReadBe32(base, car + 1020u) != obj) {
    return 0;
  }
  const uint32_t config = IsReadable(base, mem, car + 20u, 4) ? ReadBe32(base, car + 20u) : 0;
  const uint32_t gfx =
      (config && IsReadable(base, mem, config + 80u, 4)) ? ReadBe32(base, config + 80u) : 0;
  const uint32_t rec =
      (gfx && IsReadable(base, mem, gfx + 32u, 4)) ? ReadBe32(base, gfx + 32u) : 0;
  if (!rec || !IsReadable(base, mem, rec + 6636u, 4) || ReadBe32(base, rec + 6636u) != 3) {
    return 0;
  }
  for (uint32_t off : {6612u, 6616u}) {
    const uint32_t handle = IsReadable(base, mem, rec + off, 4) ? ReadBe32(base, rec + off) : 0;
    if (handle && IsReadable(base, mem, handle + 8u, 4) &&
        (ReadBe32(base, handle + 8u) & 0x30000000u) == 0x30000000u) {
      const uint32_t res = IsReadable(base, mem, handle, 4) ? ReadBe32(base, handle) : 0;
      return (res && IsReadable(base, mem, res + 24u, 4)) ? ReadBe32(base, res + 24u) : 0;
    }
  }
  return 0;
}

}  // namespace

namespace mcla::objdiag {

void OnTextureDestroyed(uint32_t texture) {
  if (!texture) return;
  rex::memory::Memory* mem = nullptr;
  uint8_t* base = GuestBase(&mem);
  std::lock_guard<std::mutex> lock(g_damage_mu);
  int cleared = 0;
  for (auto it = g_damage_tex.begin(); it != g_damage_tex.end();) {
    if (it->second != texture) {
      ++it;
      continue;
    }
    const uint32_t obj = it->first;
    if (base && mem && IsReadable(base, mem, obj, 4) &&
        ReadBe32(base, obj) == kDamageObjectVtable &&
        IsWritable(base, mem, obj + kDamageObjectTextureOffset, 4) &&
        ReadBe32(base, obj + kDamageObjectTextureOffset) == texture) {
      WriteBe32(base, obj + kDamageObjectTextureOffset, 0);
      ++cleared;
    }
    it = g_damage_tex.erase(it);
  }
  if (cleared > 0) {
    mcla::logx::WriteObject(mcla::logx::ObjSeverity::Warn, "VEHICLE",
                            "mcVertDamageTexture cleared stale texture 0x%08X on %d car damage object(s)",
                            texture, cleared);
  }
}

}  // namespace mcla::objdiag

extern "C" REX_FUNC(sub_821BD618) {
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  const std::string fmt = ReadAscii(cur_base, mem, ctx.r3.u32, 256);
  const std::string a1 = ReadAscii(cur_base, mem, ctx.r4.u32, 160);
  const std::string a2 = ReadAscii(cur_base, mem, ctx.r5.u32, 160);
  const std::string a3 = ReadAscii(cur_base, mem, ctx.r6.u32, 160);
  mcla::logx::WriteObject(
      mcla::logx::ObjSeverity::Danger, "FATAL",
      "RAGE fatal: '%s' args=['%s', '%s', '%s'] (r4=0x%08X r5=0x%08X r6=0x%08X)",
      fmt.empty() ? "<unreadable>" : fmt.c_str(), a1.c_str(), a2.c_str(), a3.c_str(), ctx.r4.u32,
      ctx.r5.u32, ctx.r6.u32);
  mcla::logx::WriteDriver(
      "ERROR", "FATAL", "RAGE fatal: '%s' a1='%s' a2='%s' r4=0x%08X",
      fmt.empty() ? "<unreadable>" : fmt.c_str(), a1.c_str(), a2.c_str(), ctx.r4.u32);
  REXLOG_ERROR("[rage-fatal] {} | args: '{}' '{}' '{}' (r4={:#x} r5={:#x} r6={:#x})",
               fmt.empty() ? "<unreadable>" : fmt, a1, a2, a3, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  mcla::logx::FlushAll();
  __imp__sub_821BD618(ctx, base);
}

extern "C" REX_FUNC(sub_821D2378) {
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  const uint32_t desc = ctx.r3.u32;
  const std::string msg = ReadAscii(cur_base, mem, ctx.r4.u32, 128);
  std::string res_name;
  if (IsReadable(cur_base, mem, desc + 8u, 4)) {
    res_name = ReadAscii(cur_base, mem, ReadBe32(cur_base, desc + 8u), 128);
  }
  mcla::logx::WriteObject(mcla::logx::ObjSeverity::Danger, "ASSET",
                          "datResource fixup failed: resource='%s' msg='%s' bad_addr=0x%08X",
                          res_name.empty() ? "<unknown>" : res_name.c_str(),
                          msg.empty() ? "<none>" : msg.c_str(), ctx.r5.u32);
  mcla::logx::FlushAll();
  __imp__sub_821D2378(ctx, base);
}

extern "C" REX_FUNC(sub_821BCE68) {
  const uint32_t path_ea = ctx.r3.u32;
  const uint32_t caller_lr = static_cast<uint32_t>(ctx.lr);
  __imp__sub_821BCE68(ctx, base);
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  const std::string path = ReadAscii(cur_base, mem, path_ea, 256);
  if (ctx.r3.s32 == -1) {
    if (!path.empty() && !IsDevDriveProbe(path)) {
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Error, "VFS",
                              "pgStreamer::Open failed (missing stream, lr=0x%08X): '%s'",
                              caller_lr, path.c_str());
    }
  } else if (!path.empty()) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : path) {
      h ^= c;
      h *= 1099511628211ULL;
    }
    bool first = false;
    {
      std::lock_guard<std::mutex> lock(g_seen_mu);
      if (g_seen_assets.size() < 4096) first = g_seen_assets.insert(h).second;
    }
    if (first) {
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Info, "ASSET",
                              "Stream loaded: '%s'", path.c_str());
    }
  }
}

extern "C" REX_FUNC(sub_821BDF20) {
  const uint32_t path_ea = ctx.r3.u32;
  const uint32_t caller_lr = static_cast<uint32_t>(ctx.lr);
  __imp__sub_821BDF20(ctx, base);
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  const std::string path = ReadAscii(cur_base, mem, path_ea, 256);
  if (ctx.r3.u32 == 0) {
    if (!path.empty() && !IsDevDriveProbe(path) && caller_lr != 0x821CA708u) {
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Warn, "VFS",
                              "fiDevice::Open failed (missing file, lr=0x%08X): '%s'",
                              caller_lr, path.c_str());
    }
  } else if (!path.empty() && IsNotableAssetPath(path)) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : path) {
      h ^= c;
      h *= 1099511628211ULL;
    }
    bool first = false;
    {
      std::lock_guard<std::mutex> lock(g_seen_mu);
      if (g_seen_assets.size() < 4096) first = g_seen_assets.insert(h).second;
    }
    if (first) {
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Info, "ASSET",
                              "Asset opened: '%s'", path.c_str());
    }
  }
}

extern "C" REX_FUNC(sub_82574FF8) {
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  const uint32_t node = ctx.r4.u32;
  if (!cur_base || !mem || !IsReadable(cur_base, mem, node + 4u, 4) ||
      ReadBe32(cur_base, node + 4u) == 0) {
    mcla::logx::WriteObject(mcla::logx::ObjSeverity::Warn, "PHYSICS",
                            "Bound-node test skipped null/dropped node (node=0x%08X query=0x%08X)",
                            node, ctx.r3.u32);
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_82574FF8(ctx, base);
}

extern "C" REX_FUNC(sub_823095A8) {
  const uint32_t obj = ctx.r3.u32;
  __imp__sub_823095A8(ctx, base);
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  if (cur_base && mem && IsReadable(cur_base, mem, obj + kDamageObjectTextureOffset, 4)) {
    const uint32_t tex = ReadBe32(cur_base, obj + kDamageObjectTextureOffset);
    std::lock_guard<std::mutex> lock(g_damage_mu);
    if (tex) g_damage_tex[obj] = tex;
  }
}

extern "C" REX_FUNC(sub_82309FE8) {
  {
    std::lock_guard<std::mutex> lock(g_damage_mu);
    g_damage_tex.erase(ctx.r3.u32);
  }
  __imp__sub_82309FE8(ctx, base);
}

extern "C" REX_FUNC(sub_8235AC78) {
  const uint32_t car = ctx.r3.u32;
  rex::memory::Memory* mem = nullptr;
  const uint8_t* cur_base = GuestBase(&mem);
  if (car && cur_base && mem && IsReadable(cur_base, mem, car + 24u, 4)) {
    const uint32_t cfg = ReadBe32(cur_base, car + 20u);
    if (cfg) {
      bool first = false;
      {
        std::lock_guard<std::mutex> lock(g_seen_mu);
        if (g_seen_vehicle_configs.size() < 512) {
          first = g_seen_vehicle_configs.insert(cfg).second;
        }
      }
      if (first) {
        const uint32_t gfx = IsReadable(cur_base, mem, cfg + 80u, 4) ? ReadBe32(cur_base, cfg + 80u) : 0;
        const uint32_t rec = (gfx && IsReadable(cur_base, mem, gfx + 32u, 4)) ? ReadBe32(cur_base, gfx + 32u) : 0;
        const uint32_t rec_type = (rec && IsReadable(cur_base, mem, rec + 6640u, 4)) ? ReadBe32(cur_base, rec + 6636u) : 0;
        const uint32_t dmg_obj = IsReadable(cur_base, mem, car + 1024u, 4) ? ReadBe32(cur_base, car + 1020u) : 0;
        mcla::logx::WriteObject(
            gfx && rec ? mcla::logx::ObjSeverity::Info : mcla::logx::ObjSeverity::Warn,
            "VEHICLE",
            "Vehicle rendered: cfg=%08X gfx=%08X rec=%08X rec_type=%u dmg_obj=%08X car=0x%08X",
            cfg, gfx, rec, rec_type, dmg_obj, car);
      }
    }
  }
  const uint32_t prev = g_current_car_draw;
  g_current_car_draw = car;
  __imp__sub_8235AC78(ctx, base);
  g_current_car_draw = prev;
}

extern "C" REX_FUNC(sub_82309238) {
  rex::memory::Memory* mem = nullptr;
  uint8_t* cur_base = GuestBase(&mem);
  const uint32_t obj = ctx.r3.u32;
  if (cur_base && mem && g_current_car_draw &&
      IsWritable(cur_base, mem, obj + kDamageObjectTextureOffset, 4)) {
    const uint32_t cur_tex = ReadBe32(cur_base, obj + kDamageObjectTextureOffset);
    const uint32_t type_tex = CarTypeDamageTexture(cur_base, mem, g_current_car_draw, obj);
    if (cur_tex != type_tex) {
      WriteBe32(cur_base, obj + kDamageObjectTextureOffset, type_tex);
      std::lock_guard<std::mutex> lock(g_damage_mu);
      if (type_tex) {
        g_damage_tex[obj] = type_tex;
      } else {
        g_damage_tex.erase(obj);
        mcla::logx::WriteObject(mcla::logx::ObjSeverity::Warn, "VEHICLE",
                                "mcVertDamageTexture missing loaded damage texture on car 0x%08X",
                                g_current_car_draw);
      }
    }
  }
  __imp__sub_82309238(ctx, base);
}

extern "C" REX_FUNC(sub_82425C18) {
  __imp__sub_82425C18(ctx, base);
  if (ctx.r3.u32 != 0) {
    mcla::logx::WriteObject(mcla::logx::ObjSeverity::Danger, "GPU",
                            "Guest GPU hang detector reported active stall/hang (code=0x%X)",
                            ctx.r3.u32);
  }
}
