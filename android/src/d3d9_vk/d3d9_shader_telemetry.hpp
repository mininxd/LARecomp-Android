#pragma once
// Persistent shader capture & telemetry logger (/sdcard/mcla/shader_logs.txt).
// Records live ReXGlue-translated SPIR-V modules, d3d9_xenos_spirv cross-checks,
// MSPV compression ratios, and pre-seeded placeholder-skip pipeline pairs.

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace mcla::d3d9_vk {

struct ShaderTelemetryEntry {
  uint64_t hash = 0;
  bool is_pixel = false;
  bool valid_spirv = false;
  uint32_t raw_bytes = 0;
  uint32_t mspv_bytes = 0;
  uint32_t seen_count = 1;
  bool placeholder_pair_hint = false;
};

struct ShaderTelemetryStats {
  uint64_t unique_shaders = 0;
  uint64_t valid_spirv = 0;
  uint64_t invalid_spirv = 0;
  uint64_t total_raw_bytes = 0;
  uint64_t total_mspv_bytes = 0;
  uint64_t placeholder_hits = 0;
};

class ShaderTelemetryLog {
 public:
  void RecordShader(uint64_t hash, bool is_pixel, bool valid_spirv, uint32_t raw_bytes,
                    uint32_t mspv_bytes, bool placeholder_hint = false);
  ShaderTelemetryStats GetStats() const;
  std::string FormatSummary() const;
  std::vector<ShaderTelemetryEntry> SnapshotEntries() const;
  bool FlushToFile(const char* path) const;
  void Clear();

 private:
  mutable std::mutex mu_;
  std::vector<ShaderTelemetryEntry> entries_;
  ShaderTelemetryStats stats_{};
};

// Shared process-wide instance used by d3d9_rexglue_bridge and mcla_diag_watchdog.
ShaderTelemetryLog& GetGlobalShaderTelemetryLog();

}  // namespace mcla::d3d9_vk
