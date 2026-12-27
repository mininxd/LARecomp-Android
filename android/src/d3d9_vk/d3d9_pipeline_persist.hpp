#pragma once
// Atomic disk persistence for VkPipelineCache ("MCLAPIP" v1 envelope).
// Validates GPU vendor/device/driverVersion/pipelineCacheUUID so driver updates on
// Adreno, Mali, Xclipse, or PowerVR cleanly invalidate stale binary blobs instead of crashing.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "d3d9_vk_dispatch.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

struct PipelineCacheIdentity {
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  uint32_t driver_version = 0;
  std::array<uint8_t, 16> uuid{};

  bool operator==(const PipelineCacheIdentity& o) const {
    return vendor_id == o.vendor_id && device_id == o.device_id &&
           driver_version == o.driver_version && uuid == o.uuid;
  }
};

// Serializes / validates MCLAPIP v1 envelope (portable, host-testable).
bool EncodePipelineCacheEnvelope(const PipelineCacheIdentity& id,
                                 const std::vector<uint8_t>& raw_blob,
                                 std::vector<uint8_t>& out_envelope);

bool DecodePipelineCacheEnvelope(const uint8_t* data, size_t size,
                                 const PipelineCacheIdentity& expected_id,
                                 std::vector<uint8_t>& out_raw_blob);

bool SavePipelineCacheEnvelopeFile(const std::string& path, const PipelineCacheIdentity& id,
                                   const std::vector<uint8_t>& raw_blob);

bool LoadPipelineCacheEnvelopeFile(const std::string& path,
                                   const PipelineCacheIdentity& expected_id,
                                   std::vector<uint8_t>& out_raw_blob);

#ifdef D3D9_VK_HAS_VULKAN
VkPipelineCache LoadOrCreateVkPipelineCache(VkDevice device, const VkDispatch& dispatch,
                                            const std::string& path,
                                            const PipelineCacheIdentity& id);

bool SaveVkPipelineCache(VkDevice device, const VkDispatch& dispatch, VkPipelineCache cache,
                         const std::string& path, const PipelineCacheIdentity& id);
#endif

}  // namespace mcla::d3d9_vk
