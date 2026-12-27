#include "d3d9_log_detector.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mcla::d3d9_vk {

namespace {

bool ExtractDoubleAfter(const std::string& s, const char* key, double& out) {
  const size_t pos = s.find(key);
  if (pos == std::string::npos) return false;
  const char* start = s.c_str() + pos + std::strlen(key);
  char* end = nullptr;
  const double v = std::strtod(start, &end);
  if (end == start) return false;
  out = v;
  return true;
}

bool ExtractUintAfter(const std::string& s, const char* key, uint64_t& out) {
  const size_t pos = s.find(key);
  if (pos == std::string::npos) return false;
  const char* start = s.c_str() + pos + std::strlen(key);
  char* end = nullptr;
  const unsigned long long v = std::strtoull(start, &end, 10);
  if (end == start) return false;
  out = static_cast<uint64_t>(v);
  return true;
}

void PushFinding(LogDetectorReport& report, AnomalyKind kind, AnomalySeverity sev,
                 const char* tag, const std::string& msg) {
  report.findings.push_back(AnomalyFinding{kind, sev, tag, msg});
}

}  // namespace

bool ParseRuntimeLine(const std::string& line, RuntimeLogMetrics& out) {
  if (line.find("[RUNTIME]") == std::string::npos) return false;
  out = {};
  uint64_t tmp = 0;
  ExtractDoubleAfter(line, "present=", out.present_fps);
  ExtractDoubleAfter(line, "game=", out.game_fps);
  ExtractDoubleAfter(line, "p95=", out.p95_ms);
  if (ExtractUintAfter(line, "res=", tmp)) out.res_percent = static_cast<uint32_t>(tmp);
  if (ExtractUintAfter(line, "msaa=", tmp)) out.msaa = static_cast<uint32_t>(tmp);
  ExtractUintAfter(line, "fence_wait=", out.fence_wait_us);
  ExtractUintAfter(line, "submission_handoff=", out.handoff_wait_us);
  ExtractUintAfter(line, "pipeline_wait=", out.pipeline_wait_us);
  ExtractUintAfter(line, "rp=", out.render_passes);
  ExtractUintAfter(line, "resolves=", out.resolves);
  ExtractUintAfter(line, "pskip=", out.pskip);
  if (ExtractUintAfter(line, "pre:", tmp)) out.stage_pre_pct = static_cast<uint32_t>(tmp);
  if (ExtractUintAfter(line, "texrt:", tmp)) out.stage_texrt_pct = static_cast<uint32_t>(tmp);
  if (ExtractUintAfter(line, "sync:", tmp)) out.stage_sync_pct = static_cast<uint32_t>(tmp);
  return true;
}

void EvaluateRuntimeMetrics(const RuntimeLogMetrics& m, LogDetectorReport& report) {
  if (m.async_pipelines_on && !m.placeholder_pipelines_on) {
    PushFinding(
        report, AnomalyKind::kFastDrawConfigRisk, AnomalySeverity::kWarn, "CONFIG_ASYNC_SKIP",
        "vulkan_occlusion_query_async_pipelines=true with placeholder=false drops uncompiled car/world draws");
  }

  if (m.pskip > 0) {
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "pskip=%llu draws dropped while pipelines compiled async (missing cars/geometry!)",
                  static_cast<unsigned long long>(m.pskip));
    PushFinding(report, AnomalyKind::kAsyncPipelineDropStorm,
                m.pskip >= 50 ? AnomalySeverity::kError : AnomalySeverity::kWarn,
                "PSKIP_DROP", buf);
  }

  if (m.fence_wait_us >= 50000u || m.handoff_wait_us >= 50000u) {
    report.total_pacing_stalls++;
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "frame pacing stall: fence_wait=%.1fms handoff=%.1fms p95=%.1fms present=%.2f FPS",
                  double(m.fence_wait_us) / 1000.0, double(m.handoff_wait_us) / 1000.0,
                  m.p95_ms, m.present_fps);
    PushFinding(report, AnomalyKind::kFramePacingFenceStall, AnomalySeverity::kError,
                "PACING_STALL", buf);
  }

  if (m.pipeline_wait_us >= 15000u) {
    char buf[140];
    std::snprintf(buf, sizeof(buf),
                  "render thread stalled %.1fms waiting on VkPipeline compilation",
                  double(m.pipeline_wait_us) / 1000.0);
    PushFinding(report, AnomalyKind::kPipelineCompileWait, AnomalySeverity::kWarn,
                "PIPE_WAIT", buf);
  }

  if (m.stage_texrt_pct >= 25u) {
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "texrt=%u%% of draw CPU%s (heavy texture upload / RT churn)",
                  m.stage_texrt_pct,
                  m.no_hw_bcn ? " with software BCn->RGBA8 fallback" : "");
    PushFinding(report, AnomalyKind::kBcnSoftwareDecodePressure, AnomalySeverity::kWarn,
                "TEXRT_HOT", buf);
  }

  if (m.frames > 0) {
    const uint64_t rp_per_frame = m.render_passes / m.frames;
    const uint64_t res_per_frame = m.resolves / m.frames;
    if (rp_per_frame >= 60u || res_per_frame >= 15u) {
      char buf[160];
      std::snprintf(buf, sizeof(buf),
                    "TBDR churn: %llu render passes/frame, %llu resolves/frame",
                    static_cast<unsigned long long>(rp_per_frame),
                    static_cast<unsigned long long>(res_per_frame));
      PushFinding(report, AnomalyKind::kRenderPassExplosion, AnomalySeverity::kWarn,
                  "RP_CHURN", buf);
    }
  }

  if (m.res_percent == 100u && m.msaa >= 4u && m.present_fps > 0.0 && m.present_fps < 10.0) {
    char buf[140];
    std::snprintf(buf, sizeof(buf),
                  "fell back to res=100%% msaa=%ux (present=%.2f FPS, p95=%.1fms)",
                  m.msaa, m.present_fps, m.p95_ms);
    PushFinding(report, AnomalyKind::kMsaa100FallbackSpike, AnomalySeverity::kWarn,
                "MSAA4_100", buf);
  }
}

void InspectLogLine(const std::string& line, LogDetectorReport& report) {
  if (line.find("Placeholder skipped draw") != std::string::npos) {
    ++report.total_placeholder_skips;
    const size_t vs_pos = line.find("vs=");
    const std::string detail = (vs_pos != std::string::npos) ? line.substr(vs_pos) : line;
    PushFinding(report, AnomalyKind::kAsyncPipelineDropStorm, AnomalySeverity::kWarn,
                "PLACEHOLDER_SKIP", "dropped draw: " + detail);
    return;
  }

  if (line.find("cleared ") != std::string::npos &&
      line.find("stale slot(s) for destroyed texture") != std::string::npos) {
    ++report.total_vehicle_tex_clears;
    const size_t tex_pos = line.find("texture ");
    const std::string detail = (tex_pos != std::string::npos) ? line.substr(tex_pos) : line;
    PushFinding(report, AnomalyKind::kVehicleTextureCleared, AnomalySeverity::kWarn,
                "TEX_SLOT_CLEARED", detail);
    return;
  }

  if (line.find("k_DXT") != std::string::npos &&
      line.find("fallback format") != std::string::npos) {
    ++report.total_bcn_fallbacks;
    return;
  }

  RuntimeLogMetrics m{};
  if (ParseRuntimeLine(line, m)) {
    m.no_hw_bcn = (report.total_bcn_fallbacks > 0);
    EvaluateRuntimeMetrics(m, report);
  }
}

std::string FormatAnomalyFinding(const AnomalyFinding& f) {
  const char* sev = "INFO";
  if (f.severity == AnomalySeverity::kWarn) sev = "WARN";
  else if (f.severity == AnomalySeverity::kError) sev = "ERROR";
  return std::string("[DIAG_WATCHDOG] [") + sev + "] [" + f.tag + "] " + f.message;
}

}  // namespace mcla::d3d9_vk
