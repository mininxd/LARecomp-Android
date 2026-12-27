#include "d3d9_pipeline_persist.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

namespace {
constexpr uint8_t kPipMagic[8] = {'M', 'C', 'L', 'A', 'P', 'I', 'P', '\0'};
constexpr uint32_t kPipVersion = 1u;

void Append(std::vector<uint8_t>& dst, const void* src, size_t n) {
  const auto* p = static_cast<const uint8_t*>(src);
  dst.insert(dst.end(), p, p + n);
}

bool Read(const uint8_t* src, size_t total, size_t& cur, void* dst, size_t n) {
  if (cur > total || n > total - cur) return false;
  std::memcpy(dst, src + cur, n);
  cur += n;
  return true;
}
}  // namespace

bool EncodePipelineCacheEnvelope(const PipelineCacheIdentity& id,
                                 const std::vector<uint8_t>& raw_blob,
                                 std::vector<uint8_t>& out_envelope) {
  out_envelope.clear();
  const uint32_t blob_size = static_cast<uint32_t>(raw_blob.size());
  const uint64_t checksum = HashBytes64(raw_blob.data(), raw_blob.size());
  Append(out_envelope, kPipMagic, sizeof(kPipMagic));
  Append(out_envelope, &kPipVersion, sizeof(kPipVersion));
  Append(out_envelope, &id.vendor_id, sizeof(id.vendor_id));
  Append(out_envelope, &id.device_id, sizeof(id.device_id));
  Append(out_envelope, &id.driver_version, sizeof(id.driver_version));
  Append(out_envelope, id.uuid.data(), id.uuid.size());
  Append(out_envelope, &blob_size, sizeof(blob_size));
  Append(out_envelope, &checksum, sizeof(checksum));
  Append(out_envelope, raw_blob.data(), raw_blob.size());
  return true;
}

bool DecodePipelineCacheEnvelope(const uint8_t* data, size_t size,
                                 const PipelineCacheIdentity& expected_id,
                                 std::vector<uint8_t>& out_raw_blob) {
  if (!data || size < 52u) return false;
  size_t cur = 0;
  uint8_t magic[8]{};
  uint32_t version = 0;
  PipelineCacheIdentity file_id{};
  uint32_t blob_size = 0;
  uint64_t expected_sum = 0;

  if (!Read(data, size, cur, magic, sizeof(magic)) ||
      std::memcmp(magic, kPipMagic, sizeof(kPipMagic)) != 0 ||
      !Read(data, size, cur, &version, sizeof(version)) || version != kPipVersion ||
      !Read(data, size, cur, &file_id.vendor_id, sizeof(file_id.vendor_id)) ||
      !Read(data, size, cur, &file_id.device_id, sizeof(file_id.device_id)) ||
      !Read(data, size, cur, &file_id.driver_version, sizeof(file_id.driver_version)) ||
      !Read(data, size, cur, file_id.uuid.data(), file_id.uuid.size()) ||
      !Read(data, size, cur, &blob_size, sizeof(blob_size)) ||
      !Read(data, size, cur, &expected_sum, sizeof(expected_sum))) {
    return false;
  }
  if (!(file_id == expected_id) || cur > size || blob_size > size - cur) {
    return false;
  }
  const uint64_t actual_sum = HashBytes64(data + cur, blob_size);
  if (actual_sum != expected_sum) return false;

  out_raw_blob.assign(data + cur, data + cur + blob_size);
  return true;
}

bool SavePipelineCacheEnvelopeFile(const std::string& path, const PipelineCacheIdentity& id,
                                   const std::vector<uint8_t>& raw_blob) {
  std::vector<uint8_t> env;
  if (!EncodePipelineCacheEnvelope(id, raw_blob, env)) return false;
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(env.data()), static_cast<std::streamsize>(env.size()));
    if (!out.good()) return false;
  }
  return std::rename(tmp.c_str(), path.c_str()) == 0;
}

bool LoadPipelineCacheEnvelopeFile(const std::string& path,
                                   const PipelineCacheIdentity& expected_id,
                                   std::vector<uint8_t>& out_raw_blob) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) return false;
  const std::streamsize sz = in.tellg();
  if (sz <= 0) return false;
  in.seekg(0, std::ios::beg);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
  return DecodePipelineCacheEnvelope(buf.data(), buf.size(), expected_id, out_raw_blob);
}

#ifdef D3D9_VK_HAS_VULKAN
VkPipelineCache LoadOrCreateVkPipelineCache(VkDevice device, const VkDispatch& dispatch,
                                            const std::string& path,
                                            const PipelineCacheIdentity& id) {
  if (!device || !dispatch.create_pipeline_cache) return VK_NULL_HANDLE;
  std::vector<uint8_t> raw;
  LoadPipelineCacheEnvelopeFile(path, id, raw);

  VkPipelineCacheCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  ci.initialDataSize = raw.size();
  ci.pInitialData = raw.empty() ? nullptr : raw.data();
  VkPipelineCache cache = VK_NULL_HANDLE;
  if (dispatch.create_pipeline_cache(device, &ci, nullptr, &cache) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  return cache;
}

bool SaveVkPipelineCache(VkDevice device, const VkDispatch& dispatch, VkPipelineCache cache,
                         const std::string& path, const PipelineCacheIdentity& id) {
  if (!device || !cache || !dispatch.get_pipeline_cache_data) return false;
  size_t sz = 0;
  if (dispatch.get_pipeline_cache_data(device, cache, &sz, nullptr) != VK_SUCCESS || sz == 0) {
    return false;
  }
  std::vector<uint8_t> raw(sz);
  if (dispatch.get_pipeline_cache_data(device, cache, &sz, raw.data()) != VK_SUCCESS) {
    return false;
  }
  raw.resize(sz);
  return SavePipelineCacheEnvelopeFile(path, id, raw);
}
#endif

}  // namespace mcla::d3d9_vk
