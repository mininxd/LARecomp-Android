#include "d3d9_debug_metrics.hpp"

#include <atomic>
#include <cstdio>

namespace mcla::d3d9_vk {

namespace {

std::atomic<uint64_t> g_draws{0};
std::atomic<uint64_t> g_verts{0};
std::atomic<uint64_t> g_tris{0};
std::atomic<uint64_t> g_batches{0};
std::atomic<uint64_t> g_merged_draws{0};
std::atomic<uint64_t> g_elided_passes{0};
std::atomic<uint64_t> g_dirty_skips{0};

std::atomic<uint64_t> g_rt_switches{0};
std::atomic<uint64_t> g_ds_switches{0};
std::atomic<uint64_t> g_vdecl_switches{0};
std::atomic<uint64_t> g_tex_binds{0};
std::atomic<uint64_t> g_const_uploads{0};
std::atomic<uint64_t> g_clears{0};
std::atomic<uint64_t> g_resolves{0};
std::atomic<uint64_t> g_tiling_regions{0};

std::atomic<uint64_t> g_shaders_captured{0};
std::atomic<uint64_t> g_shaders_valid_spirv{0};
std::atomic<uint64_t> g_shaders_placeholder_skip{0};
std::atomic<uint64_t> g_mspv_raw_bytes{0};
std::atomic<uint64_t> g_mspv_compressed_bytes{0};
std::atomic<uint64_t> g_scale_only_forced{0};

std::atomic<uint64_t> g_shm_bytes_uploaded{0};
std::atomic<uint64_t> g_shm_bytes_skipped{0};
std::atomic<uint32_t> g_hot_pages{0};
std::atomic<uint64_t> g_arena_bytes_used{0};
std::atomic<uint64_t> g_arena_wraps{0};

std::atomic<float> g_fps{0.0f};
std::atomic<float> g_frame_ms{0.0f};
std::atomic<float> g_p95_ms{0.0f};
std::atomic<float> g_cpu_pct{0.0f};
std::atomic<float> g_gpu_ms{-1.0f};
std::atomic<uint32_t> g_frames{0};
std::atomic<uint64_t> g_reset_count{0};

}  // namespace

void DebugMetrics_RecordDraw(uint64_t vert_count, uint64_t tri_count) {
  g_draws.fetch_add(1u, std::memory_order_relaxed);
  g_verts.fetch_add(vert_count, std::memory_order_relaxed);
  g_tris.fetch_add(tri_count, std::memory_order_relaxed);
}

void DebugMetrics_RecordBatch(uint64_t merged_draws, uint64_t elided_passes, uint64_t dirty_skips) {
  g_batches.fetch_add(1u, std::memory_order_relaxed);
  g_merged_draws.fetch_add(merged_draws, std::memory_order_relaxed);
  g_elided_passes.fetch_add(elided_passes, std::memory_order_relaxed);
  g_dirty_skips.fetch_add(dirty_skips, std::memory_order_relaxed);
}

void DebugMetrics_RecordRtSwitch() { g_rt_switches.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordDsSwitch() { g_ds_switches.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordVdeclSwitch() { g_vdecl_switches.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordTexBind() { g_tex_binds.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordConstUpload() { g_const_uploads.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordClear() { g_clears.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordResolve() { g_resolves.fetch_add(1u, std::memory_order_relaxed); }
void DebugMetrics_RecordTiling() { g_tiling_regions.fetch_add(1u, std::memory_order_relaxed); }

void DebugMetrics_RecordShader(bool valid_spirv, uint64_t raw_bytes, uint64_t compressed_bytes) {
  g_shaders_captured.fetch_add(1u, std::memory_order_relaxed);
  if (valid_spirv) {
    g_shaders_valid_spirv.fetch_add(1u, std::memory_order_relaxed);
  }
  g_mspv_raw_bytes.fetch_add(raw_bytes, std::memory_order_relaxed);
  g_mspv_compressed_bytes.fetch_add(compressed_bytes, std::memory_order_relaxed);
}

void DebugMetrics_RecordPlaceholderSkip() {
  g_shaders_placeholder_skip.fetch_add(1u, std::memory_order_relaxed);
}

void DebugMetrics_RecordScaleForced() {
  g_scale_only_forced.fetch_add(1u, std::memory_order_relaxed);
}

void DebugMetrics_RecordShmDiff(uint64_t uploaded_bytes, uint64_t skipped_bytes,
                                uint32_t hot_pages) {
  g_shm_bytes_uploaded.fetch_add(uploaded_bytes, std::memory_order_relaxed);
  g_shm_bytes_skipped.fetch_add(skipped_bytes, std::memory_order_relaxed);
  g_hot_pages.store(hot_pages, std::memory_order_relaxed);
}

void DebugMetrics_RecordArena(uint64_t peak_bytes, uint64_t wraps) {
  uint64_t cur = g_arena_bytes_used.load(std::memory_order_relaxed);
  while (peak_bytes > cur &&
         !g_arena_bytes_used.compare_exchange_weak(cur, peak_bytes, std::memory_order_relaxed)) {
  }
  g_arena_wraps.store(wraps, std::memory_order_relaxed);
}

void DebugMetrics_UpdatePacing(float fps, float frame_ms, float p95_ms, float cpu_pct,
                               float gpu_ms) {
  g_fps.store(fps, std::memory_order_relaxed);
  g_frame_ms.store(frame_ms, std::memory_order_relaxed);
  g_p95_ms.store(p95_ms, std::memory_order_relaxed);
  g_cpu_pct.store(cpu_pct, std::memory_order_relaxed);
  g_gpu_ms.store(gpu_ms, std::memory_order_relaxed);
}

void DebugMetrics_RecordPresent() { g_frames.fetch_add(1u, std::memory_order_relaxed); }

DebugMetricsSnapshot DebugMetrics_GetSnapshot() {
  DebugMetricsSnapshot s{};
  s.draws = g_draws.load(std::memory_order_relaxed);
  s.verts = g_verts.load(std::memory_order_relaxed);
  s.tris = g_tris.load(std::memory_order_relaxed);
  s.batches = g_batches.load(std::memory_order_relaxed);
  s.merged_draws = g_merged_draws.load(std::memory_order_relaxed);
  s.elided_passes = g_elided_passes.load(std::memory_order_relaxed);
  s.dirty_skips = g_dirty_skips.load(std::memory_order_relaxed);
  s.rt_switches = g_rt_switches.load(std::memory_order_relaxed);
  s.ds_switches = g_ds_switches.load(std::memory_order_relaxed);
  s.vdecl_switches = g_vdecl_switches.load(std::memory_order_relaxed);
  s.tex_binds = g_tex_binds.load(std::memory_order_relaxed);
  s.const_uploads = g_const_uploads.load(std::memory_order_relaxed);
  s.clears = g_clears.load(std::memory_order_relaxed);
  s.resolves = g_resolves.load(std::memory_order_relaxed);
  s.tiling_regions = g_tiling_regions.load(std::memory_order_relaxed);
  s.shaders_captured = g_shaders_captured.load(std::memory_order_relaxed);
  s.shaders_valid_spirv = g_shaders_valid_spirv.load(std::memory_order_relaxed);
  s.shaders_placeholder_skip = g_shaders_placeholder_skip.load(std::memory_order_relaxed);
  s.mspv_raw_bytes = g_mspv_raw_bytes.load(std::memory_order_relaxed);
  s.mspv_compressed_bytes = g_mspv_compressed_bytes.load(std::memory_order_relaxed);
  s.scale_only_forced = g_scale_only_forced.load(std::memory_order_relaxed);
  s.shm_bytes_uploaded = g_shm_bytes_uploaded.load(std::memory_order_relaxed);
  s.shm_bytes_skipped = g_shm_bytes_skipped.load(std::memory_order_relaxed);
  s.hot_pages = g_hot_pages.load(std::memory_order_relaxed);
  s.arena_bytes_used = g_arena_bytes_used.load(std::memory_order_relaxed);
  s.arena_wraps = g_arena_wraps.load(std::memory_order_relaxed);
  s.fps = g_fps.load(std::memory_order_relaxed);
  s.frame_ms = g_frame_ms.load(std::memory_order_relaxed);
  s.p95_ms = g_p95_ms.load(std::memory_order_relaxed);
  s.cpu_pct = g_cpu_pct.load(std::memory_order_relaxed);
  s.gpu_ms = g_gpu_ms.load(std::memory_order_relaxed);
  s.frames = g_frames.load(std::memory_order_relaxed);
  s.reset_count = g_reset_count.load(std::memory_order_relaxed);
  return s;
}

void DebugMetrics_Reset() {
  g_draws.store(0, std::memory_order_relaxed);
  g_verts.store(0, std::memory_order_relaxed);
  g_tris.store(0, std::memory_order_relaxed);
  g_batches.store(0, std::memory_order_relaxed);
  g_merged_draws.store(0, std::memory_order_relaxed);
  g_elided_passes.store(0, std::memory_order_relaxed);
  g_dirty_skips.store(0, std::memory_order_relaxed);
  g_rt_switches.store(0, std::memory_order_relaxed);
  g_ds_switches.store(0, std::memory_order_relaxed);
  g_vdecl_switches.store(0, std::memory_order_relaxed);
  g_tex_binds.store(0, std::memory_order_relaxed);
  g_const_uploads.store(0, std::memory_order_relaxed);
  g_clears.store(0, std::memory_order_relaxed);
  g_resolves.store(0, std::memory_order_relaxed);
  g_tiling_regions.store(0, std::memory_order_relaxed);
  g_shaders_captured.store(0, std::memory_order_relaxed);
  g_shaders_valid_spirv.store(0, std::memory_order_relaxed);
  g_shaders_placeholder_skip.store(0, std::memory_order_relaxed);
  g_mspv_raw_bytes.store(0, std::memory_order_relaxed);
  g_mspv_compressed_bytes.store(0, std::memory_order_relaxed);
  g_scale_only_forced.store(0, std::memory_order_relaxed);
  g_shm_bytes_uploaded.store(0, std::memory_order_relaxed);
  g_shm_bytes_skipped.store(0, std::memory_order_relaxed);
  g_hot_pages.store(0, std::memory_order_relaxed);
  g_arena_bytes_used.store(0, std::memory_order_relaxed);
  g_arena_wraps.store(0, std::memory_order_relaxed);
  g_fps.store(0.0f, std::memory_order_relaxed);
  g_frame_ms.store(0.0f, std::memory_order_relaxed);
  g_p95_ms.store(0.0f, std::memory_order_relaxed);
  g_cpu_pct.store(0.0f, std::memory_order_relaxed);
  g_gpu_ms.store(-1.0f, std::memory_order_relaxed);
  g_frames.store(0, std::memory_order_relaxed);
  g_reset_count.fetch_add(1u, std::memory_order_relaxed);
}

DebugMetricsInterval DebugMetrics_GetInterval(const DebugMetricsSnapshot& current,
                                              const DebugMetricsSnapshot& previous) {
  // Discard a sample spanning a reset (or counter wrap) and rebaseline next time.
  if (current.reset_count != previous.reset_count || current.frames < previous.frames ||
      current.draws < previous.draws || current.verts < previous.verts ||
      current.tris < previous.tris || current.batches < previous.batches ||
      current.merged_draws < previous.merged_draws ||
      current.rt_switches < previous.rt_switches) {
    return {};
  }
  return {current.draws - previous.draws,
          current.verts - previous.verts,
          current.tris - previous.tris,
          current.batches - previous.batches,
          current.merged_draws - previous.merged_draws,
          current.rt_switches - previous.rt_switches,
          current.frames - previous.frames};
}

std::string DebugMetrics_FormatOverlayLine(const DebugMetricsInterval& interval,
                                            const DebugMetricsSnapshot& totals) {
  const double mspv_pct =
      totals.mspv_raw_bytes ? (100.0 * static_cast<double>(totals.mspv_compressed_bytes) /
                               static_cast<double>(totals.mspv_raw_bytes))
                            : 0.0;
  char buf[256]{};
  if (interval.frames == 0) {
    std::snprintf(buf, sizeof(buf),
                  "V:N/A T:N/A D:N/A B:N/A M:N/A RT:N/A /frame | SH total:%llu/%llu MSPV:%.0f%%",
                  static_cast<unsigned long long>(totals.shaders_valid_spirv),
                  static_cast<unsigned long long>(totals.shaders_captured), mspv_pct);
    return std::string(buf);
  }
  const double frames = static_cast<double>(interval.frames);
  std::snprintf(
      buf, sizeof(buf),
      "V:%.1fk T:%.1fk D:%.1f B:%.1f M:%.1f RT:%.1f /frame | SH total:%llu/%llu MSPV:%.0f%%",
      static_cast<double>(interval.verts) / frames / 1000.0,
      static_cast<double>(interval.tris) / frames / 1000.0,
      static_cast<double>(interval.draws) / frames,
      static_cast<double>(interval.batches) / frames,
      static_cast<double>(interval.merged_draws) / frames,
      static_cast<double>(interval.rt_switches) / frames,
      static_cast<unsigned long long>(totals.shaders_valid_spirv),
      static_cast<unsigned long long>(totals.shaders_captured),
      mspv_pct);
  return std::string(buf);
}

std::string DebugMetrics_FormatReportLine(const DebugMetricsSnapshot& s) {
  const double mspv_pct =
      s.mspv_raw_bytes ? (100.0 * static_cast<double>(s.mspv_compressed_bytes) /
                          static_cast<double>(s.mspv_raw_bytes))
                       : 0.0;
  char buf[512]{};
  std::snprintf(
      buf, sizeof(buf),
      "[MC3DR_DEBUG] scope=total frames=%u fps=%.2f ms=%.2f p95=%.2f cpu=%.0f%% gpu_ms=%.2f "
      "draws=%llu verts=%llu tris=%llu batches=%llu merged=%llu elided=%llu dirty_skips=%llu "
      "rt=%llu ds=%llu vdecl=%llu tex=%llu consts=%llu clears=%llu resolves=%llu tiling=%llu "
      "shaders=%llu/%llu pskip=%llu mspv=%.0f%% scale_forced=%llu "
      "shm_up=%lluKB shm_skip=%lluKB hot_pages=%u arena_peak=%lluKB wraps=%llu",
      s.frames, s.fps, s.frame_ms, s.p95_ms, s.cpu_pct, s.gpu_ms,
      static_cast<unsigned long long>(s.draws),
      static_cast<unsigned long long>(s.verts),
      static_cast<unsigned long long>(s.tris),
      static_cast<unsigned long long>(s.batches),
      static_cast<unsigned long long>(s.merged_draws),
      static_cast<unsigned long long>(s.elided_passes),
      static_cast<unsigned long long>(s.dirty_skips),
      static_cast<unsigned long long>(s.rt_switches),
      static_cast<unsigned long long>(s.ds_switches),
      static_cast<unsigned long long>(s.vdecl_switches),
      static_cast<unsigned long long>(s.tex_binds),
      static_cast<unsigned long long>(s.const_uploads),
      static_cast<unsigned long long>(s.clears),
      static_cast<unsigned long long>(s.resolves),
      static_cast<unsigned long long>(s.tiling_regions),
      static_cast<unsigned long long>(s.shaders_valid_spirv),
      static_cast<unsigned long long>(s.shaders_captured),
      static_cast<unsigned long long>(s.shaders_placeholder_skip),
      mspv_pct,
      static_cast<unsigned long long>(s.scale_only_forced),
      static_cast<unsigned long long>(s.shm_bytes_uploaded >> 10),
      static_cast<unsigned long long>(s.shm_bytes_skipped >> 10),
      s.hot_pages,
      static_cast<unsigned long long>(s.arena_bytes_used >> 10),
      static_cast<unsigned long long>(s.arena_wraps));
  return std::string(buf);
}

}  // namespace mcla::d3d9_vk
