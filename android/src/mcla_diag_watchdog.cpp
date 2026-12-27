// Standalone Android runtime diagnostic watchdog (zero edits to existing src/*.cpp files!).
// Audits active graphics/pipeline cvars and monitors live driver_log.txt / app_logs.txt
// for missing-car draws (pskip / Placeholder skipped), cleared vehicle texture slots,
// BCn software decode fallback pressure, and frame-pacing stalls.
// Writes compact findings to /sdcard/mcla/diag_watchdog.txt and logcat (tag: MCLA_DIAG).

#if defined(__ANDROID__)

#include "d3d9_vk/d3d9_log_detector.hpp"
#include "d3d9_vk/d3d9_rexglue_bridge.hpp"

#include <android/log.h>
#include <rex/cvar.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

namespace {

constexpr const char* kWatchdogLogPath = "/sdcard/mcla/diag_watchdog.txt";
constexpr const char* kDriverLogPath = "/sdcard/mcla/driver_log.txt";
constexpr const char* kAppLogPath = "/sdcard/mcla/app_logs.txt";

std::atomic<bool> g_started{false};

void AppendWatchdogLine(const std::string& line) {
  __android_log_print(ANDROID_LOG_INFO, "MCLA_DIAG", "%s", line.c_str());
  std::FILE* fp = std::fopen(kWatchdogLogPath, "a");
  if (fp) {
    std::fprintf(fp, "%s\n", line.c_str());
    std::fclose(fp);
  }
}

void AuditActiveCvars() {
  static constexpr const char* kNames[] = {
      "mcla_fastdraw",
      "mcla_no_ao",
      "mcla_anti_aliasing",
      "mcla_dynamic_resolution",
      "mcla_parked_cars",
      "mcla_city_lod",
      "mcla_traffic_lod",
      "vulkan_occlusion_query_async_pipelines",
      "vulkan_occlusion_query_pipeline_wait_ms",
      "vulkan_async_placeholder_pipelines",
      "vulkan_startup_pipeline_warm_budget_ms",
      "vulkan_pipeline_cache_file",
      "scene_resolution_percent",
  };
  std::string line = "[DIAG_WATCHDOG] [INFO] [CVARS]";
  for (const char* name : kNames) {
    const std::string val = rex::cvar::GetFlagByName(name);
    line += " ";
    line += name;
    line += "=";
    line += val.empty() ? "<unset>" : val;
  }
  AppendWatchdogLine(line);

  mcla::d3d9_vk::RuntimeLogMetrics cfg{};
  cfg.async_pipelines_on = (rex::cvar::GetFlagByName("vulkan_occlusion_query_async_pipelines") == "true");
  cfg.placeholder_pipelines_on = (rex::cvar::GetFlagByName("vulkan_async_placeholder_pipelines") == "true");
  mcla::d3d9_vk::LogDetectorReport rep{};
  mcla::d3d9_vk::EvaluateRuntimeMetrics(cfg, rep);
  for (const auto& f : rep.findings) {
    AppendWatchdogLine(mcla::d3d9_vk::FormatAnomalyFinding(f));
  }
}

void TailNewLines(const char* path, std::streampos& offset,
                  mcla::d3d9_vk::LogDetectorReport& report) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return;
  in.seekg(0, std::ios::end);
  const std::streampos end_pos = in.tellg();
  if (end_pos < offset) {
    // Log file rotated/truncated on fresh launch.
    offset = 0;
  }
  if (end_pos <= offset) return;
  in.seekg(offset);
  std::string line;
  while (std::getline(in, line)) {
    const size_t before = report.findings.size();
    mcla::d3d9_vk::InspectLogLine(line, report);
    for (size_t i = before; i < report.findings.size(); ++i) {
      AppendWatchdogLine(mcla::d3d9_vk::FormatAnomalyFinding(report.findings[i]));
    }
  }
  offset = end_pos;
}

void WatchdogLoop() {
  // Let ReXGlue/SDL/logging finish boot before touching files or cvars.
  std::this_thread::sleep_for(std::chrono::seconds(4));
  if (std::FILE* fp = std::fopen(kWatchdogLogPath, "w")) {
    std::fprintf(fp, "[DIAG_WATCHDOG] [INFO] [INIT] MCLA runtime log detector active\n");
    std::fclose(fp);
  }
  AuditActiveCvars();

  std::streampos driver_off = 0;
  std::streampos app_off = 0;
  mcla::d3d9_vk::LogDetectorReport report{};
  uint32_t tick = 0;

  while (true) {
    std::this_thread::sleep_for(std::chrono::seconds(3));
    TailNewLines(kDriverLogPath, driver_off, report);
    TailNewLines(kAppLogPath, app_off, report);
    if ((++tick % 5u) == 0u) {
      char summary[256];
      std::snprintf(summary, sizeof(summary),
                    "[DIAG_WATCHDOG] [INFO] [SUMMARY] placeholder_skips=%llu "
                    "veh_tex_clears=%llu pacing_stalls=%llu bcn_fallbacks=%llu findings=%zu",
                    static_cast<unsigned long long>(report.total_placeholder_skips),
                    static_cast<unsigned long long>(report.total_vehicle_tex_clears),
                    static_cast<unsigned long long>(report.total_pacing_stalls),
                    static_cast<unsigned long long>(report.total_bcn_fallbacks),
                    report.findings.size());
      AppendWatchdogLine(summary);
      // Calling MclaD3D9Vk_RexGlueFormatSummary pulls d3d9_rexglue_bridge.o strongly into libmain.so
      // so ReXGlue's weak bridge hooks resolve live at runtime.
      char bridge_buf[320];
      if (MclaD3D9Vk_RexGlueFormatSummary(bridge_buf, sizeof(bridge_buf)) > 0u) {
        std::string bline = "[DIAG_WATCHDOG] [INFO] ";
        bline += bridge_buf;
        AppendWatchdogLine(bline);
      }
    }
  }
}

__attribute__((constructor)) void StartMclaDiagWatchdog() {
  if (!g_started.exchange(true, std::memory_order_acq_rel)) {
    std::thread(WatchdogLoop).detach();
  }
}

}  // namespace

#endif  // defined(__ANDROID__)
