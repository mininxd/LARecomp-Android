#include "d3d9_vdecl.hpp"

#include <algorithm>

namespace mcla::d3d9_vk {

namespace {

uint16_t ReadBe16(const uint8_t* mem, uint32_t offset) {
  return static_cast<uint16_t>((uint16_t(mem[offset]) << 8) | uint16_t(mem[offset + 1]));
}

// Xbox 360 D3DDECLTYPE encoding (XDK D3D9 headers, distinct from PC D3D9 enum).
// Lower bits carry format/component info; common Xenos values are decoded explicitly.
constexpr uint32_t kX360DeclFloat1 = 0x002C83A4u;
constexpr uint32_t kX360DeclFloat2 = 0x002C23A5u;
constexpr uint32_t kX360DeclFloat3 = 0x002A23B9u;
constexpr uint32_t kX360DeclFloat4 = 0x001A23A6u;
constexpr uint32_t kX360DeclD3DColor = 0x00182886u;
constexpr uint32_t kX360DeclUbyte4 = 0x001A2286u;
constexpr uint32_t kX360DeclByte4 = 0x001A2086u;
constexpr uint32_t kX360DeclUbyte4NAlt = 0x00182286u;
constexpr uint32_t kX360DeclByte4N = 0x00182086u;
constexpr uint32_t kX360DeclShort2 = 0x002C2199u;
constexpr uint32_t kX360DeclShort4 = 0x001A219Au;
constexpr uint32_t kX360DeclShort2N = 0x002C2099u;
constexpr uint32_t kX360DeclShort4N = 0x001A209Au;
constexpr uint32_t kX360DeclUShort2 = 0x002C2299u;
constexpr uint32_t kX360DeclUShort4 = 0x001A229Au;
constexpr uint32_t kX360DeclUShort2N = 0x002C2399u;
constexpr uint32_t kX360DeclUShort4N = 0x001A239Au;
constexpr uint32_t kX360DeclUDec3 = 0x002A22B6u;
constexpr uint32_t kX360DeclDec3N = 0x002A21B6u;
constexpr uint32_t kX360DeclUDec3N = 0x002A23B6u;
constexpr uint32_t kX360DeclDHen3N = 0x002A21B7u;
constexpr uint32_t kX360DeclHen3N = 0x002A23B7u;
constexpr uint32_t kX360DeclFloat16_2 = 0x002C239Fu;
constexpr uint32_t kX360DeclFloat16_4 = 0x001A23A0u;
constexpr uint32_t kX360DeclInt1 = 0x002C819Fu;
constexpr uint32_t kX360DeclUInt1 = 0x002C829Fu;
constexpr uint32_t kX360DeclInt4 = 0x001A21A2u;
constexpr uint32_t kX360DeclUInt4 = 0x001A22A2u;

// Also support standard small enum IDs (0..16) used in PC-style synthetic fixtures.
constexpr uint32_t kPcDeclFloat1 = 0;
constexpr uint32_t kPcDeclFloat2 = 1;
constexpr uint32_t kPcDeclFloat3 = 2;
constexpr uint32_t kPcDeclFloat4 = 3;
constexpr uint32_t kPcDeclD3DColor = 4;
constexpr uint32_t kPcDeclUbyte4 = 5;
constexpr uint32_t kPcDeclShort2 = 6;
constexpr uint32_t kPcDeclShort4 = 7;
constexpr uint32_t kPcDeclUbyte4N = 8;
constexpr uint32_t kPcDeclShort2N = 9;
constexpr uint32_t kPcDeclShort4N = 10;
constexpr uint32_t kPcDeclUShort2N = 11;
constexpr uint32_t kPcDeclUShort4N = 12;
constexpr uint32_t kPcDeclUDec3 = 13;
constexpr uint32_t kPcDeclDec3N = 14;
constexpr uint32_t kPcDeclFloat16_2 = 15;
constexpr uint32_t kPcDeclFloat16_4 = 16;

}  // namespace

VertexElement DescribeDeclType(uint32_t raw_type) {
  VertexElement el{};
  el.raw_type = raw_type;
  switch (raw_type) {
    case kX360DeclFloat1:
    case kPcDeclFloat1:
      el.format = VertexFormat::kR32Sfloat;
      el.byte_size = 4;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclFloat2:
    case kPcDeclFloat2:
      el.format = VertexFormat::kR32G32Sfloat;
      el.byte_size = 8;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclFloat3:
    case kPcDeclFloat3:
      el.format = VertexFormat::kR32G32B32Sfloat;
      el.byte_size = 12;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclFloat4:
    case kPcDeclFloat4:
      el.format = VertexFormat::kR32G32B32A32Sfloat;
      el.byte_size = 16;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclD3DColor:
    case kPcDeclD3DColor:
      el.format = VertexFormat::kB8G8R8A8Unorm;
      el.byte_size = 4;
      break;
    case kX360DeclUbyte4:
    case kPcDeclUbyte4:
      el.format = VertexFormat::kR8G8B8A8Uint;
      el.byte_size = 4;
      break;
    case kX360DeclByte4:
      el.format = VertexFormat::kR8G8B8A8Sint;
      el.byte_size = 4;
      break;
    case kX360DeclUbyte4NAlt:
    case kPcDeclUbyte4N:
      el.format = VertexFormat::kR8G8B8A8Unorm;
      el.byte_size = 4;
      break;
    case kX360DeclByte4N:
      el.format = VertexFormat::kR8G8B8A8Snorm;
      el.byte_size = 4;
      break;
    case kX360DeclShort2:
    case kPcDeclShort2:
      el.format = VertexFormat::kR16G16Sint;
      el.byte_size = 4;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclShort4:
    case kPcDeclShort4:
      el.format = VertexFormat::kR16G16B16A16Sint;
      el.byte_size = 8;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclShort2N:
    case kPcDeclShort2N:
      el.format = VertexFormat::kR16G16Snorm;
      el.byte_size = 4;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclShort4N:
    case kPcDeclShort4N:
      el.format = VertexFormat::kR16G16B16A16Snorm;
      el.byte_size = 8;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclUShort2:
      el.format = VertexFormat::kR16G16Uint;
      el.byte_size = 4;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclUShort4:
      el.format = VertexFormat::kR16G16B16A16Uint;
      el.byte_size = 8;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclUShort2N:
    case kPcDeclUShort2N:
      el.format = VertexFormat::kR16G16Unorm;
      el.byte_size = 4;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclUShort4N:
    case kPcDeclUShort4N:
      el.format = VertexFormat::kR16G16B16A16Unorm;
      el.byte_size = 8;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclUDec3:
    case kPcDeclUDec3:
    case kX360DeclUDec3N:
    case kX360DeclHen3N:
      el.format = VertexFormat::kA2B10G10R10Unorm;
      el.byte_size = 4;
      el.needs_be_swap32 = true;
      el.is_packed_10_10_10_2 = true;
      break;
    case kX360DeclDec3N:
    case kPcDeclDec3N:
    case kX360DeclDHen3N:
      el.format = VertexFormat::kA2B10G10R10Snorm;
      el.byte_size = 4;
      el.needs_be_swap32 = true;
      el.is_packed_10_10_10_2 = true;
      break;
    case kX360DeclFloat16_2:
    case kPcDeclFloat16_2:
      el.format = VertexFormat::kR16G16Sfloat;
      el.byte_size = 4;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclFloat16_4:
    case kPcDeclFloat16_4:
      el.format = VertexFormat::kR16G16B16A16Sfloat;
      el.byte_size = 8;
      el.needs_be_swap16 = true;
      break;
    case kX360DeclInt1:
      el.format = VertexFormat::kR32Sint;
      el.byte_size = 4;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclUInt1:
      el.format = VertexFormat::kR32Uint;
      el.byte_size = 4;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclInt4:
      el.format = VertexFormat::kR32G32B32A32Sint;
      el.byte_size = 16;
      el.needs_be_swap32 = true;
      break;
    case kX360DeclUInt4:
      el.format = VertexFormat::kR32G32B32A32Uint;
      el.byte_size = 16;
      el.needs_be_swap32 = true;
      break;
    default:
      // Fallback: check Xenos base format bits in low byte for unknown variants.
      if ((raw_type & 0x3Fu) == 0x26u || (raw_type & 0x3Fu) == 0x25u) {
        el.format = VertexFormat::kR32G32B32A32Sfloat;
        el.byte_size = 16;
        el.needs_be_swap32 = true;
      } else {
        el.format = VertexFormat::kUndefined;
        el.byte_size = 0;
      }
      break;
  }
  return el;
}

uint32_t DecodedVertexDecl::MinStreamStride(uint32_t stream_idx) const {
  uint32_t max_end = 0;
  for (const auto& el : elements) {
    if (el.stream == stream_idx) {
      max_end = std::max<uint32_t>(max_end, el.offset + el.byte_size);
    }
  }
  return max_end;
}

DecodedVertexDecl DecodeVertexElementsBe(const uint8_t* guest_mem, uint32_t mem_size,
                                         uint32_t elements_guest_addr, uint32_t max_elements) {
  DecodedVertexDecl decl{};
  decl.guest_addr = elements_guest_addr;
  if (!guest_mem || elements_guest_addr >= mem_size) {
    return decl;
  }
  uint64_t h = 14695981039346656037ULL;
  uint32_t cursor = elements_guest_addr;
  for (uint32_t i = 0; i < max_elements; ++i) {
    if (cursor + 8u > mem_size) break;
    // Xbox 360 D3DVERTEXELEMENT9 is 8 bytes:
    //   u16 stream, u16 offset, u32 type_or_packed (on XDK: 1 byte type? Actually 4B DWORD Type,
    //   then 1B Method, 1B Usage, 1B UsageIndex -> total 11B? No: XDK D3DVERTEXELEMENT9 is 12B?
    //   XDK layout: WORD Stream(0), WORD Offset(2), DWORD Type(4), BYTE Method(8), BYTE Usage(9),
    //   BYTE UsageIndex(10), BYTE pad(11) -> 12 bytes total.
    if (cursor + 12u > mem_size) break;
    const uint16_t stream = ReadBe16(guest_mem, cursor + 0);
    if (stream == 0x00FFu || stream == 0xFFFFu) {
      break;
    }
    const uint16_t offset = ReadBe16(guest_mem, cursor + 2);
    const uint32_t raw_type = ReadBe32(guest_mem, cursor + 4);
    const uint8_t method = guest_mem[cursor + 8];
    const uint8_t usage = guest_mem[cursor + 9];
    const uint8_t usage_index = guest_mem[cursor + 10];
    cursor += 12u;

    VertexElement el = DescribeDeclType(raw_type);
    el.stream = stream;
    el.offset = offset;
    el.method = method;
    el.usage = static_cast<DeclUsage>(usage);
    el.usage_index = usage_index;

    decl.elements.push_back(el);
    if (stream < 16u &&
        std::find(decl.used_streams.begin(), decl.used_streams.end(), uint8_t(stream)) ==
            decl.used_streams.end()) {
      decl.used_streams.push_back(static_cast<uint8_t>(stream));
    }

    h = HashBytes64(&el.stream, sizeof(el.stream), h);
    h = HashBytes64(&el.offset, sizeof(el.offset), h);
    h = HashBytes64(&el.format, sizeof(el.format), h);
    h = HashBytes64(&usage, sizeof(usage), h);
    h = HashBytes64(&usage_index, sizeof(usage_index), h);
  }
  std::sort(decl.used_streams.begin(), decl.used_streams.end());
  decl.layout_hash = h;
  return decl;
}

VertexInputLayoutDesc BuildVertexInputLayout(
    const DecodedVertexDecl& decl, const std::array<VertexStreamBinding, 16>& streams) {
  VertexInputLayoutDesc out{};
  uint64_t h = decl.layout_hash;
  for (uint8_t stream_idx : decl.used_streams) {
    const uint32_t live_stride = (stream_idx < streams.size()) ? streams[stream_idx].stride : 0u;
    const uint32_t stride = live_stride ? live_stride : decl.MinStreamStride(stream_idx);
    out.bindings.push_back(VertexInputBindingDesc{stream_idx, stride, false});
    h = HashBytes64(&stream_idx, sizeof(stream_idx), h);
    h = HashBytes64(&stride, sizeof(stride), h);
  }
  uint32_t loc = 0;
  for (const auto& el : decl.elements) {
    if (el.format == VertexFormat::kUndefined || el.stream >= 16u) {
      ++loc;
      continue;
    }
    out.attributes.push_back(VertexInputAttrDesc{loc, el.stream, el.format, el.offset});
    ++loc;
  }
  out.hash = h;
  return out;
}

const DecodedVertexDecl* VertexDeclCache::GetOrDecode(const uint8_t* guest_mem, uint32_t mem_size,
                                                      uint32_t elements_guest_addr) {
  if (elements_guest_addr == 0) return nullptr;
  auto it = cache_.find(elements_guest_addr);
  if (it != cache_.end()) {
    return &it->second;
  }
  DecodedVertexDecl decoded = DecodeVertexElementsBe(guest_mem, mem_size, elements_guest_addr);
  auto [ins, _] = cache_.emplace(elements_guest_addr, std::move(decoded));
  return &ins->second;
}

const DecodedVertexDecl* VertexDeclCache::Find(uint32_t elements_guest_addr) const {
  auto it = cache_.find(elements_guest_addr);
  return (it != cache_.end()) ? &it->second : nullptr;
}

void VertexDeclCache::Invalidate(uint32_t elements_guest_addr) {
  cache_.erase(elements_guest_addr);
}

void VertexDeclCache::Clear() {
  cache_.clear();
}

#ifdef D3D9_VK_HAS_VULKAN
void FillVkVertexInput(const VertexInputLayoutDesc& layout,
                       std::vector<VkVertexInputBindingDescription>& out_bindings,
                       std::vector<VkVertexInputAttributeDescription>& out_attrs) {
  out_bindings.clear();
  out_bindings.reserve(layout.bindings.size());
  for (const auto& b : layout.bindings) {
    VkVertexInputBindingDescription d{};
    d.binding = b.binding;
    d.stride = b.stride;
    d.inputRate = b.per_instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
    out_bindings.push_back(d);
  }
  out_attrs.clear();
  out_attrs.reserve(layout.attributes.size());
  for (const auto& a : layout.attributes) {
    VkVertexInputAttributeDescription d{};
    d.location = a.location;
    d.binding = a.binding;
    d.format = ToVkFormat(a.format);
    d.offset = a.offset;
    out_attrs.push_back(d);
  }
}
#endif

}  // namespace mcla::d3d9_vk
