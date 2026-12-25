#include "dynamic_resolution.h"

#include "android_log.h"
#include "fps_counter.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <string>

REXCVAR_DEFINE_BOOL(
    mcla_dynamic_resolution, REX_PLATFORM_ANDROID != 0, "MCLA",
    "Dynamically scale 3D scene resolution (20%..100%) based on game update FPS")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(
    mcla_dynamic_res_min, 20, "MCLA",
    "Minimum dynamic resolution scale percentage (lowest 20%)")
    .range(20, 100)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(
    mcla_dynamic_res_max, 100, "MCLA",
    "Maximum dynamic resolution scale percentage")
    .range(20, 100)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(
    mcla_dynamic_res_start, REX_PLATFORM_ANDROID ? 50 : 100, "MCLA",
    "Initial scene resolution scale percentage when dynamic resolution starts")
    .range(20, 100)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(
    mcla_dynamic_res_target_fps, 30, "MCLA",
    "Target FPS for dynamic resolution scaling")
    .range(20, 60)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(
    mcla_dynamic_res_hold_sec, 4, "MCLA",
    "Seconds FPS must hold at target before stepping resolution up")
    .range(2, 20)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace mcla {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kWindow = std::chrono::milliseconds(1500);
constexpr auto kHitch = std::chrono::milliseconds(4000);
constexpr auto kSettle = std::chrono::milliseconds(700);
constexpr auto kCeilingFor = std::chrono::seconds(25);
constexpr auto kRaiseFailWindow = std::chrono::seconds(8);
constexpr uint32_t kStep = 5;

struct FpsBand {
  float drop_fps;
  float severe_fps;
  float raise_fps;
  float scale_ref;
};

FpsBand BandForTarget(float target) {
  if (target <= 35.0f) {
    return {std::max(18.0f, target - 6.0f), std::max(15.0f, target - 9.0f),
            std::max(20.0f, target - 3.0f), std::max(24.0f, target - 2.0f)};
  }
  return {target - 14.0f, target - 20.0f, target - 10.0f, target - 8.0f};
}

std::atomic<uint32_t> g_percent{100};
std::atomic<bool> g_initialized{false};

Clock::time_point g_window_start{};
Clock::time_point g_last_tick{};
Clock::time_point g_changed{};
Clock::time_point g_ceiling_until{};
uint32_t g_frames = 0;
uint32_t g_low_streak = 0;
uint32_t g_ceiling = 0;
bool g_raised = false;

uint32_t SnapStep(uint32_t p, uint32_t lo, uint32_t hi) {
  return std::clamp((p / kStep) * kStep, lo, hi);
}

void ApplyPercent(uint32_t to, bool up, Clock::time_point now, const char* reason) {
  const uint32_t prev = g_percent.exchange(to, std::memory_order_release);
  g_raised = up;
  g_changed = now;
  g_low_streak = 0;
  g_window_start = now + kSettle;
  g_frames = 0;
  if (prev != to) {
    rex::cvar::SetFlagByName("scene_resolution_percent", std::to_string(to));
    REXLOG_INFO("dynamic resolution: {}% -> {}% ({})", prev, to, reason);
    mcla::logx::WriteDriver("INFO", "DYNRES", "scale=%u%%->%u%% reason=%s", prev, to, reason);
  }
}

}  // namespace

void InitDynamicResolution() {
  const uint32_t lo = uint32_t(std::clamp(REXCVAR_GET(mcla_dynamic_res_min), 20, 100));
  const uint32_t hi = std::max(lo, uint32_t(std::clamp(REXCVAR_GET(mcla_dynamic_res_max), 20, 100)));
  if (!REXCVAR_GET(mcla_dynamic_resolution)) {
    g_percent.store(100, std::memory_order_release);
    g_initialized.store(true, std::memory_order_release);
    return;
  }
  const uint32_t initial =
      SnapStep(uint32_t(std::clamp(REXCVAR_GET(mcla_dynamic_res_start), 20, 100)), lo, hi);
  g_percent.store(initial, std::memory_order_release);
  rex::cvar::SetFlagByName("scene_resolution_percent", std::to_string(initial));
  const auto now = Clock::now();
  g_changed = now;
  g_last_tick = now;
  g_window_start = now + kSettle;
  g_frames = 0;
  g_initialized.store(true, std::memory_order_release);
  REXLOG_INFO("dynamic resolution: enabled (start={}%, range={}%..{}%, target={} FPS)", initial,
              lo, hi, REXCVAR_GET(mcla_dynamic_res_target_fps));
}

void TickDynamicResolution() {
  if (!g_initialized.load(std::memory_order_acquire)) {
    InitDynamicResolution();
  }
  if (!REXCVAR_GET(mcla_dynamic_resolution)) {
    if (g_percent.load(std::memory_order_relaxed) != 100) {
      g_percent.store(100, std::memory_order_release);
      rex::cvar::SetFlagByName("scene_resolution_percent", "100");
    }
    return;
  }

  const auto now = Clock::now();
  const auto since = now - g_last_tick;
  g_last_tick = now;

  if (since > kHitch || now < g_window_start) {
    g_window_start = std::max(now, g_window_start);
    g_frames = 0;
    return;
  }

  ++g_frames;
  const auto elapsed = now - g_window_start;
  if (elapsed < kWindow) {
    return;
  }

  const float window_fps = float(g_frames) / std::chrono::duration<float>(elapsed).count();
  const auto stats = GetGameUpdateStats();
  const float fps = (stats.samples >= 3 && stats.fps > 0.05) ? float(stats.fps) : window_fps;

  g_window_start = now;
  g_frames = 0;

  const uint32_t lo = uint32_t(std::clamp(REXCVAR_GET(mcla_dynamic_res_min), 20, 100));
  const uint32_t hi = std::max(lo, uint32_t(std::clamp(REXCVAR_GET(mcla_dynamic_res_max), 20, 100)));
  const uint32_t cur = std::clamp(g_percent.load(std::memory_order_relaxed), lo, hi);
  const float target = float(std::clamp(REXCVAR_GET(mcla_dynamic_res_target_fps), 20, 60));
  const FpsBand band = BandForTarget(target);

  if (fps < band.drop_fps) {
    if (cur <= lo) {
      g_low_streak = 0;
      return;
    }
    const bool just_raised_drop = g_raised && (now - g_changed < kRaiseFailWindow);
    const bool severe_drop = fps < band.severe_fps;
    ++g_low_streak;
    if (!just_raised_drop && !severe_drop && g_low_streak < 2u) {
      return;
    }
    const float ratio = std::max(0.20f, fps / band.scale_ref);
    uint32_t to = SnapStep(uint32_t(float(cur) * std::sqrt(ratio)), lo, hi);
    if (to >= cur) {
      to = (cur > lo + kStep) ? (cur - kStep) : lo;
    }
    to = std::clamp(to, lo, hi);
    if (just_raised_drop) {
      g_ceiling = cur;
      g_ceiling_until = now + kCeilingFor;
    }
    ApplyPercent(to, false, now, severe_drop ? "severe drop" : "below target");
    return;
  }

  g_low_streak = 0;
  if (fps < band.raise_fps || cur >= hi) {
    return;
  }
  const int hold_sec = std::clamp(REXCVAR_GET(mcla_dynamic_res_hold_sec), 2, 20);
  if (now - g_changed < std::chrono::seconds(hold_sec)) {
    return;
  }
  const uint32_t to = std::min(cur + kStep, hi);
  if (now < g_ceiling_until && to >= g_ceiling) {
    return;
  }
  ApplyPercent(to, true, now, "headroom");
}

uint32_t CurrentDynamicResolutionPercent() {
  return g_percent.load(std::memory_order_acquire);
}

bool IsDynamicResolutionActive() {
  return REXCVAR_GET(mcla_dynamic_resolution);
}

}  // namespace mcla
