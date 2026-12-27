#pragma once
// Xenos -> SPIR-V shader cache adapter with persistent disk storage (MCLA_SHDR v1 format)
// and portable SPIR-V validation for universal Android Vulkan 1.1 drivers.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "d3d9_vk_dispatch.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

enum class ShaderStage : uint8_t {
  kVertex = 0,
  kPixel = 1,
};

struct ShaderKey {
  uint64_t hash = 0;
  ShaderStage stage = ShaderStage::kVertex;

  bool operator==(const ShaderKey& o) const { return hash == o.hash && stage == o.stage; }
};

struct ShaderKeyHash {
  size_t operator()(const ShaderKey& k) const {
    return static_cast<size_t>(k.hash ^ (uint64_t(k.stage) * 0x9E3779B97F4A7C15ULL));
  }
};

struct SpirvHeaderInfo {
  bool valid = false;
  uint32_t version_major = 0;
  uint32_t version_minor = 0;
  uint32_t generator_magic = 0;
  uint32_t word_count = 0;
};

// Validates SPIR-V magic (0x07230203), 4-byte alignment, and 20-byte minimum header.
SpirvHeaderInfo ValidateSpirvBinary(const uint32_t* words, size_t word_count);
SpirvHeaderInfo ValidateSpirvBytes(const uint8_t* bytes, size_t byte_size);

// Pluggable callback translating a Xenos shader hash/bytecode into SPIR-V uint32 words.
using ShaderTranslatorFn = std::function<bool(const ShaderKey& key, std::vector<uint32_t>& out_spirv)>;

// Portable binary disk cache storing validated SPIR-V blobs keyed by (stage, hash).
// Format: "MCLASHDR" magic (8B) | version u32 | entry_count u32 |
//         entries: hash u64 | stage u8 | pad[3] | byte_size u32 | checksum u64 | bytes...
class ShaderDiskCache {
 public:
  bool Insert(const ShaderKey& key, std::vector<uint32_t> spirv_words);
  const std::vector<uint32_t>* Find(const ShaderKey& key) const;
  bool Erase(const ShaderKey& key);
  void Clear();
  size_t size() const { return entries_.size(); }

  bool Serialize(std::vector<uint8_t>& out_bytes) const;
  bool Deserialize(const uint8_t* bytes, size_t byte_size);

  bool SaveToFile(const std::string& path) const;
  bool LoadFromFile(const std::string& path);

  const std::unordered_map<ShaderKey, std::vector<uint32_t>, ShaderKeyHash>& entries() const {
    return entries_;
  }

 private:
  std::unordered_map<ShaderKey, std::vector<uint32_t>, ShaderKeyHash> entries_;
};

struct ShaderCacheStats {
  uint64_t module_hits = 0;
  uint64_t disk_hits = 0;
  uint64_t translated = 0;
  uint64_t failed = 0;
};

#ifdef D3D9_VK_HAS_VULKAN
class VkShaderModuleCache {
 public:
  VkShaderModuleCache(VkDevice device, const VkDispatch* dispatch, ShaderDiskCache& disk_cache,
                      ShaderTranslatorFn translator = nullptr);
  ~VkShaderModuleCache();

  VkShaderModuleCache(const VkShaderModuleCache&) = delete;
  VkShaderModuleCache& operator=(const VkShaderModuleCache&) = delete;

  // Returns cached VkShaderModule, creating from disk cache or translator callback if needed.
  VkShaderModule GetOrCreate(const ShaderKey& key);
  VkShaderModule CreateFromSpirv(const ShaderKey& key, const uint32_t* words, size_t word_count);
  void Clear();
  size_t size() const { return modules_.size(); }
  const ShaderCacheStats& stats() const { return stats_; }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  const VkDispatch* dispatch_ = nullptr;
  ShaderDiskCache& disk_cache_;
  ShaderTranslatorFn translator_;
  std::unordered_map<ShaderKey, VkShaderModule, ShaderKeyHash> modules_;
  ShaderCacheStats stats_{};
};
#endif

}  // namespace mcla::d3d9_vk
