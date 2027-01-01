// Render markers: tell the GPU emulation where the game's frame reaches the
// points that HDR output works from (the end of the 3D scene, the tone map,
// the HUD), in the command stream itself.
//
// The frame is drawn by sub_822C0980, whose render phase loop (sub_822E6408)
// walks the renderer's phase bits and calls sub_822E55D0 at the start of each
// phase it runs (r4 = the bit). Phase 0x800 starts the main view's 3D scene
// (everything before it draws into its own targets: reflections, shadows),
// 0x100000 its translucent effects, 0x04000000 its full-screen composites (the
// fog), 0x08000000 is post-processing, 0x10000000 the tone map (then the night
// light glows), 0x20000000 the HUD and menus
// (archive/fork-base/launcher/dev/frame-structure-2026-10-16.md). Temporal anti-aliasing
// (rexglue-temporal-aa.patch) jitters the scene's draws between the first and
// post-processing. At those calls a marker is
// written into Direct3D's command buffer: a PM4 type-3 NOP of 3 words, 'REXM',
// kind, value. The GPU skips NOPs, so the picture does not change; the SDK
// (rexglue-guest-markers.patch, CommandProcessor::OnGuestMarker) reads them
// where they fall among the game's draws. Kinds are the SDK's GuestMarkerKind.
//
// The device is at 0x82839254: [device+48] is its command buffer write
// pointer (the last word written; writers store from +4 on) and [device+56]
// the limit that its writers compare the pointer with, once, before writing up
// to 8 words; past it they make room with sub_82412710 (r3 = the device; it
// returns the new write pointer), and so do the markers. Markers are written
// only on the thread that draws frames and only between whole Direct3D calls
// (these function boundaries); a development version that also marked a
// render-state setter called inside other code corrupted the stream.
//
// Why making room here is safe: sub_82412710 is what every Direct3D packet
// writer calls first when the pointer is past the limit, before writing a word
// of its packet, so it runs whenever the device is between packets. The
// markers' call sites are such points: the frame function (sub_822C0980,
// called by the game loop sub_82131008), the phase loop (sub_822E6408, called
// by the frame function) and the phase start (sub_822E55D0, called by the
// phase loop and by sub_82360AE8) are renderer functions, never called from
// inside Direct3D, and none of them or their callers keeps the write pointer
// or limit (device +48, +56) across these calls (they only make Direct3D
// calls, which check and make room themselves). The game's next Direct3D call
// on this thread would make the same call in the same state.

#include "generated/default/mcla_init.h"
#include "android_log.h"
#include "android_threads.h"
#include "pause_world.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <thread>
#include <unordered_map>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(mcla_render_markers, true, "MCLA",
                    "Mark the end of the 3D scene, the tone map and the HUD in the GPU command "
                    "stream, for HDR output (draws nothing)");
REXCVAR_DEFINE_BOOL(mcla_render_markers_all_phases, false, "MCLA",
                    "Development: also mark the start of every render phase");

uint32_t MclaRenderPhasesToSkip();  // src/perf_options.cpp
#if REX_PLATFORM_PS5
// The ultrawide code (src/aspect_ratio.cpp) is not in the PS5 build.
inline void MclaAspectPhase(uint8_t*, uint32_t) {}
#else
void MclaAspectPhase(uint8_t* base, uint32_t phase);
#endif

namespace {

// The SDK's GuestMarkerKind (include/rex/graphics/command_processor.h).
enum MarkerKind : uint32_t {
  kFrameBegin = 1,
  kFrameEnd = 2,
  kSceneEnd = 3,
  kTonemapBegin = 4,
  kUIBegin = 5,
  kRenderEnd = 6,
  kSceneBegin = 7,
  kSceneTranslucent = 8,
  kSceneComposite = 9,
  kPhase = 0x100,
};

// The render phases that mean something for the markers.
constexpr uint32_t kPhaseScene = 0x800;
constexpr uint32_t kPhaseTranslucent = 0x100000;
constexpr uint32_t kPhaseComposite = 0x04000000;
constexpr uint32_t kPhasePost = 0x08000000;
constexpr uint32_t kPhaseTonemap = 0x10000000;
constexpr uint32_t kPhaseUI = 0x20000000;

constexpr uint32_t kD3DDevicePointer = 0x82839254;
constexpr uint32_t kDeviceWritePointer = 48;
constexpr uint32_t kDeviceWriteLimit = 56;

std::atomic<size_t> g_render_thread{0};
uint32_t g_frame = 0;
uint32_t g_markers_dropped = 0;
uint32_t g_markers_made_room = 0;

size_t ThisThread() {
  return std::hash<std::thread::id>{}(std::this_thread::get_id());
}

uint64_t NowMicros() {
  return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}

const char* PhaseName(uint32_t phase) {
  switch (phase) {
    case 0x00000001u: return "PrePass_FastOff";
    case 0x00000002u: return "Reflection";
    case 0x00000004u: return "EnvMap0";
    case 0x00000008u: return "EnvMap1";
    case 0x00000020u: return "SunShadow0";
    case 0x00000040u: return "SunShadow1";
    case 0x00000080u: return "SunShadow2";
    case 0x00000100u: return "SunShadow3";
    case 0x00000400u: return "NightShadow";
    case kPhaseScene: return "MainScene";
    case 0x00001000u: return "Phase1000_FastOff";
    case 0x00010000u: return "VehiclePass";
    case 0x00020000u: return "Phase20000_Heavy";
    case 0x00080000u: return "Phase80000_Heavy";
    case kPhaseTranslucent: return "Translucent";
    case 0x00400000u: return "Menu4x_FastOff";
    case kPhaseComposite: return "Composite";
    case kPhasePost: return "Post";
    case kPhaseTonemap: return "Tonemap";
    case kPhaseUI: return "UI";
    default: return "Other";
  }
}

struct PhaseAcc {
  uint64_t us = 0;
  uint64_t calls = 0;
};
std::mutex g_phase_mu;
std::unordered_map<uint32_t, PhaseAcc> g_phase_stats;
uint64_t g_phase_frames = 0;
uint32_t g_last_active_mask = UINT32_MAX;
uint32_t g_last_skipped_mask = UINT32_MAX;
uint32_t g_logged_phase_bits = 0;
uint32_t g_cur_phase_bit = 0;
uint64_t g_cur_phase_start_us = 0;

void CloseCurrentPhaseLocked() {
  if (g_cur_phase_bit != 0 && g_cur_phase_start_us != 0) {
    const uint64_t dt = NowMicros() - g_cur_phase_start_us;
    auto& s = g_phase_stats[g_cur_phase_bit];
    s.us += dt;
    ++s.calls;
  }
  g_cur_phase_bit = 0;
  g_cur_phase_start_us = 0;
}

uint32_t LoadBe32(const uint8_t* base, uint32_t address) {
  const uint8_t* p = base + address;
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

void StoreBe32(uint8_t* base, uint32_t address, uint32_t value) {
  uint8_t* p = base + address;
  p[0] = uint8_t(value >> 24);
  p[1] = uint8_t(value >> 16);
  p[2] = uint8_t(value >> 8);
  p[3] = uint8_t(value);
}

void EmitMarker(PPCContext& ctx, uint8_t* base, uint32_t kind, uint32_t value) {
  if (!REXCVAR_GET(mcla_render_markers) || g_render_thread.load() != ThisThread()) {
    return;
  }
  const uint32_t device = LoadBe32(base, kD3DDevicePointer);
  uint32_t put = device >= 0x10000 ? LoadBe32(base, device + kDeviceWritePointer) : 0;
  if (put >= 0x10000 && put > LoadBe32(base, device + kDeviceWriteLimit)) {
    // Make room as the game's own writers do; the caller's registers are kept.
    PPCContext saved = ctx;
    ctx.r3.u64 = device;
    sub_82412710(ctx, base);
    put = ctx.r3.u32;
    ctx = saved;
    // The context's FPSCR is only a cache of the host's MXCSR: the call may
    // have changed the flush-to-zero mode (sub_82412ED0 turns it off), and
    // the copy put back above no longer says what MXCSR holds, so the
    // recompiled code would skip setting it. Put MXCSR back to the caller's
    // rounding and flush modes too.
    ctx.fpscr.restoreGuestBits(saved.fpscr.csr);
    // Logged at 1, 2, 4, 8... times. (The count is read once: ++x & (x - 1) in
    // one expression reads and modifies x unsequenced.)
    const uint32_t made_room = ++g_markers_made_room;
    if (!(made_room & (made_room - 1))) {
      REXLOG_INFO("Render markers: made room in the command buffer {} times", made_room);
    }
  }
  if (put < 0x10000) {
    const uint32_t dropped = ++g_markers_dropped;
    if (!(dropped & (dropped - 1))) {
      REXLOG_WARN("Render markers: {} skipped (no command buffer)", dropped);
    }
    return;
  }
  StoreBe32(base, put + 4, 0xC0021000);  // type 3, NOP, 3 words
  StoreBe32(base, put + 8, 0x5245584D);  // 'REXM'
  StoreBe32(base, put + 12, kind);
  StoreBe32(base, put + 16, value);
  StoreBe32(base, device + kDeviceWritePointer, put + 16);
}

}  // namespace

// The frame's rendering: the thread that calls it is the one that draws.
extern "C" REX_FUNC(sub_822C0980) {
  static std::once_flag s_render_pinned;
  std::call_once(s_render_pinned, [] { mcla::threads::PinCurrentThreadPerf("RAGE Render", -2); });
  g_render_thread.store(ThisThread());
  MclaAspectPhase(base, 0);
  EmitMarker(ctx, base, kFrameBegin, ++g_frame);
  {
    mcla::PauseWorldRenderScope pause_world(base);
    __imp__sub_822C0980(ctx, base);
  }
  {
    std::lock_guard<std::mutex> lock(g_phase_mu);
    CloseCurrentPhaseLocked();
    ++g_phase_frames;
  }
  MclaAspectPhase(base, 0);
  EmitMarker(ctx, base, kFrameEnd, g_frame);
}

namespace mcla {
bool ConsumeRenderPhaseSummary(std::string& out) {
  std::unordered_map<uint32_t, PhaseAcc> stats;
  uint64_t frames = 0;
  {
    std::lock_guard<std::mutex> lock(g_phase_mu);
    if (g_phase_stats.empty() && g_phase_frames == 0) return false;
    stats.swap(g_phase_stats);
    frames = std::exchange(g_phase_frames, 0);
  }
  std::vector<uint32_t> phases;
  phases.reserve(stats.size());
  for (const auto& [phase, _] : stats) phases.push_back(phase);
  std::sort(phases.begin(), phases.end());
  const double denom = std::max<uint64_t>(1, frames) * 1000.0;
  out = "frames=" + std::to_string(frames);
  for (uint32_t phase : phases) {
    const PhaseAcc& acc = stats.at(phase);
    char entry[96];
    std::snprintf(entry, sizeof(entry), " %s(0x%X)=%.2fms(%llu)", PhaseName(phase), phase,
                  double(acc.us) / denom, static_cast<unsigned long long>(acc.calls));
    out += entry;
  }
  return true;
}
}  // namespace mcla

// The render phase loop; what is drawn after it in the frame (Bink movies) is
// over the finished picture.
//
// It draws the phases that are set in the renderer's mask of enabled phases
// (renderer + 448: the game's own "noshadows" clears some, and so does
// src/perf_options.cpp for shadows off), read after the loop starts, so
// clearing bits here leaves those phases out of this frame: their draws, and the
// resolves into the textures that later phases sample, which keep what they had.
// The bits are put back afterwards.
extern "C" REX_FUNC(sub_822E6408) {
  constexpr uint32_t kRendererPhaseEnableMask = 448;
  const uint32_t renderer = ctx.r3.u32;
  uint32_t left_out = 0;
  if (renderer >= 0x10000 && g_render_thread.load() == ThisThread()) {
    const uint32_t skip = MclaRenderPhasesToSkip();
    const uint32_t mask = LoadBe32(base, renderer + kRendererPhaseEnableMask);
    if (skip) {
      left_out = mask & skip;
      if (left_out) {
        StoreBe32(base, renderer + kRendererPhaseEnableMask, mask & ~left_out);
      }
    }
    const uint32_t active_mask = mask & ~left_out;
    if (active_mask != g_last_active_mask || left_out != g_last_skipped_mask) {
      g_last_active_mask = active_mask;
      g_last_skipped_mask = left_out;
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Info, "RENDER",
                              "Render phase mask active=%08X skipped=%08X", active_mask, left_out);
    }
  }
  __imp__sub_822E6408(ctx, base);
  if (left_out) {
    StoreBe32(base, renderer + kRendererPhaseEnableMask,
              LoadBe32(base, renderer + kRendererPhaseEnableMask) | left_out);
  }
  {
    std::lock_guard<std::mutex> lock(g_phase_mu);
    CloseCurrentPhaseLocked();
  }
  EmitMarker(ctx, base, kRenderEnd, g_frame);
}

// The start of a render phase (r3 = the renderer, r4 = the phase bit).
extern "C" REX_FUNC(sub_822E55D0) {
  const uint32_t phase = ctx.r4.u32;
  if (g_render_thread.load() == ThisThread()) {
    if (phase && (g_logged_phase_bits & phase) != phase) {
      g_logged_phase_bits |= phase;
      mcla::logx::WriteObject(mcla::logx::ObjSeverity::Info, "RENDER",
                              "Render phase invoked: bit=%08X (%s)", phase, PhaseName(phase));
    }
    std::lock_guard<std::mutex> lock(g_phase_mu);
    CloseCurrentPhaseLocked();
    g_cur_phase_bit = phase;
    g_cur_phase_start_us = NowMicros();
  }
  MclaAspectPhase(base, 0);
  if (phase == kPhaseScene) {
    EmitMarker(ctx, base, kSceneBegin, phase);
  } else if (phase == kPhaseTranslucent) {
    EmitMarker(ctx, base, kSceneTranslucent, phase);
  } else if (phase == kPhaseComposite) {
    EmitMarker(ctx, base, kSceneComposite, phase);
  } else if (phase == kPhasePost) {
    EmitMarker(ctx, base, kSceneEnd, phase);
  } else if (phase == kPhaseTonemap) {
    EmitMarker(ctx, base, kTonemapBegin, phase);
  } else if (phase == kPhaseUI) {
    EmitMarker(ctx, base, kUIBegin, phase);
  }
  if (REXCVAR_GET(mcla_render_markers_all_phases)) {
    EmitMarker(ctx, base, kPhase, phase);
  }
  __imp__sub_822E55D0(ctx, base);
  MclaAspectPhase(base, phase);
}
