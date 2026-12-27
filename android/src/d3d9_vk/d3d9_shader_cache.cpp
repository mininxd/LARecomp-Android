#include "d3d9_shader_cache.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

namespace {

constexpr uint8_t kCacheMagic[8] = {'M', 'C', 'L', 'A', 'S', 'H', 'D', 'R'};
constexpr uint32_t kCacheVersion = 1u;
constexpr uint32_t kSpirvMagic = 0x07230203u;
constexpr size_t kMinSpirvWords = 5u;

void AppendBytes(std::vector<uint8_t>& dst, const void* src, size_t len) {
  const auto* p = static_cast<const uint8_t*>(src);
  dst.insert(dst.end(), p, p + len);
}

bool ReadBytes(const uint8_t* src, size_t total, size_t& cursor, void* dst, size_t len) {
  if (cursor > total || len > total - cursor) return false;
  std::memcpy(dst, src + cursor, len);
  cursor += len;
  return true;
}

}  // namespace

SpirvHeaderInfo ValidateSpirvBinary(const uint32_t* words, size_t word_count) {
  SpirvHeaderInfo info{};
  if (!words || word_count < kMinSpirvWords) return info;
  if (words[0] != kSpirvMagic) return info;
  info.valid = true;
  info.version_major = (words[1] >> 16) & 0xFFu;
  info.version_minor = (words[1] >> 8) & 0xFFu;
  info.generator_magic = words[2];
  info.word_count = static_cast<uint32_t>(word_count);
  return info;
}

SpirvHeaderInfo ValidateSpirvBytes(const uint8_t* bytes, size_t byte_size) {
  if (!bytes || (byte_size & 3u) != 0u || byte_size < kMinSpirvWords * 4u) {
    return SpirvHeaderInfo{};
  }
  std::vector<uint32_t> tmp(byte_size / 4u);
  std::memcpy(tmp.data(), bytes, byte_size);
  return ValidateSpirvBinary(tmp.data(), tmp.size());
}

bool ShaderDiskCache::Insert(const ShaderKey& key, std::vector<uint32_t> spirv_words) {
  if (!ValidateSpirvBinary(spirv_words.data(), spirv_words.size()).valid) {
    return false;
  }
  entries_[key] = std::move(spirv_words);
  return true;
}

const std::vector<uint32_t>* ShaderDiskCache::Find(const ShaderKey& key) const {
  auto it = entries_.find(key);
  return (it != entries_.end()) ? &it->second : nullptr;
}

bool ShaderDiskCache::Erase(const ShaderKey& key) {
  return entries_.erase(key) != 0;
}

void ShaderDiskCache::Clear() { entries_.clear(); }

bool ShaderDiskCache::Serialize(std::vector<uint8_t>& out_bytes) const {
  out_bytes.clear();
  AppendBytes(out_bytes, kCacheMagic, sizeof(kCacheMagic));
  AppendBytes(out_bytes, &kCacheVersion, sizeof(kCacheVersion));
  const uint32_t count = static_cast<uint32_t>(entries_.size());
  AppendBytes(out_bytes, &count, sizeof(count));

  for (const auto& [key, words] : entries_) {
    const uint32_t byte_size = static_cast<uint32_t>(words.size() * sizeof(uint32_t));
    const uint64_t checksum = HashBytes64(words.data(), byte_size);
    const uint8_t stage_pad[4] = {static_cast<uint8_t>(key.stage), 0, 0, 0};
    AppendBytes(out_bytes, &key.hash, sizeof(key.hash));
    AppendBytes(out_bytes, stage_pad, sizeof(stage_pad));
    AppendBytes(out_bytes, &byte_size, sizeof(byte_size));
    AppendBytes(out_bytes, &checksum, sizeof(checksum));
    AppendBytes(out_bytes, words.data(), byte_size);
  }
  return true;
}

bool ShaderDiskCache::Deserialize(const uint8_t* bytes, size_t byte_size) {
  if (!bytes || byte_size < 16u) return false;
  size_t cursor = 0;
  uint8_t magic[8]{};
  uint32_t version = 0;
  uint32_t count = 0;
  if (!ReadBytes(bytes, byte_size, cursor, magic, sizeof(magic)) ||
      std::memcmp(magic, kCacheMagic, sizeof(kCacheMagic)) != 0 ||
      !ReadBytes(bytes, byte_size, cursor, &version, sizeof(version)) ||
      version != kCacheVersion ||
      !ReadBytes(bytes, byte_size, cursor, &count, sizeof(count))) {
    return false;
  }

  std::unordered_map<ShaderKey, std::vector<uint32_t>, ShaderKeyHash> loaded;
  loaded.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    uint64_t hash = 0;
    uint8_t stage_pad[4]{};
    uint32_t blob_bytes = 0;
    uint64_t expected_checksum = 0;
    if (!ReadBytes(bytes, byte_size, cursor, &hash, sizeof(hash)) ||
        !ReadBytes(bytes, byte_size, cursor, stage_pad, sizeof(stage_pad)) ||
        !ReadBytes(bytes, byte_size, cursor, &blob_bytes, sizeof(blob_bytes)) ||
        !ReadBytes(bytes, byte_size, cursor, &expected_checksum, sizeof(expected_checksum))) {
      return false;
    }
    if ((blob_bytes & 3u) != 0u || blob_bytes < kMinSpirvWords * 4u ||
        cursor > byte_size || blob_bytes > byte_size - cursor) {
      return false;
    }
    const uint64_t actual_checksum = HashBytes64(bytes + cursor, blob_bytes);
    if (actual_checksum != expected_checksum) {
      return false;
    }
    std::vector<uint32_t> words(blob_bytes / 4u);
    std::memcpy(words.data(), bytes + cursor, blob_bytes);
    cursor += blob_bytes;
    if (!ValidateSpirvBinary(words.data(), words.size()).valid) {
      return false;
    }
    ShaderKey key{hash, static_cast<ShaderStage>(stage_pad[0])};
    loaded.emplace(key, std::move(words));
  }
  entries_ = std::move(loaded);
  return true;
}

bool ShaderDiskCache::SaveToFile(const std::string& path) const {
  std::vector<uint8_t> data;
  if (!Serialize(data)) return false;
  const std::string tmp_path = path + ".tmp";
  {
    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out.good()) return false;
  }
  return std::rename(tmp_path.c_str(), path.c_str()) == 0;
}

bool ShaderDiskCache::LoadFromFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) return false;
  const std::streamsize size = in.tellg();
  if (size <= 0) return false;
  in.seekg(0, std::ios::beg);
  std::vector<uint8_t> buf(static_cast<size_t>(size));
  if (!in.read(reinterpret_cast<char*>(buf.data()), size)) return false;
  return Deserialize(buf.data(), buf.size());
}

#ifdef D3D9_VK_HAS_VULKAN

VkShaderModuleCache::VkShaderModuleCache(VkDevice device, const VkDispatch* dispatch,
                                         ShaderDiskCache& disk_cache,
                                         ShaderTranslatorFn translator)
    : device_(device),
      dispatch_(dispatch),
      disk_cache_(disk_cache),
      translator_(std::move(translator)) {}

VkShaderModuleCache::~VkShaderModuleCache() { Clear(); }

VkShaderModule VkShaderModuleCache::CreateFromSpirv(const ShaderKey& key,
                                                    const uint32_t* words, size_t word_count) {
  if (!device_ || !dispatch_ || !dispatch_->create_shader_module ||
      !ValidateSpirvBinary(words, word_count).valid) {
    ++stats_.failed;
    return VK_NULL_HANDLE;
  }
  VkShaderModuleCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  ci.codeSize = word_count * sizeof(uint32_t);
  ci.pCode = words;

  VkShaderModule mod = VK_NULL_HANDLE;
  if (dispatch_->create_shader_module(device_, &ci, nullptr, &mod) != VK_SUCCESS) {
    ++stats_.failed;
    return VK_NULL_HANDLE;
  }
  auto it = modules_.find(key);
  if (it != modules_.end() && it->second != VK_NULL_HANDLE && dispatch_->destroy_shader_module) {
    dispatch_->destroy_shader_module(device_, it->second, nullptr);
  }
  modules_[key] = mod;
  return mod;
}

VkShaderModule VkShaderModuleCache::GetOrCreate(const ShaderKey& key) {
  auto it = modules_.find(key);
  if (it != modules_.end()) {
    ++stats_.module_hits;
    return it->second;
  }
  if (const auto* cached = disk_cache_.Find(key)) {
    VkShaderModule mod = CreateFromSpirv(key, cached->data(), cached->size());
    if (mod != VK_NULL_HANDLE) {
      ++stats_.disk_hits;
      return mod;
    }
  }
  if (!translator_) {
    ++stats_.failed;
    return VK_NULL_HANDLE;
  }
  std::vector<uint32_t> spirv;
  if (!translator_(key, spirv) || !ValidateSpirvBinary(spirv.data(), spirv.size()).valid) {
    ++stats_.failed;
    return VK_NULL_HANDLE;
  }
  VkShaderModule mod = CreateFromSpirv(key, spirv.data(), spirv.size());
  if (mod != VK_NULL_HANDLE) {
    disk_cache_.Insert(key, std::move(spirv));
    ++stats_.translated;
  }
  return mod;
}

void VkShaderModuleCache::Clear() {
  if (device_ && dispatch_ && dispatch_->destroy_shader_module) {
    for (auto& [_, mod] : modules_) {
      if (mod != VK_NULL_HANDLE) {
        dispatch_->destroy_shader_module(device_, mod, nullptr);
      }
    }
  }
  modules_.clear();
}

#endif  // D3D9_VK_HAS_VULKAN

}  // namespace mcla::d3d9_vk
