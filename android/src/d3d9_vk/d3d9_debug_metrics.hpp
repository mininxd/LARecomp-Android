#pragma once
// mc3dr-style lock-free debug metrics collector for overlay (FPS/CPU/Verts/Tris/Draws)
// and persistent diagnostic logs (/sdcard/mcla/debug_metrics.txt, frame_logs.txt).

#include <cstdint>
#include <string>

namespace mcla::d3d9_vk {

struct DebugMetricsSnapshot {
  // Lifetime geometry & batch counters (since the last DebugMetrics_Reset).
  uint64_t draws = 0;
  uint64_t verts = 0;
  uint64_t tris = 0;
  uint64_t batches = 0;
  uint64_t merged_draws = 0;
  uint64_t elided_passes = 0;
  uint64_t dirty_skips = 0;

  // Device state & render-target churn.
  uint64_t rt_switches = 0;
  uint64_t ds_switches = 0;
  uint64_t vdecl_switches = 0;
  uint64_t tex_binds = 0;
  uint64_t const_uploads = 0;
  uint64_t clears = 0;
  uint64_t resolves = 0;
  uint64_t tiling_regions = 0;

  // Shader & SPIR-V / MSPV compression metrics.
  uint64_t shaders_captured = 0;
  uint64_t shaders_valid_spirv = 0;
  uint64_t shaders_placeholder_skip = 0;
  uint64_t mspv_raw_bytes = 0;
  uint64_t mspv_compressed_bytes = 0;
  uint64_t scale_only_forced = 0;

  // Shared-memory & dynamic arena efficiency.
  uint64_t shm_bytes_uploaded = 0;
  uint64_t shm_bytes_skipped = 0;
  uint32_t hot_pages = 0;
  uint64_t arena_bytes_used = 0;
  uint64_t arena_wraps = 0;

  // Live pacing / CPU / GPU (updated by fps_overlay.cpp).
  float fps = 0.0f;
  float frame_ms = 0.0f;
  float p95_ms = 0.0f;
  float cpu_pct = 0.0f;
  float gpu_ms = -1.0f;
  uint32_t frames = 0;
  uint64_t reset_count = 0;
};

// Geometry recorded between two snapshots, with the matching present count.
// These counts include draw submissions across all passes, not unique geometry.
struct DebugMetricsInterval {
  uint64_t draws = 0;
  uint64_t verts = 0;
  uint64_t tris = 0;
  uint64_t batches = 0;
  uint64_t merged_draws = 0;
  uint64_t rt_switches = 0;
  uint32_t frames = 0;
};

// Lock-free recording helpers (safe from PPC, render, and GPU threads).
void DebugMetrics_RecordDraw(uint64_t vert_count, uint64_t tri_count);
void DebugMetrics_RecordBatch(uint64_t merged_draws, uint64_t elided_passes, uint64_t dirty_skips);
void DebugMetrics_RecordRtSwitch();
void DebugMetrics_RecordDsSwitch();
void DebugMetrics_RecordVdeclSwitch();
void DebugMetrics_RecordTexBind();
void DebugMetrics_RecordConstUpload();
void DebugMetrics_RecordClear();
void DebugMetrics_RecordResolve();
void DebugMetrics_RecordTiling();
void DebugMetrics_RecordShader(bool valid_spirv, uint64_t raw_bytes, uint64_t compressed_bytes);
void DebugMetrics_RecordPlaceholderSkip();
void DebugMetrics_RecordScaleForced();
void DebugMetrics_RecordShmDiff(uint64_t uploaded_bytes, uint64_t skipped_bytes, uint32_t hot_pages);
void DebugMetrics_RecordArena(uint64_t peak_bytes, uint64_t wraps);
void DebugMetrics_UpdatePacing(float fps, float frame_ms, float p95_ms, float cpu_pct, float gpu_ms);
void DebugMetrics_RecordPresent();

DebugMetricsSnapshot DebugMetrics_GetSnapshot();
void DebugMetrics_Reset();
DebugMetricsInterval DebugMetrics_GetInterval(const DebugMetricsSnapshot& current,
                                              const DebugMetricsSnapshot& previous);

// Interval averages per recorded present, plus explicitly labeled shader totals.
std::string DebugMetrics_FormatOverlayLine(const DebugMetricsInterval& interval,
                                            const DebugMetricsSnapshot& totals);

// Lifetime counters and current gauges for /sdcard/mcla/debug_metrics.txt.
std::string DebugMetrics_FormatReportLine(const DebugMetricsSnapshot& s);

}  // namespace mcla::d3d9_vk
