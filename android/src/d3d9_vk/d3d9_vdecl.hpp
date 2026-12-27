#pragma once
// Xbox 360 big-endian D3DVERTEXELEMENT9 decoder -> Vulkan 1.1 vertex input state.
// Clean-room HLE module matching default.xex's SetVertexDeclaration (0x82178430 / 0x82417E88).

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "d3d9_types.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

// Portable subset of VkFormat values used for vertex attributes when Vulkan headers
// are not included (identical numeric values to vulkan_core.h).
enum class VertexFormat : uint32_t {
  kUndefined = 0,
  kR32Sfloat = 100,         // VK_FORMAT_R32_SFLOAT
  kR32G32Sfloat = 103,      // VK_FORMAT_R32G32_SFLOAT
  kR32G32B32Sfloat = 106,   // VK_FORMAT_R32G32B32_SFLOAT
  kR32G32B32A32Sfloat = 109,// VK_FORMAT_R32G32B32A32_SFLOAT
  kR8G8B8A8Unorm = 37,      // VK_FORMAT_R8G8B8A8_UNORM
  kR8G8B8A8Uint = 41,       // VK_FORMAT_R8G8B8A8_UINT
  kR8G8B8A8Snorm = 38,      // VK_FORMAT_R8G8B8A8_SNORM
  kR8G8B8A8Sint = 42,       // VK_FORMAT_R8G8B8A8_SINT
  kB8G8R8A8Unorm = 44,      // VK_FORMAT_B8G8R8A8_UNORM (D3DCOLOR)
  kR16G16Snorm = 78,        // VK_FORMAT_R16G16_SNORM
  kR16G16Unorm = 77,        // VK_FORMAT_R16G16_UNORM
  kR16G16Sint = 82,         // VK_FORMAT_R16G16_SINT
  kR16G16Uint = 81,         // VK_FORMAT_R16G16_UINT
  kR16G16Sfloat = 83,       // VK_FORMAT_R16G16_SFLOAT
  kR16G16B16A16Snorm = 92,  // VK_FORMAT_R16G16B16A16_SNORM
  kR16G16B16A16Unorm = 91,  // VK_FORMAT_R16G16B16A16_UNORM
  kR16G16B16A16Sint = 96,   // VK_FORMAT_R16G16B16A16_SINT
  kR16G16B16A16Uint = 95,   // VK_FORMAT_R16G16B16A16_UINT
  kR16G16B16A16Sfloat = 97, // VK_FORMAT_R16G16B16A16_SFLOAT
  kA2B10G10R10Unorm = 64,   // VK_FORMAT_A2B10G10R10_UNORM_PACK32
  kA2B10G10R10Snorm = 65,   // VK_FORMAT_A2B10G10R10_SNORM_PACK32
  kR32Uint = 98,            // VK_FORMAT_R32_UINT
  kR32G32Uint = 101,        // VK_FORMAT_R32G32_UINT
  kR32G32B32A32Uint = 107,  // VK_FORMAT_R32G32B32A32_UINT
  kR32Sint = 99,            // VK_FORMAT_R32_SINT
  kR32G32Sint = 102,        // VK_FORMAT_R32G32_SINT
  kR32G32B32A32Sint = 108,  // VK_FORMAT_R32G32B32A32_SINT
};

// Standard D3DDECLUSAGE values shared by Xbox 360 D3D9.
enum class DeclUsage : uint8_t {
  kPosition = 0,
  kBlendWeight = 1,
  kBlendIndices = 2,
  kNormal = 3,
  kPSize = 4,
  kTexCoord = 5,
  kTangent = 6,
  kBinormal = 7,
  kTessFactor = 8,
  kPositionT = 9,
  kColor = 10,
  kFog = 11,
  kDepth = 12,
  kSample = 13,
};

// Xbox 360 packed D3DVERTEXELEMENT9 layout (8 bytes, big-endian).
struct VertexElement {
  uint16_t stream = 0xFF;     // 0xFF = D3DDECL_END terminator
  uint16_t offset = 0;        // Byte offset within vertex stream
  uint32_t raw_type = 0;      // Xbox 360 D3DDECLTYPE encoded value
  uint8_t method = 0;
  DeclUsage usage = DeclUsage::kPosition;
  uint8_t usage_index = 0;
  VertexFormat format = VertexFormat::kUndefined;
  uint8_t byte_size = 0;
  bool needs_be_swap32 = false;
  bool needs_be_swap16 = false;
  bool is_packed_10_10_10_2 = false;
};

struct DecodedVertexDecl {
  uint32_t guest_addr = 0;
  uint64_t layout_hash = 0;
  std::vector<VertexElement> elements;
  std::vector<uint8_t> used_streams;

  bool valid() const { return !elements.empty(); }
  uint32_t MinStreamStride(uint32_t stream_idx) const;
};

struct VertexInputBindingDesc {
  uint32_t binding = 0;
  uint32_t stride = 0;
  bool per_instance = false;
};

struct VertexInputAttrDesc {
  uint32_t location = 0;
  uint32_t binding = 0;
  VertexFormat format = VertexFormat::kUndefined;
  uint32_t offset = 0;
};

struct VertexInputLayoutDesc {
  std::vector<VertexInputBindingDesc> bindings;
  std::vector<VertexInputAttrDesc> attributes;
  uint64_t hash = 0;
};

// Maps Xbox 360 D3DDECLTYPE value to Vulkan vertex format + endian metadata.
VertexElement DescribeDeclType(uint32_t raw_type);

// Decodes a big-endian D3DVERTEXELEMENT9 array from guest memory.
// Stops at stream == 0xFF (D3DDECL_END) or max_elements.
DecodedVertexDecl DecodeVertexElementsBe(const uint8_t* guest_mem, uint32_t mem_size,
                                         uint32_t elements_guest_addr,
                                         uint32_t max_elements = 32);

// Builds host-portable Vulkan binding/attribute descriptions using live stream strides.
VertexInputLayoutDesc BuildVertexInputLayout(const DecodedVertexDecl& decl,
                                             const std::array<VertexStreamBinding, 16>& streams);

// Caches decoded vertex declarations keyed by guest address.
class VertexDeclCache {
 public:
  const DecodedVertexDecl* GetOrDecode(const uint8_t* guest_mem, uint32_t mem_size,
                                       uint32_t elements_guest_addr);
  const DecodedVertexDecl* Find(uint32_t elements_guest_addr) const;
  void Invalidate(uint32_t elements_guest_addr);
  void Clear();
  size_t size() const { return cache_.size(); }

 private:
  std::unordered_map<uint32_t, DecodedVertexDecl> cache_;
};

#ifdef D3D9_VK_HAS_VULKAN
inline VkFormat ToVkFormat(VertexFormat f) {
  return static_cast<VkFormat>(static_cast<uint32_t>(f));
}
void FillVkVertexInput(const VertexInputLayoutDesc& layout,
                       std::vector<VkVertexInputBindingDescription>& out_bindings,
                       std::vector<VkVertexInputAttributeDescription>& out_attrs);
#endif

}  // namespace mcla::d3d9_vk
