#pragma once
// Xbox 360 Xenos ShaderContainer (0x102A1100) parser & scanner.
// Layout modeled after hedge-dev/XenosRecomp/XenosRecomp/shader.h for offline shader
// pre-compilation and deterministic 64-bit shader cache lookup.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "d3d9_shader_cache.hpp"

namespace mcla::d3d9_vk {

constexpr uint32_t kXenosShaderContainerMagicMask = 0xFFFFFF00u;
constexpr uint32_t kXenosShaderContainerMagic = 0x102A1100u;
constexpr uint32_t kXenosShaderContainerHeaderSize = 36u;

enum PixelShaderOutputFlags : uint32_t {
  kPsOutColor0 = 0x01u,
  kPsOutColor1 = 0x02u,
  kPsOutColor2 = 0x04u,
  kPsOutColor3 = 0x08u,
  kPsOutDepth = 0x10u,
};

struct ParsedInterpolator {
  uint8_t usage = 0;
  uint8_t usage_index = 0;
  uint8_t reg = 0;
};

struct ParsedShaderContainer {
  bool valid = false;
  ShaderStage stage = ShaderStage::kVertex;
  uint32_t flags = 0;
  uint32_t virtual_size = 0;
  uint32_t physical_size = 0;
  uint32_t total_size = 0;
  uint32_t constant_table_offset = 0;
  uint32_t definition_table_offset = 0;
  uint32_t shader_offset = 0;
  uint32_t microcode_offset = 0;   // Relative to container start
  uint32_t microcode_bytes = 0;
  uint32_t ps_output_mask = 0;
  uint32_t vertex_element_count = 0;
  uint32_t sv_pos_reg = 0;
  uint64_t hash64 = 0;
  std::vector<ParsedInterpolator> interpolators;
};

// Parses a big-endian Xbox 360 ShaderContainer starting at data[0..size).
ParsedShaderContainer ParseShaderContainerBe(const uint8_t* data, size_t size);

// Scans an arbitrary byte buffer for all valid 0x102A1100 ShaderContainers.
std::vector<size_t> ScanBufferForShaderContainers(const uint8_t* data, size_t size);

}  // namespace mcla::d3d9_vk
