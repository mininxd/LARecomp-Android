#include "fps_overlay.h"

#ifdef __ANDROID__

#include "android_log.h"
#include "d3d9_vk/d3d9_debug_metrics.hpp"
#include "fps_counter.h"
#include "vulkan_perf_counters.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/presenter.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>

REXCVAR_DEFINE_BOOL(mcla_fps_overlay, true, "MCLA",
                    "Show mc3dr-style top-right FPS, frame time, CPU and GPU overlay");
REXCVAR_DEFINE_BOOL(mcla_fps_log, true, "MCLA",
                    "Log host-present FPS and interval percentiles every five seconds");
REXCVAR_DEFINE_BOOL(mcla_fps_continuous_ui, false, "MCLA",
                    "Repaint UI at display refresh even between guest frames (off saves mobile GPU present overhead)");
REXCVAR_DEFINE_BOOL(mcla_debug_overlay, true, "MCLA",
                    "Show mc3dr-style debug metrics (verts, tris, draws, batches, shaders) in FPS overlay");

namespace mcla {
bool ConsumeRenderPhaseSummary(std::string& out);
namespace {

#ifdef __ANDROID__
uint64_t CounterDelta(uint64_t current, uint64_t previous) {
  return current >= previous ? current - previous : current;
}

const char* ScenePathName(uint32_t path) {
  switch (path) {
    case 1:
      return "scaled";
    case 2:
      return "not_armed";
    case 3:
      return "msaa";
    case 4:
      return "surface_mismatch";
    case 5:
      return "no_targets";
    case 6:
      return "full_size";
    default:
      return "unknown";
  }
}
#endif

class PerfTelemetry {
 public:
  float SampleCpuPercent() {
    struct timespec ts_wall {}, ts_proc {};
    if (clock_gettime(CLOCK_MONOTONIC, &ts_wall) != 0 ||
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts_proc) != 0) {
      return last_cpu_pct_;
    }
    const int64_t now_wall = int64_t(ts_wall.tv_sec) * 1'000'000'000 + ts_wall.tv_nsec;
    const int64_t now_proc = int64_t(ts_proc.tv_sec) * 1'000'000'000 + ts_proc.tv_nsec;
    if (prev_wall_ns_ > 0 && now_wall > prev_wall_ns_ && now_proc >= prev_proc_ns_) {
      const int cores = std::max(1, SDL_GetNumLogicalCPUCores());
      const float pct = float(now_proc - prev_proc_ns_) * 100.0f /
                        (float(now_wall - prev_wall_ns_) * float(cores));
      last_cpu_pct_ = std::clamp(pct, 0.0f, 100.0f);
    }
    prev_wall_ns_ = now_wall;
    prev_proc_ns_ = now_proc;
    return last_cpu_pct_;
  }

  float SampleGpuPercent() {
    float gpu = 0.0f;
    if (SampleGpuSysfs(gpu)) {
      smoothed_gpu_pct_ = gpu;
      return gpu;
    }
    return -1.0f;
  }

  float SampleGpuVulkanMs(const VulkanPerformanceCounters& counters) {
    if (have_gpu_time_sample_ && counters.gpu_time_samples > prev_gpu_time_samples_) {
      const uint64_t elapsed_ns = CounterDelta(counters.gpu_time_ns, prev_gpu_time_ns_);
      const uint64_t samples = counters.gpu_time_samples - prev_gpu_time_samples_;
      if (samples) {
        last_gpu_vulkan_ms_ = float(double(elapsed_ns) / double(samples) / 1'000'000.0);
      }
    }
    prev_gpu_time_ns_ = counters.gpu_time_ns;
    prev_gpu_time_samples_ = counters.gpu_time_samples;
    have_gpu_time_sample_ = true;
    return last_gpu_vulkan_ms_;
  }

 private:
  static bool ReadSysfsPercent(const std::string& path, float& out) {
    std::ifstream f(path);
    std::string line;
    if (!std::getline(f, line)) return false;
    float v = -1.0f;
    if (std::sscanf(line.c_str(), "%f", &v) == 1 && v >= 0.0f && v <= 100.0f) {
      out = v;
      return true;
    }
    return false;
  }

  static bool ReadSysfsBusyPair(const std::string& path, float& out) {
    std::ifstream f(path);
    std::string line;
    if (!std::getline(f, line)) return false;
    unsigned long long busy = 0, total = 0;
    if (std::sscanf(line.c_str(), "%llu %llu", &busy, &total) == 2 && total > 0 && busy <= total) {
      out = float(busy) * 100.0f / float(total);
      return true;
    }
    return false;
  }

  bool SampleGpuSysfs(float& out) {
    if (gpu_sysfs_checked_) {
      if (gpu_sysfs_path_.empty()) return false;
      const bool ok = gpu_sysfs_pair_ ? ReadSysfsBusyPair(gpu_sysfs_path_, out)
                                      : ReadSysfsPercent(gpu_sysfs_path_, out);
      if (!ok) gpu_sysfs_path_.clear();
      return ok;
    }
    gpu_sysfs_checked_ = true;
    static constexpr const char* kPctPaths[] = {
        "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage",
        "/sys/class/kgsl/kgsl-3d0/gpu_load",
        "/sys/class/misc/mali0/device/utilization",
        "/sys/class/misc/mali0/device/gpu_busy",
        "/sys/devices/platform/mali.0/utilization",
        "/sys/devices/platform/13040000.mali/utilization",
        "/sys/devices/platform/13000000.mali/utilization",
        "/sys/devices/platform/14ac0000.mali/utilization",
        "/sys/devices/platform/1c500000.mali/utilization",
        "/sys/devices/platform/sprd_mali.0/utilization",
        "/sys/devices/platform/gpu/utilization",
        "/sys/kernel/debug/ged/hal/gpu_utilization",
        "/sys/module/ged/parameters/gpu_loading",
        "/sys/module/ged/parameters/gpu_dvfs_loading",
    };
    for (const char* p : kPctPaths) {
      if (ReadSysfsPercent(p, out)) {
        gpu_sysfs_path_ = p;
        gpu_sysfs_pair_ = false;
        return true;
      }
    }
    static constexpr const char* kBusyPaths[] = {
        "/sys/class/kgsl/kgsl-3d0/gpubusy",
        "/sys/devices/platform/soc/soc:qcom,kgsl-3d0/kgsl/kgsl-3d0/gpubusy",
    };
    for (const char* p : kBusyPaths) {
      if (ReadSysfsBusyPair(p, out)) {
        gpu_sysfs_path_ = p;
        gpu_sysfs_pair_ = true;
        return true;
      }
    }
    return false;
  }

  int64_t prev_wall_ns_ = 0;
  int64_t prev_proc_ns_ = 0;
  float last_cpu_pct_ = 0.0f;
  float smoothed_gpu_pct_ = -1.0f;
  uint64_t prev_gpu_time_ns_ = 0;
  uint64_t prev_gpu_time_samples_ = 0;
  float last_gpu_vulkan_ms_ = -1.0f;
  bool have_gpu_time_sample_ = false;
  bool gpu_sysfs_checked_ = false;
  std::string gpu_sysfs_path_;
  bool gpu_sysfs_pair_ = false;
};

class FpsOverlayDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit FpsOverlayDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

  bool RepaintsContinuously() const override {
    return REXCVAR_GET(mcla_fps_continuous_ui);
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    const bool overlay = REXCVAR_GET(mcla_fps_overlay);
    const bool logging = REXCVAR_GET(mcla_fps_log);
    if (!overlay && !logging) return;

    const auto now = std::chrono::steady_clock::now();
    if (now - sampled_ >= std::chrono::milliseconds(500)) {
      sampled_ = now;
      auto* runtime = rex::Runtime::instance();
      auto* graphics = runtime ? runtime->graphics_system() : nullptr;
      auto* presenter = graphics ? graphics->presenter() : nullptr;
      if (!presenter) return;

      auto times = presenter->GetRecentPresentationTimes();
      const uint64_t now_ns =
          std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
      const uint64_t cutoff = now_ns > 2'000'000'000 ? now_ns - 2'000'000'000 : 0;
      times.erase(times.begin(), std::lower_bound(times.begin(), times.end(), cutoff));
      fps_ = p50_ = p95_ = 0;
      if (times.size() >= 2 && times.back() > times.front()) {
        fps_ = double(times.size() - 1) * 1e9 / double(times.back() - times.front());
        std::vector<double> intervals;
        intervals.reserve(times.size() - 1);
        for (size_t i = 1; i < times.size(); ++i) {
          intervals.push_back(double(times[i] - times[i - 1]) / 1e6);
        }
        std::sort(intervals.begin(), intervals.end());
        p50_ = intervals[(intervals.size() - 1) / 2];
        p95_ = intervals[(intervals.size() * 95 + 99) / 100 - 1];
      }

      const auto game = GetGameUpdateStats();
      const double disp_fps = (game.samples > 0 && game.fps > 0.05) ? game.fps : fps_;
      const double disp_ms =
          (disp_fps > 0.05) ? (1000.0 / disp_fps) : (p50_ > 0.0 ? p50_ : 0.0);
      VulkanPerformanceCounters counters;
      graphics->GetPerformanceCounters(counters);
      counters_ = counters;
      cpu_pct_ = perf_.SampleCpuPercent();
      gpu_pct_ = perf_.SampleGpuPercent();
      gpu_vulkan_ms_ = perf_.SampleGpuVulkanMs(counters);
      mcla::d3d9_vk::DebugMetrics_UpdatePacing(
          static_cast<float>(disp_fps), static_cast<float>(disp_ms),
          static_cast<float>(p95_), cpu_pct_, gpu_vulkan_ms_);
      const auto debug_metrics = mcla::d3d9_vk::DebugMetrics_GetSnapshot();
      if (have_debug_metrics_) {
        debug_interval_ =
            mcla::d3d9_vk::DebugMetrics_GetInterval(debug_metrics, debug_metrics_);
      } else {
        // Start both sample windows here instead of showing startup totals.
        have_debug_metrics_ = true;
        last_logged_debug_metrics_ = debug_metrics;
        last_counters_ = counters;
        logged_ = now;
      }
      debug_metrics_ = debug_metrics;
      char gpu_reading[32];
      if (gpu_pct_ >= 0.0f) {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "%.0f%%", gpu_pct_);
      } else if (gpu_vulkan_ms_ >= 0.0f) {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "%.1fms", gpu_vulkan_ms_);
      } else {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "N/A");
      }
      const bool have_scene_resolution =
          counters.scene_render_width && counters.scene_render_height &&
          counters.scene_output_width && counters.scene_output_height;
      char res_reading[16];
      if (have_scene_resolution) {
        std::snprintf(res_reading, sizeof(res_reading), "%u%%", counters.scene_scale_percent);
      } else {
        std::snprintf(res_reading, sizeof(res_reading), "N/A");
      }
      const char* gpu_log_label =
          gpu_pct_ >= 0.0f ? "gpu_util" : (gpu_vulkan_ms_ >= 0.0f ? "gpu_queue_avg" : "gpu");
      const char* gpu_overlay_label = gpu_pct_ >= 0.0f ? "GPU" : "GPU queue avg";

      if (logging && now - logged_ >= std::chrono::seconds(5)) {
        const double log_interval_ms =
            std::chrono::duration<double, std::milli>(now - logged_).count();
        logged_ = now;
        const auto debug_interval = mcla::d3d9_vk::DebugMetrics_GetInterval(
            debug_metrics, last_logged_debug_metrics_);
        last_logged_debug_metrics_ = debug_metrics;
        VulkanPerformanceCounters delta{
            CounterDelta(counters.pipeline_waits, last_counters_.pipeline_waits),
            CounterDelta(counters.pipeline_wait_us, last_counters_.pipeline_wait_us),
            CounterDelta(counters.submission_thread_waits,
                         last_counters_.submission_thread_waits),
            CounterDelta(counters.submission_thread_wait_us,
                         last_counters_.submission_thread_wait_us),
            CounterDelta(counters.submissions, last_counters_.submissions),
            CounterDelta(counters.submit_us, last_counters_.submit_us),
            CounterDelta(counters.fence_waits, last_counters_.fence_waits),
            CounterDelta(counters.fence_wait_us, last_counters_.fence_wait_us),
            CounterDelta(counters.draws, last_counters_.draws),
            CounterDelta(counters.host_draws, last_counters_.host_draws),
            CounterDelta(counters.culled_draws, last_counters_.culled_draws),
            CounterDelta(counters.desc_cache_hits, last_counters_.desc_cache_hits),
            CounterDelta(counters.render_passes, last_counters_.render_passes),
            CounterDelta(counters.occ_queries, last_counters_.occ_queries),
            CounterDelta(counters.tight_area_saved_pixels,
                         last_counters_.tight_area_saved_pixels),
            CounterDelta(counters.full_area_pixels, last_counters_.full_area_pixels),
            CounterDelta(counters.rp_load_dont_care, last_counters_.rp_load_dont_care),
            CounterDelta(counters.draw_cpu_us, last_counters_.draw_cpu_us),
            CounterDelta(counters.resolves, last_counters_.resolves),
            CounterDelta(counters.clear_rects, last_counters_.clear_rects),
            CounterDelta(counters.placeholder_skips, last_counters_.placeholder_skips),
            CounterDelta(counters.shm_uploaded_bytes, last_counters_.shm_uploaded_bytes),
            CounterDelta(counters.shm_hot_uploaded_bytes, last_counters_.shm_hot_uploaded_bytes),
            CounterDelta(counters.shm_hot_pages, last_counters_.shm_hot_pages)};
        delta.index_binds = CounterDelta(counters.index_binds, last_counters_.index_binds);
        delta.index_bind_skips =
            CounterDelta(counters.index_bind_skips, last_counters_.index_bind_skips);
        delta.sampler_uses = CounterDelta(counters.sampler_uses, last_counters_.sampler_uses);
        delta.sampler_reuses =
            CounterDelta(counters.sampler_reuses, last_counters_.sampler_reuses);
        delta.gpu_time_ns = CounterDelta(counters.gpu_time_ns, last_counters_.gpu_time_ns);
        delta.gpu_time_samples =
            CounterDelta(counters.gpu_time_samples, last_counters_.gpu_time_samples);
        delta.scene_render_width = counters.scene_render_width;
        delta.scene_render_height = counters.scene_render_height;
        delta.scene_output_width = counters.scene_output_width;
        delta.scene_output_height = counters.scene_output_height;
        delta.scene_scale_percent = counters.scene_scale_percent;
        uint64_t stage_total_us = 0;
        for (int i = 0; i < 10; ++i) {
          delta.draw_stage_us[i] =
              CounterDelta(counters.draw_stage_us[i], last_counters_.draw_stage_us[i]);
          if (i < 9) {
            stage_total_us += delta.draw_stage_us[i];
          }
        }
        int stage_pct[9] = {};
        if (stage_total_us > 0) {
          for (int i = 0; i < 9; ++i) {
            stage_pct[i] = int((delta.draw_stage_us[i] * 100 + stage_total_us / 2) /
                               stage_total_us);
          }
        }
        last_counters_ = counters;
        const double area_saved_pct =
            delta.full_area_pixels > 0
                ? (100.0 * double(delta.tight_area_saved_pixels) / double(delta.full_area_pixels))
                : 0.0;
        REXLOG_INFO("host presentation (recent 2s): {:.2f} FPS, p50 {:.2f} ms, p95 {:.2f} ms; "
                    "{} samples, not display scanout", fps_, p50_, p95_, times.size());
        REXLOG_INFO(
            "Vulkan telemetry (5s): pipeline waits={} ({} us), submission handoff waits={} ({} us), "
            "fence waits={} ({} us), submissions={} ({} us), draws={} host_draws={} culled={} "
            "desc_hits={} rp={} occ_q={} rp_dontcare={} area_saved={:.1f}% draw_cpu={} us "
            "resolves={} clears={} pskip={} shm={} KB hot_shm={} KB hot_pages={} "
            "index_binds={} skips={} sampler_uses={} reuses={} "
            "stage%(1/16)=[{},{},{},{},{},{},{},{},{}]",
            delta.pipeline_waits, delta.pipeline_wait_us, delta.submission_thread_waits,
            delta.submission_thread_wait_us, delta.fence_waits, delta.fence_wait_us,
            delta.submissions, delta.submit_us, delta.draws, delta.host_draws,
            delta.culled_draws, delta.desc_cache_hits, delta.render_passes, delta.occ_queries,
            delta.rp_load_dont_care, area_saved_pct, delta.draw_cpu_us, delta.resolves,
            delta.clear_rects, delta.placeholder_skips, delta.shm_uploaded_bytes >> 10,
            delta.shm_hot_uploaded_bytes >> 10, delta.shm_hot_pages, delta.index_binds,
            delta.index_bind_skips, delta.sampler_uses, delta.sampler_reuses, stage_pct[0],
            stage_pct[1], stage_pct[2], stage_pct[3], stage_pct[4], stage_pct[5],
            stage_pct[6], stage_pct[7], stage_pct[8]);
        mcla::logx::WriteDriver(
            "INFO", "RUNTIME",
            "present=%.2f FPS p50=%.2fms p95=%.2fms (%zu samples) | game=%.1f FPS p95=%.1fms (%zu samples) | res=%s target=%u path=%s msaa=%u scene=%ux%u output=%ux%u cpu=%.0f%% %s=%s gpu_queue=%llu us/%llu submissions | pipeline_wait=%llu us/%llu | submission_handoff=%llu us/%llu | fence_wait=%llu us/%llu | submits=%llu/%llu us | draw_cpu=%llu us draws=%llu/%llu culled=%llu desc_hits=%llu rp=%llu occ_q=%llu dontcare=%llu area_saved=%.1f%% | resolves=%llu clears=%llu pskip=%llu shm=%llu/%llu KB hot_pages=%llu | idx_bind=%llu skip=%llu | samp_use=%llu reuse=%llu | stages(1/16)=pre:%d samp:%d texrt:%d pipe:%d state:%d bind:%d sync:%d rec:%d post:%d",
            fps_, p50_, p95_, times.size(), game.fps, game.p95_ms, game.samples, res_reading,
            counters.scene_target_percent, ScenePathName(counters.scene_path),
            counters.scene_msaa_samples, counters.scene_render_width, counters.scene_render_height,
            counters.scene_output_width, counters.scene_output_height, cpu_pct_, gpu_log_label,
            gpu_reading,
            static_cast<unsigned long long>(delta.gpu_time_ns / 1000),
            static_cast<unsigned long long>(delta.gpu_time_samples),
            static_cast<unsigned long long>(delta.pipeline_wait_us),
            static_cast<unsigned long long>(delta.pipeline_waits),
            static_cast<unsigned long long>(delta.submission_thread_wait_us),
            static_cast<unsigned long long>(delta.submission_thread_waits),
            static_cast<unsigned long long>(delta.fence_wait_us),
            static_cast<unsigned long long>(delta.fence_waits),
            static_cast<unsigned long long>(delta.submissions),
            static_cast<unsigned long long>(delta.submit_us),
            static_cast<unsigned long long>(delta.draw_cpu_us),
            static_cast<unsigned long long>(delta.draws),
            static_cast<unsigned long long>(delta.host_draws),
            static_cast<unsigned long long>(delta.culled_draws),
            static_cast<unsigned long long>(delta.desc_cache_hits),
            static_cast<unsigned long long>(delta.render_passes),
            static_cast<unsigned long long>(delta.occ_queries),
            static_cast<unsigned long long>(delta.rp_load_dont_care),
            area_saved_pct,
            static_cast<unsigned long long>(delta.resolves),
            static_cast<unsigned long long>(delta.clear_rects),
            static_cast<unsigned long long>(delta.placeholder_skips),
            static_cast<unsigned long long>(delta.shm_uploaded_bytes >> 10),
            static_cast<unsigned long long>(delta.shm_hot_uploaded_bytes >> 10),
            static_cast<unsigned long long>(delta.shm_hot_pages),
            static_cast<unsigned long long>(delta.index_binds),
            static_cast<unsigned long long>(delta.index_bind_skips),
            static_cast<unsigned long long>(delta.sampler_uses),
            static_cast<unsigned long long>(delta.sampler_reuses),
            stage_pct[0], stage_pct[1], stage_pct[2], stage_pct[3], stage_pct[4], stage_pct[5],
            stage_pct[6], stage_pct[7], stage_pct[8]);
        std::string phase_summary;
        if (ConsumeRenderPhaseSummary(phase_summary)) {
          mcla::logx::WriteDriver("INFO", "PHASES", "%s", phase_summary.c_str());
        }
        {
          const std::string dline = mcla::d3d9_vk::DebugMetrics_FormatReportLine(debug_metrics);
          if (std::FILE* ffp = std::fopen("/sdcard/mcla/frame_logs.txt", "a")) {
            std::fprintf(ffp,
                         "scope=interval interval_ms=%.0f presents=%u fps=%.2f p50=%.2fms p95=%.2fms "
                         "cpu=%.0f%% draws=%llu verts=%llu tris=%llu vk_draws=%llu "
                         "rp=%llu dontcare=%llu resolves=%llu pskip=%llu shm_kb=%llu/%llu hot=%llu\n",
                         log_interval_ms, debug_interval.frames, fps_, p50_, p95_, cpu_pct_,
                         static_cast<unsigned long long>(debug_interval.draws),
                         static_cast<unsigned long long>(debug_interval.verts),
                         static_cast<unsigned long long>(debug_interval.tris),
                         static_cast<unsigned long long>(delta.draws),
                         static_cast<unsigned long long>(delta.render_passes),
                         static_cast<unsigned long long>(delta.rp_load_dont_care),
                         static_cast<unsigned long long>(delta.resolves),
                         static_cast<unsigned long long>(delta.placeholder_skips),
                         static_cast<unsigned long long>(delta.shm_uploaded_bytes >> 10),
                         static_cast<unsigned long long>(delta.shm_hot_uploaded_bytes >> 10),
                         static_cast<unsigned long long>(delta.shm_hot_pages));
            std::fclose(ffp);
          }
          if (std::FILE* dfp = std::fopen("/sdcard/mcla/debug_metrics.txt", "w")) {
            std::fprintf(dfp, "%s\n", dline.c_str());
            std::fclose(dfp);
          }
        }
        if (game.samples > 0 && (game.fps < 12.0 || game.p95_ms > 150.0)) {
          const mcla::logx::ObjSeverity psev =
              (game.fps < 5.0 || game.p95_ms > 350.0) ? mcla::logx::ObjSeverity::Error
                                                      : mcla::logx::ObjSeverity::Warn;
          const bool escalated = (psev == mcla::logx::ObjSeverity::Error && !last_perf_error_);
          if (escalated || now - perf_logged_ >= std::chrono::seconds(15)) {
            perf_logged_ = now;
            last_perf_error_ = (psev == mcla::logx::ObjSeverity::Error);
            mcla::logx::WriteObject(
                psev, "PERF",
                "Frame pacing bottleneck: game=%.1f FPS p95=%.1f ms (present=%.1f FPS res=%s cpu=%.0f%% %s=%s)",
                game.fps, game.p95_ms, fps_, res_reading, cpu_pct_, gpu_log_label, gpu_reading);
          }
        }
      }
    }

    if (overlay) {
      const auto game = GetGameUpdateStats();
      const double disp_fps = (game.samples > 0 && game.fps > 0.05) ? game.fps : fps_;
      const double disp_ms =
          (disp_fps > 0.05) ? (1000.0 / disp_fps) : (p50_ > 0.0 ? p50_ : 0.0);
      const int fps_i = std::max(0, int(std::lround(disp_fps)));
      const int cpu_i = std::clamp(int(std::lround(cpu_pct_)), 0, 100);
      char gpu_reading[32];
      if (gpu_pct_ >= 0.0f) {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "%.0f%%", gpu_pct_);
      } else if (gpu_vulkan_ms_ >= 0.0f) {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "%.1fms", gpu_vulkan_ms_);
      } else {
        std::snprintf(gpu_reading, sizeof(gpu_reading), "N/A");
      }
      const bool have_scene_resolution =
          counters_.scene_render_width && counters_.scene_render_height &&
          counters_.scene_output_width && counters_.scene_output_height;
      char res_reading[16];
      if (have_scene_resolution) {
        std::snprintf(res_reading, sizeof(res_reading), "%u%%", counters_.scene_scale_percent);
      } else {
        std::snprintf(res_reading, sizeof(res_reading), "N/A");
      }
      const char* gpu_overlay_label = gpu_pct_ >= 0.0f ? "GPU" : "GPU queue avg/submission";
      const bool show_debug = REXCVAR_GET(mcla_debug_overlay);
      const std::string debug_line =
          show_debug ? mcla::d3d9_vk::DebugMetrics_FormatOverlayLine(
                           debug_interval_, debug_metrics_)
                     : std::string();
      char text[384];
      if (have_scene_resolution) {
        if (show_debug) {
          std::snprintf(text, sizeof(text),
                        "FPS: %d (%.1f ms)  |  CPU: %d%%  |  %s: %s\n"
                        "Scene: %ux%u, output %ux%u (%s)\n%s",
                        fps_i, disp_ms, cpu_i, gpu_overlay_label, gpu_reading,
                        counters_.scene_render_width, counters_.scene_render_height,
                        counters_.scene_output_width, counters_.scene_output_height, res_reading,
                        debug_line.c_str());
        } else {
          std::snprintf(text, sizeof(text),
                        "FPS: %d (%.1f ms)  |  CPU: %d%%  |  %s: %s\nScene: %ux%u, output %ux%u (%s)",
                        fps_i, disp_ms, cpu_i, gpu_overlay_label, gpu_reading,
                        counters_.scene_render_width, counters_.scene_render_height,
                        counters_.scene_output_width, counters_.scene_output_height, res_reading);
        }
      } else {
        if (show_debug) {
          std::snprintf(text, sizeof(text),
                        "FPS: %d (%.1f ms)  |  CPU: %d%%  |  %s: %s\nScene: N/A\n%s",
                        fps_i, disp_ms, cpu_i, gpu_overlay_label, gpu_reading,
                        debug_line.c_str());
        } else {
          std::snprintf(text, sizeof(text),
                        "FPS: %d (%.1f ms)  |  CPU: %d%%  |  %s: %s\nScene: N/A",
                        fps_i, disp_ms, cpu_i, gpu_overlay_label, gpu_reading);
        }
      }

      // Copy mc3dr DisplayLogsOverlay top-right dark rounded pill styling.
      const float k = std::max(1.0f, ImGui::GetFontSize() / 13.0f);
      const float pad_h = 8.0f * k;
      const float pad_v = 5.0f * k;
      const ImVec2 size = ImGui::CalcTextSize(text);
      const float box_w = size.x + pad_h * 2.0f;
      const float box_h = size.y + pad_v * 2.0f;
      const float right_x = io.DisplaySize.x - 12.0f * k;
      const float x0 = std::max(8.0f * k, right_x - box_w);
      const float y0 = 10.0f * k;
      const float x1 = x0 + box_w;
      const float y1 = y0 + box_h;

      auto* draw = ImGui::GetForegroundDrawList();
      draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(10, 10, 10, 143), 6.0f * k);
      draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(70, 70, 70, 107), 6.0f * k, 0,
                    std::max(1.0f, 1.0f * k));
      draw->AddText(ImVec2(x0 + pad_h, y0 + pad_v), IM_COL32(255, 255, 255, 219), text);
    }
  }

 private:
  std::chrono::steady_clock::time_point sampled_{}, logged_{}, perf_logged_{};
  double fps_ = 0, p50_ = 0, p95_ = 0;
  float cpu_pct_ = 0.0f, gpu_pct_ = -1.0f, gpu_vulkan_ms_ = -1.0f;
  bool last_perf_error_ = false;
  VulkanPerformanceCounters last_counters_{};
  VulkanPerformanceCounters counters_{};
  mcla::d3d9_vk::DebugMetricsSnapshot last_logged_debug_metrics_{};
  mcla::d3d9_vk::DebugMetricsSnapshot debug_metrics_{};
  mcla::d3d9_vk::DebugMetricsInterval debug_interval_{};
  bool have_debug_metrics_ = false;
  PerfTelemetry perf_{};
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateFpsOverlayDialog(rex::ui::ImGuiDrawer* drawer) {
  return std::make_unique<FpsOverlayDialog>(drawer);
}

}  // namespace mcla

#else

namespace mcla {
std::unique_ptr<rex::ui::ImGuiDialog> CreateFpsOverlayDialog(rex::ui::ImGuiDrawer*) {
  return nullptr;
}
}  // namespace mcla

#endif
