#include "d3d9_shader_telemetry.hpp"

#include <cstdio>

namespace mcla::d3d9_vk {

void ShaderTelemetryLog::RecordShader(uint64_t hash, bool is_pixel, bool valid_spirv,
                                      uint32_t raw_bytes, uint32_t mspv_bytes,
                                      bool placeholder_hint) {
  std::lock_guard<std::mutex> lock(mu_);
  for (auto& e : entries_) {
    if (e.hash == hash && e.is_pixel == is_pixel) {
      ++e.seen_count;
      if (placeholder_hint && !e.placeholder_pair_hint) {
        e.placeholder_pair_hint = true;
        ++stats_.placeholder_hits;
      }
      return;
    }
  }
  ShaderTelemetryEntry entry{};
  entry.hash = hash;
  entry.is_pixel = is_pixel;
  entry.valid_spirv = valid_spirv;
  entry.raw_bytes = raw_bytes;
  entry.mspv_bytes = mspv_bytes;
  entry.seen_count = 1u;
  entry.placeholder_pair_hint = placeholder_hint;
  if (entries_.size() < 2048u) {
    entries_.push_back(entry);
  }
  ++stats_.unique_shaders;
  if (valid_spirv) {
    ++stats_.valid_spirv;
  } else {
    ++stats_.invalid_spirv;
  }
  stats_.total_raw_bytes += raw_bytes;
  stats_.total_mspv_bytes += mspv_bytes;
  if (placeholder_hint) {
    ++stats_.placeholder_hits;
  }
}

ShaderTelemetryStats ShaderTelemetryLog::GetStats() const {
  std::lock_guard<std::mutex> lock(mu_);
  return stats_;
}

std::string ShaderTelemetryLog::FormatSummary() const {
  std::lock_guard<std::mutex> lock(mu_);
  const double pct =
      stats_.total_raw_bytes
          ? (100.0 * static_cast<double>(stats_.total_mspv_bytes) /
             static_cast<double>(stats_.total_raw_bytes))
          : 0.0;
  char buf[256]{};
  std::snprintf(buf, sizeof(buf),
                "[SHADER_LOG] unique=%llu valid=%llu invalid=%llu mspv=%llu/%lluB(%.0f%%) "
                "placeholder_hits=%llu",
                static_cast<unsigned long long>(stats_.unique_shaders),
                static_cast<unsigned long long>(stats_.valid_spirv),
                static_cast<unsigned long long>(stats_.invalid_spirv),
                static_cast<unsigned long long>(stats_.total_mspv_bytes),
                static_cast<unsigned long long>(stats_.total_raw_bytes), pct,
                static_cast<unsigned long long>(stats_.placeholder_hits));
  return std::string(buf);
}

std::vector<ShaderTelemetryEntry> ShaderTelemetryLog::SnapshotEntries() const {
  std::lock_guard<std::mutex> lock(mu_);
  return entries_;
}

bool ShaderTelemetryLog::FlushToFile(const char* path) const {
  if (!path || !path[0]) return false;
  std::lock_guard<std::mutex> lock(mu_);
  std::FILE* fp = std::fopen(path, "w");
  if (!fp) return false;
  const double pct =
      stats_.total_raw_bytes
          ? (100.0 * static_cast<double>(stats_.total_mspv_bytes) /
             static_cast<double>(stats_.total_raw_bytes))
          : 0.0;
  std::fprintf(fp,
               "# MCLA Shader Telemetry (shader_logs.txt)\n"
               "# unique=%llu valid=%llu invalid=%llu mspv=%llu/%lluB(%.0f%%) placeholder_hits=%llu\n",
               static_cast<unsigned long long>(stats_.unique_shaders),
               static_cast<unsigned long long>(stats_.valid_spirv),
               static_cast<unsigned long long>(stats_.invalid_spirv),
               static_cast<unsigned long long>(stats_.total_mspv_bytes),
               static_cast<unsigned long long>(stats_.total_raw_bytes), pct,
               static_cast<unsigned long long>(stats_.placeholder_hits));
  for (const auto& e : entries_) {
    const double ratio =
        e.raw_bytes ? (100.0 * static_cast<double>(e.mspv_bytes) / static_cast<double>(e.raw_bytes))
                    : 0.0;
    std::fprintf(fp, "%s hash=%016llX valid=%d raw=%uB mspv=%uB(%.0f%%) seen=%u hint=%d\n",
                 e.is_pixel ? "PS" : "VS",
                 static_cast<unsigned long long>(e.hash),
                 e.valid_spirv ? 1 : 0, e.raw_bytes, e.mspv_bytes, ratio, e.seen_count,
                 e.placeholder_pair_hint ? 1 : 0);
  }
  std::fclose(fp);
  return true;
}

void ShaderTelemetryLog::Clear() {
  std::lock_guard<std::mutex> lock(mu_);
  entries_.clear();
  stats_ = {};
}

ShaderTelemetryLog& GetGlobalShaderTelemetryLog() {
  static ShaderTelemetryLog g_log;
  return g_log;
}

}  // namespace mcla::d3d9_vk
