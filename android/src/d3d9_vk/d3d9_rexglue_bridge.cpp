#include "d3d9_rexglue_bridge.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <vector>

#include "d3d9_bcn_decode.hpp"
#include "d3d9_debug_metrics.hpp"
#include "d3d9_shader_cache.hpp"
#include "d3d9_shader_telemetry.hpp"
#include "d3d9_spirv_codec.hpp"
#include "d3d9_tbdr_opt.hpp"

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace mcla::d3d9_vk {

namespace {

std::atomic<uint64_t> g_total_draws{0};
std::atomic<uint64_t> g_msaa4_draws{0};
std::atomic<uint64_t> g_presents{0};
std::atomic<uint64_t> g_resolves{0};
std::atomic<uint64_t> g_shaders_captured{0};
std::atomic<uint64_t> g_shaders_valid_spirv{0};
std::atomic<uint64_t> g_spirv_raw_bytes{0};
std::atomic<uint64_t> g_spirv_mspv_bytes{0};
std::atomic<uint64_t> g_scale_only_forced{0};
std::atomic<uint64_t> g_last_vs_hash{0};
std::atomic<uint64_t> g_last_ps_hash{0};
std::atomic<uint32_t> g_last_width{0};
std::atomic<uint32_t> g_last_height{0};
std::atomic<uint32_t> g_last_msaa{1};
std::atomic<PresentObserverFn> g_present_observer{nullptr};

std::mutex g_shader_cache_mu;
ShaderDiskCache g_live_shader_cache;

}  // namespace

void SetRexGluePresentObserver(PresentObserverFn fn) {
  g_present_observer.store(fn, std::memory_order_release);
}

RexGlueBridgeSnapshot GetRexGlueBridgeSnapshot() {
  RexGlueBridgeSnapshot s{};
  s.total_draws = g_total_draws.load(std::memory_order_relaxed);
  s.msaa4_draws = g_msaa4_draws.load(std::memory_order_relaxed);
  s.presents = g_presents.load(std::memory_order_relaxed);
  s.resolves = g_resolves.load(std::memory_order_relaxed);
  s.shaders_captured = g_shaders_captured.load(std::memory_order_relaxed);
  s.shaders_valid_spirv = g_shaders_valid_spirv.load(std::memory_order_relaxed);
  s.spirv_raw_bytes = g_spirv_raw_bytes.load(std::memory_order_relaxed);
  s.spirv_mspv_bytes = g_spirv_mspv_bytes.load(std::memory_order_relaxed);
  s.scale_only_forced = g_scale_only_forced.load(std::memory_order_relaxed);
  s.last_vs_hash = g_last_vs_hash.load(std::memory_order_relaxed);
  s.last_ps_hash = g_last_ps_hash.load(std::memory_order_relaxed);
  s.last_width = g_last_width.load(std::memory_order_relaxed);
  s.last_height = g_last_height.load(std::memory_order_relaxed);
  s.last_msaa = g_last_msaa.load(std::memory_order_relaxed);
  return s;
}

void ResetRexGlueBridgeStats() {
  g_total_draws.store(0, std::memory_order_relaxed);
  g_msaa4_draws.store(0, std::memory_order_relaxed);
  g_presents.store(0, std::memory_order_relaxed);
  g_resolves.store(0, std::memory_order_relaxed);
  g_shaders_captured.store(0, std::memory_order_relaxed);
  g_shaders_valid_spirv.store(0, std::memory_order_relaxed);
  g_spirv_raw_bytes.store(0, std::memory_order_relaxed);
  g_spirv_mspv_bytes.store(0, std::memory_order_relaxed);
  g_scale_only_forced.store(0, std::memory_order_relaxed);
  g_last_vs_hash.store(0, std::memory_order_relaxed);
  g_last_ps_hash.store(0, std::memory_order_relaxed);
  g_last_width.store(0, std::memory_order_relaxed);
  g_last_height.store(0, std::memory_order_relaxed);
  g_last_msaa.store(1, std::memory_order_relaxed);
  std::lock_guard<std::mutex> lock(g_shader_cache_mu);
  g_live_shader_cache.Clear();
}

std::string FormatRexGlueBridgeSummary() {
  const RexGlueBridgeSnapshot s = GetRexGlueBridgeSnapshot();
  const double mspv_pct =
      s.spirv_raw_bytes ? (100.0 * double(s.spirv_mspv_bytes) / double(s.spirv_raw_bytes)) : 0.0;
  char buf[320]{};
  std::snprintf(
      buf, sizeof(buf),
      "[REX+D3D9VK] draws=%llu msaa4=%llu presents=%llu resolves=%llu shaders=%llu/%llu "
      "mspv=%llu/%lluB(%.0f%%) scale_forced=%llu last=%ux%u@%ux",
      static_cast<unsigned long long>(s.total_draws),
      static_cast<unsigned long long>(s.msaa4_draws),
      static_cast<unsigned long long>(s.presents),
      static_cast<unsigned long long>(s.resolves),
      static_cast<unsigned long long>(s.shaders_valid_spirv),
      static_cast<unsigned long long>(s.shaders_captured),
      static_cast<unsigned long long>(s.spirv_mspv_bytes),
      static_cast<unsigned long long>(s.spirv_raw_bytes),
      mspv_pct,
      static_cast<unsigned long long>(s.scale_only_forced),
      s.last_width, s.last_height, s.last_msaa);
  return std::string(buf);
}

}  // namespace mcla::d3d9_vk

extern "C" {

int MclaD3D9Vk_RexGlueShouldForceScaleOnly(uint32_t target_percent, uint32_t msaa_samples,
                                           uint32_t surface_pitch) {
  // When dynamic resolution targets < 100% and we hit a full-width 2x/4x MSAA surface
  // (garage, pause menu, GPS map, vehicle menu), keep scale_only squeezing active so
  // TBDR mobile GPUs don't collapse from ~27 FPS down to ~1.35 FPS at 1280x720x4x.
  if (target_percent < 100u && msaa_samples >= 2u && surface_pitch >= 640u) {
    mcla::d3d9_vk::g_scale_only_forced.fetch_add(1u, std::memory_order_relaxed);
    mcla::d3d9_vk::DebugMetrics_RecordScaleForced();
    return 1;
  }
  return 0;
}

void MclaD3D9Vk_RexGlueOnShaderTranslated(uint64_t shader_hash, uint8_t is_pixel,
                                          const uint32_t* spirv_words, uint32_t word_count) {
  if (!spirv_words || word_count < 5u) return;
  const uint64_t count = mcla::d3d9_vk::g_shaders_captured.fetch_add(1u, std::memory_order_relaxed);
  const bool is_valid = mcla::d3d9_vk::ValidateSpirvBinary(spirv_words, word_count).valid;
  if (!is_valid) {
    mcla::d3d9_vk::GetGlobalShaderTelemetryLog().RecordShader(
        shader_hash, is_pixel != 0u, false, word_count * 4u, 0u, false);
    mcla::d3d9_vk::DebugMetrics_RecordShader(false, word_count * 4u, 0u);
    return;
  }
  mcla::d3d9_vk::g_shaders_valid_spirv.fetch_add(1u, std::memory_order_relaxed);

  // Measure real MSPV compression ratio on the first 128 unique live shaders without wasting CPU.
  uint64_t raw_b = word_count * 4u;
  uint64_t comp_b = 0u;
  if (count < 128u) {
    std::vector<uint8_t> comp;
    mcla::d3d9_vk::SpirvCodecStats stats{};
    if (mcla::d3d9_vk::CompressSpirvWords(spirv_words, word_count, comp, &stats) && stats.valid) {
      raw_b = stats.raw_bytes;
      comp_b = stats.compressed_bytes;
      mcla::d3d9_vk::g_spirv_raw_bytes.fetch_add(stats.raw_bytes, std::memory_order_relaxed);
      mcla::d3d9_vk::g_spirv_mspv_bytes.fetch_add(stats.compressed_bytes,
                                                  std::memory_order_relaxed);
    }
    std::lock_guard<std::mutex> lock(mcla::d3d9_vk::g_shader_cache_mu);
    const mcla::d3d9_vk::ShaderKey key{
        shader_hash,
        is_pixel ? mcla::d3d9_vk::ShaderStage::kPixel : mcla::d3d9_vk::ShaderStage::kVertex};
    std::vector<uint32_t> copy(spirv_words, spirv_words + word_count);
    mcla::d3d9_vk::g_live_shader_cache.Insert(key, std::move(copy));
  }
  mcla::d3d9_vk::GetGlobalShaderTelemetryLog().RecordShader(
      shader_hash, is_pixel != 0u, true, static_cast<uint32_t>(raw_b),
      static_cast<uint32_t>(comp_b), false);
  mcla::d3d9_vk::DebugMetrics_RecordShader(true, raw_b, comp_b);
}

void MclaD3D9Vk_RexGlueOnDraw(uint64_t vs_hash, uint64_t ps_hash, uint32_t /*rt0_fmt*/,
                              uint32_t /*depth_fmt*/, uint32_t width, uint32_t height,
                              uint32_t msaa_samples, uint32_t /*prim_type*/,
                              uint32_t vert_count, uint32_t /*used_tex_mask*/) {
  mcla::d3d9_vk::g_total_draws.fetch_add(1u, std::memory_order_relaxed);
  if (msaa_samples >= 4u) {
    mcla::d3d9_vk::g_msaa4_draws.fetch_add(1u, std::memory_order_relaxed);
  }
  mcla::d3d9_vk::g_last_vs_hash.store(vs_hash, std::memory_order_relaxed);
  mcla::d3d9_vk::g_last_ps_hash.store(ps_hash, std::memory_order_relaxed);
  mcla::d3d9_vk::g_last_width.store(width, std::memory_order_relaxed);
  mcla::d3d9_vk::g_last_height.store(height, std::memory_order_relaxed);
  mcla::d3d9_vk::g_last_msaa.store(msaa_samples ? msaa_samples : 1u, std::memory_order_relaxed);
  static const mcla::d3d9_vk::PipelineSeedRegistry kSeeds;
  if (kSeeds.IsKnownPlaceholderPair(vs_hash, ps_hash)) {
    mcla::d3d9_vk::DebugMetrics_RecordPlaceholderSkip();
  }
  mcla::d3d9_vk::DebugMetrics_RecordDraw(vert_count, vert_count / 3u);
}

void MclaD3D9Vk_RexGlueOnResolve(uint32_t /*dest_guest_addr*/, uint32_t /*width*/,
                                 uint32_t /*height*/) {
  mcla::d3d9_vk::g_resolves.fetch_add(1u, std::memory_order_relaxed);
  mcla::d3d9_vk::DebugMetrics_RecordResolve();
}

void MclaD3D9Vk_RexGlueOnPresent() {
  const uint64_t p = mcla::d3d9_vk::g_presents.fetch_add(1u, std::memory_order_relaxed) + 1u;
  mcla::d3d9_vk::DebugMetrics_RecordPresent();
  if (auto obs = mcla::d3d9_vk::g_present_observer.load(std::memory_order_acquire)) {
    obs();
  }
#if defined(__ANDROID__)
  if ((p % 300u) == 0u) {
    const std::string msg = mcla::d3d9_vk::FormatRexGlueBridgeSummary();
    __android_log_print(ANDROID_LOG_INFO, "MCLA_D3D9VK", "%s", msg.c_str());
  }
#else
  (void)p;
#endif
}

int MclaD3D9Vk_RexGlueDecodeBcn(uint32_t format_id, const uint8_t* src, uint32_t width,
                               uint32_t height, uint8_t* dst_rgba) {
  if (!src || !dst_rgba || width == 0u || height == 0u) return 0;
  switch (format_id) {
    case 1u:
      mcla::d3d9_vk::DecodeBc1ToRgba8(src, width, height, dst_rgba);
      return 1;
    case 2u:
      mcla::d3d9_vk::DecodeBc2ToRgba8(src, width, height, dst_rgba);
      return 1;
    case 3u:
      mcla::d3d9_vk::DecodeBc3ToRgba8(src, width, height, dst_rgba);
      return 1;
    case 5u:
      mcla::d3d9_vk::DecodeBc5ToRgba8(src, width, height, dst_rgba);
      return 1;
    default:
      return 0;
  }
}

uint32_t MclaD3D9Vk_RexGlueFormatSummary(char* out_buf, uint32_t buf_size) {
  if (!out_buf || buf_size == 0u) return 0u;
  const std::string s = mcla::d3d9_vk::FormatRexGlueBridgeSummary();
  const int n = std::snprintf(out_buf, buf_size, "%s", s.c_str());
  return n > 0 ? static_cast<uint32_t>(n) : 0u;
}

}  // extern "C"
