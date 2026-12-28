// Standalone Android runtime diagnostic watchdog (zero edits to existing src/*.cpp files!).
// Audits active graphics/pipeline cvars and monitors live driver_log.txt / app_logs.txt
// for missing-car draws (pskip / Placeholder skipped), cleared vehicle texture slots,
// BCn software decode fallback pressure, and frame-pacing stalls.
// Writes compact findings to /sdcard/mcla/diag_watchdog.txt and logcat (tag: MCLA_DIAG).

#if defined(__ANDROID__)

#include "d3d9_vk/d3d9_debug_metrics.hpp"
#include "d3d9_vk/d3d9_log_detector.hpp"
#include "d3d9_vk/d3d9_rexglue_bridge.hpp"
#include "d3d9_vk/d3d9_shader_telemetry.hpp"

#include <android/log.h>
#include <dlfcn.h>
#include <link.h>
#include <rex/cvar.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

extern "C" uint32_t MclaMc3drShadow_FormatSummary(char* out_buf, uint32_t buf_size);

namespace {

constexpr const char* kWatchdogLogPath = "/sdcard/mcla/diag_watchdog.txt";
constexpr const char* kDriverLogPath = "/sdcard/mcla/driver_log.txt";
constexpr const char* kAppLogPath = "/sdcard/mcla/app_logs.txt";
constexpr const char* kShaderLogPath = "/sdcard/mcla/shader_logs.txt";
constexpr const char* kDebugMetricsPath = "/sdcard/mcla/debug_metrics.txt";
constexpr const char* kTexLogPath = "/sdcard/mcla/tex_logs.txt";

std::atomic<bool> g_started{false};
std::atomic<bool> g_rex_bound{false};

using SetD3D9VkCallbacksFn = void (*)(
    int (*)(uint32_t, uint32_t, uint32_t),
    void (*)(uint64_t, uint8_t, const uint32_t*, uint32_t),
    void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t,
             uint32_t, uint32_t, uint32_t, uint32_t),
    void (*)(uint32_t, uint32_t, uint32_t),
    void (*)());

struct PhdrSearchCtx {
  SetD3D9VkCallbacksFn fn = nullptr;
  char matched_path[256]{};
};

int FindGpuPluginSetter(struct dl_phdr_info* info, size_t /*size*/, void* data) {
  if (!info || !info->dlpi_name || !info->dlpi_name[0]) return 0;
  if (!std::strstr(info->dlpi_name, "librexgpu-xenos.so")) return 0;
  void* h = dlopen(info->dlpi_name, RTLD_NOLOAD | RTLD_LAZY);
  if (!h) return 0;
  void* sym = dlsym(h, "RexGlue_SetD3D9VkCallbacks");
  if (sym) {
    auto* ctx = static_cast<PhdrSearchCtx*>(data);
    ctx->fn = reinterpret_cast<SetD3D9VkCallbacksFn>(sym);
    std::snprintf(ctx->matched_path, sizeof(ctx->matched_path), "%s", info->dlpi_name);
    return 1;
  }
  return 0;
}

void AppendWatchdogLine(const std::string& line);

bool TryBindRexGlueCallbacks() {
  if (g_rex_bound.load(std::memory_order_acquire)) return true;
  SetD3D9VkCallbacksFn setter =
      reinterpret_cast<SetD3D9VkCallbacksFn>(dlsym(RTLD_DEFAULT, "RexGlue_SetD3D9VkCallbacks"));
  const char* method = "RTLD_DEFAULT";
  PhdrSearchCtx phdr_ctx{};
  if (!setter) {
    if (void* h = dlopen("librexgpu-xenos.so", RTLD_NOLOAD | RTLD_LAZY)) {
      setter = reinterpret_cast<SetD3D9VkCallbacksFn>(dlsym(h, "RexGlue_SetD3D9VkCallbacks"));
      method = "RTLD_NOLOAD";
    }
  }
  if (!setter) {
    dl_iterate_phdr(&FindGpuPluginSetter, &phdr_ctx);
    if (phdr_ctx.fn) {
      setter = phdr_ctx.fn;
      method = phdr_ctx.matched_path;
    }
  }
  if (!setter) return false;
  setter(&MclaD3D9Vk_RexGlueShouldForceScaleOnly, &MclaD3D9Vk_RexGlueOnShaderTranslated,
         &MclaD3D9Vk_RexGlueOnDraw, &MclaD3D9Vk_RexGlueOnResolve, &MclaD3D9Vk_RexGlueOnPresent);
  g_rex_bound.store(true, std::memory_order_release);
  char msg[320];
  std::snprintf(msg, sizeof(msg),
                "[DIAG_WATCHDOG] [INFO] [REX_BIND] bound RexGlue_SetD3D9VkCallbacks via %s",
                method);
  AppendWatchdogLine(msg);
  return true;
}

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
  // Bind live callbacks as soon as librexgpu-xenos.so is loaded (handles RTLD_LOCAL staging).
  for (uint32_t i = 0; i < 20u && !TryBindRexGlueCallbacks(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  if (std::FILE* fp = std::fopen(kWatchdogLogPath, "w")) {
    std::fprintf(fp, "[DIAG_WATCHDOG] [INFO] [INIT] MCLA runtime log detector active (rex_bound=%d)\n",
                 g_rex_bound.load(std::memory_order_acquire) ? 1 : 0);
    std::fclose(fp);
  }
  AuditActiveCvars();

  std::streampos driver_off = 0;
  std::streampos app_off = 0;
  mcla::d3d9_vk::LogDetectorReport report{};
  uint32_t tick = 0;

  while (true) {
    std::this_thread::sleep_for(std::chrono::seconds(3));
    if (!g_rex_bound.load(std::memory_order_acquire)) {
      TryBindRexGlueCallbacks();
    }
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
      // Calling MclaD3D9Vk_RexGlueFormatSummary pulls d3d9_rexglue_bridge.o strongly into libmain.so.
      char bridge_buf[320];
      if (MclaD3D9Vk_RexGlueFormatSummary(bridge_buf, sizeof(bridge_buf)) > 0u) {
        std::string bline = "[DIAG_WATCHDOG] [INFO] ";
        bline += bridge_buf;
        AppendWatchdogLine(bline);
      }
      char shadow_buf[384];
      if (MclaMc3drShadow_FormatSummary(shadow_buf, sizeof(shadow_buf)) > 0u) {
        std::string sline = "[DIAG_WATCHDOG] [INFO] ";
        sline += shadow_buf;
        AppendWatchdogLine(sline);
      }
      // Flush persistent shader_logs.txt, debug_metrics.txt, and tex_logs.txt snapshots.
      auto& shader_log = mcla::d3d9_vk::GetGlobalShaderTelemetryLog();
      shader_log.FlushToFile(kShaderLogPath);
      AppendWatchdogLine("[DIAG_WATCHDOG] [INFO] " + shader_log.FormatSummary());
      const std::string debug_line =
          mcla::d3d9_vk::DebugMetrics_FormatReportLine(mcla::d3d9_vk::DebugMetrics_GetSnapshot());
      if (std::FILE* dfp = std::fopen(kDebugMetricsPath, "w")) {
        std::fprintf(dfp, "%s\n", debug_line.c_str());
        std::fclose(dfp);
      }
      AppendWatchdogLine("[DIAG_WATCHDOG] [INFO] " + debug_line);
      if (std::FILE* tfp = std::fopen(kTexLogPath, "w")) {
        std::fprintf(tfp,
                     "# MCLA Texture Telemetry (tex_logs.txt)\n"
                     "# veh_tex_clears=%llu bcn_fallbacks=%llu\n",
                     static_cast<unsigned long long>(report.total_vehicle_tex_clears),
                     static_cast<unsigned long long>(report.total_bcn_fallbacks));
        for (const auto& f : report.findings) {
          if (f.kind == mcla::d3d9_vk::AnomalyKind::kVehicleTextureCleared ||
              f.kind == mcla::d3d9_vk::AnomalyKind::kBcnSoftwareDecodePressure) {
            std::fprintf(tfp, "%s\n", mcla::d3d9_vk::FormatAnomalyFinding(f).c_str());
          }
        }
        std::fclose(tfp);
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
