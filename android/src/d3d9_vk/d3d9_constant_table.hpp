#pragma once
// Xbox 360 D3DXSHADER_CONSTANTTABLE reflection parser (big-endian).
// Layout modeled after hedge-dev/XenosRecomp/XenosRecomp/constant_table.h.
// Extracts named Float4, Int4, Bool, and Sampler bindings directly from ShaderContainers.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mcla::d3d9_vk {

enum class ConstantRegisterSet : uint16_t {
  kBool = 0,
  kInt4 = 1,
  kFloat4 = 2,
  kSampler = 3,
};

struct ReflectedConstant {
  std::string name;
  ConstantRegisterSet reg_set = ConstantRegisterSet::kFloat4;
  uint16_t reg_index = 0;
  uint16_t reg_count = 1;
};

struct ParsedConstantTable {
  bool valid = false;
  uint32_t version = 0;
  uint32_t flags = 0;
  std::string creator;
  std::string target;
  std::vector<ReflectedConstant> constants;

  const ReflectedConstant* FindSampler(uint16_t reg_index) const;
  const ReflectedConstant* FindFloat4(uint16_t reg_index) const;
};

// Parses a big-endian ConstantTableContainer starting at data[0..size)
// (i.e. shaderContainer + shaderContainer->constantTableOffset).
ParsedConstantTable ParseConstantTableBe(const uint8_t* data, size_t size);

}  // namespace mcla::d3d9_vk
