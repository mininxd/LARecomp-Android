#pragma once
// Zero-risk shadow parity comparator & single-line telemetry formatter for D3D9VulkanRuntime.
// Lets us verify 1:1 draw/pass/resolve counts against ReXGlue's live counters before switching
// live presentation onto d3d9_vk.

#include <cstdint>
#include <string>

#include "d3d9_frame_graph.hpp"
#include "d3d9_runtime_bridge.hpp"

namespace mcla::d3d9_vk {

struct ReferenceFrameCounters {
  uint64_t draws = 0;
  uint64_t render_passes = 0;
  uint64_t resolves = 0;
};

struct ShadowParityReport {
  bool exact_draw_match = false;
  int64_t draw_delta = 0;
  int64_t pass_delta = 0;
  int64_t resolve_delta = 0;
};

ShadowParityReport CompareShadowVsReference(const RuntimeStats& shadow,
                                            const ReferenceFrameCounters& ref);

// Formats a driver_log.txt-compatible telemetry line for runtime diagnostics.
std::string FormatTelemetryLine(const RuntimeStats& rt, const FrameGraphStats& fg);

}  // namespace mcla::d3d9_vk
