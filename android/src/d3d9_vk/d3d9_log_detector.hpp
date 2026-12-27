#pragma once
// Real-time & offline diagnostic anomaly detector for MCLA Android logs.
// Detects missing-car/texture causes (async pipeline skips, cleared vehicle textures,
// BCn software decode pressure) and frame-pacing stalls (fence waits, submission handoff,
// render-pass explosion, and 100%/4xMSAA fallback transitions).

#include <cstdint>
#include <string>
#include <vector>

namespace mcla::d3d9_vk {

enum class AnomalyKind : uint8_t {
  kNone = 0,
  kAsyncPipelineDropStorm,      // pskip > 0 / Placeholder skipped draw (missing cars/world!)
  kVehicleTextureCleared,       // freed_textures cleared a vehicle/stream texture slot
  kBcnSoftwareDecodePressure,   // No HW BCn + high texrt% CPU cost
  kFramePacingFenceStall,       // fence_wait or submission_handoff >= 50 ms
  kRenderPassExplosion,         // >= 60 render passes/frame or >= 15 resolves/frame
  kMsaa100FallbackSpike,        // Jumped to res=100% msaa=4 during gameplay/pause transition
  kPipelineCompileWait,         // pipeline_wait >= 15 ms blocking render thread
  kFastDrawConfigRisk,          // fastdraw or async_pipelines/placeholder mismatch
};

enum class AnomalySeverity : uint8_t {
  kInfo = 0,
  kWarn = 1,
  kError = 2,
};

struct AnomalyFinding {
  AnomalyKind kind = AnomalyKind::kNone;
  AnomalySeverity severity = AnomalySeverity::kInfo;
  std::string tag;
  std::string message;
};

struct RuntimeLogMetrics {
  double present_fps = 0.0;
  double game_fps = 0.0;
  double p95_ms = 0.0;
  uint32_t res_percent = 100;
  uint32_t msaa = 1;
  uint64_t fence_wait_us = 0;
  uint64_t handoff_wait_us = 0;
  uint64_t pipeline_wait_us = 0;
  uint64_t render_passes = 0;
  uint64_t resolves = 0;
  uint64_t pskip = 0;
  uint32_t frames = 0;
  uint32_t stage_texrt_pct = 0;
  uint32_t stage_pre_pct = 0;
  uint32_t stage_sync_pct = 0;
  bool no_hw_bcn = false;
  bool async_pipelines_on = false;
  bool placeholder_pipelines_on = false;
};

struct LogDetectorReport {
  std::vector<AnomalyFinding> findings;
  uint64_t total_placeholder_skips = 0;
  uint64_t total_vehicle_tex_clears = 0;
  uint64_t total_pacing_stalls = 0;
  uint64_t total_bcn_fallbacks = 0;
};

// Parses a single [RUNTIME] line from driver_log.txt into metrics.
bool ParseRuntimeLine(const std::string& line, RuntimeLogMetrics& out);

// Evaluates metrics against thresholds and appends structured anomaly findings.
void EvaluateRuntimeMetrics(const RuntimeLogMetrics& m, LogDetectorReport& report);

// Scans an individual log line (driver_log / app_logs / object_logs) for render/texture anomalies.
void InspectLogLine(const std::string& line, LogDetectorReport& report);

// Formats a finding as a compact single-line watchdog log entry.
std::string FormatAnomalyFinding(const AnomalyFinding& f);

}  // namespace mcla::d3d9_vk
