#include "d3d9_guest_adapter.hpp"

#include <cstdio>

namespace mcla::d3d9_vk {

namespace {
const char* ModeName(BridgeMode m) {
  switch (m) {
    case BridgeMode::kDisabled: return "disabled";
    case BridgeMode::kShadowCapture: return "shadow";
    case BridgeMode::kActiveVulkan: return "active_vk";
  }
  return "unknown";
}
}  // namespace

ShadowParityReport CompareShadowVsReference(const RuntimeStats& shadow,
                                            const ReferenceFrameCounters& ref) {
  ShadowParityReport out{};
  out.draw_delta = static_cast<int64_t>(shadow.submitted_draws) - static_cast<int64_t>(ref.draws);
  out.pass_delta =
      static_cast<int64_t>(shadow.render_passes) - static_cast<int64_t>(ref.render_passes);
  out.resolve_delta = static_cast<int64_t>(shadow.resolves) - static_cast<int64_t>(ref.resolves);
  out.exact_draw_match = (out.draw_delta == 0);
  return out;
}

std::string FormatTelemetryLine(const RuntimeStats& rt, const FrameGraphStats& fg) {
  char buf[320];
  std::snprintf(
      buf, sizeof(buf),
      "[D3D9_VK] mode=%s frames=%llu draws=%llu skip_state=%llu "
      "passes=%u->%u dont_care=%u elided_res=%u transient_d=%u "
      "barriers=%u/%u vdecl=%llu shdr=%llu vk_missing=%u",
      ModeName(rt.mode),
      static_cast<unsigned long long>(rt.frames_presented),
      static_cast<unsigned long long>(rt.submitted_draws),
      static_cast<unsigned long long>(rt.skipped_state_cmds),
      fg.original_passes, fg.active_passes, fg.dont_care_load_passes,
      fg.elided_resolves, fg.transient_depth_passes,
      fg.barriers_needed, fg.barriers_skipped,
      static_cast<unsigned long long>(rt.vdecl_cached),
      static_cast<unsigned long long>(rt.shader_disk_entries),
      rt.vk_dispatch_missing);
  return std::string(buf);
}

}  // namespace mcla::d3d9_vk
