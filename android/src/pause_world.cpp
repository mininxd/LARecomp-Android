#include "pause_world.h"
#include "pause_world_state.h"
#include "android_log.h"
#include "generated/default/mcla_init.h"

#include <chrono>
#include <cmath>
#include <cstring>

#include <rex/logging.h>
#include <rex/runtime.h>

namespace mcla {
namespace {

constexpr float kPauseWorldDistanceMetres = 10.0f;
constexpr uint32_t kCityRecordDistance = 268;
thread_local PauseWorldRenderState t_world;

float ReadFloat(const uint8_t* p) {
  const uint32_t bits = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
                        (uint32_t(p[2]) << 8) | p[3];
  float value;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

void WriteFloat(uint8_t* p, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof bits);
  for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(bits >> (24 - i * 8));
}

uint64_t NowMicros() {
  return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}

}  // namespace

PauseWorldRenderScope::PauseWorldRenderScope(const uint8_t* base) : previous_(t_world) {
  t_world = {base, PauseWorldActive(base), 0, 0};
  static thread_local bool was_active = false;
  if (t_world.active != was_active) {
    REXLOG_INFO("Pause world distance: {}",
                t_world.active ? "10 m city submission limit active" : "gameplay distance restored");
    logx::WriteDriver("INFO", "RENDER", "Pause world distance: %s",
                       t_world.active ? "10 m city submission limit active" : "gameplay distance restored");
    was_active = t_world.active;
  }
}

PauseWorldRenderScope::~PauseWorldRenderScope() {
  static thread_local uint64_t last_report = 0;
  const uint64_t now = NowMicros();
  if (t_world.active && t_world.tested && (!last_report || now - last_report >= 5'000'000)) {
    logx::WriteDriver("INFO", "RENDER",
                       "Pause world distance: limit=10m city_chunks=%u culled=%u retained=%u",
                       t_world.tested, t_world.culled, t_world.tested - t_world.culled);
    last_report = now;
  }
  t_world = previous_;
}

bool CullPauseWorldChunk(uint32_t record) {
  if (!t_world.active || record < 0x10000 || record >= 0xE0000000u ||
      kCityRecordDistance + 4 > 0xE0000000u - record) {
    return false;
  }
  ++t_world.tested;
  const float distance = ReadFloat(t_world.base + record + kCityRecordDistance);
  // 0x822D7FDC publishes the nearest horizontal bounds distance calculated
  // by sub_822D6B78, in linear world units. Keep unknown distances visible.
  const bool outside = std::isfinite(distance) && distance > kPauseWorldDistanceMetres;
  t_world.culled += outside;
  return outside;
}

void ClampPauseWorldView(uint8_t* base, uint32_t stack) {
  // sub_822C0320's temporary main-view near/far values are consumed by both
  // perspective and orthographic builders after this hook. Those builders
  // rebuild the guest CPU frustum as well as its projection. UI panels use
  // sub_82723ED8's separate views. Leave the game's persistent camera alone.
  if (!base || stack < 0x10000 || stack >= 0xE0000000u ||
      92 > 0xE0000000u - stack || !PauseWorldActive(base)) {
    return;
  }
  const float far_clip = ReadFloat(base + stack + 84);
  const float near_clip = ReadFloat(base + stack + 88);
  if (!std::isfinite(far_clip) || !std::isfinite(near_clip) ||
      near_clip < 0.0f || near_clip >= far_clip || far_clip <= kPauseWorldDistanceMetres) {
    return;
  }
  WriteFloat(base + stack + 84, kPauseWorldDistanceMetres);
  if (near_clip >= kPauseWorldDistanceMetres) WriteFloat(base + stack + 88, 1.0f);
}

}  // namespace mcla

// At 822D8F00, true takes the existing next-record path at 822D8F60 before
// either the main city draw or its auxiliary submission. No guest state changes.
bool mcla_pause_world_chunk(PPCRegister& r31) {
  return mcla::CullPauseWorldChunk(r31.u32);
}

void mcla_pause_world_clip(PPCRegister& r1) {
  auto* runtime = rex::Runtime::instance();
  mcla::ClampPauseWorldView(runtime ? runtime->virtual_membase() : nullptr, r1.u32);
}
