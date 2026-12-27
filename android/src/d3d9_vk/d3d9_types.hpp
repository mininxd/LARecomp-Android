#pragma once
// Xbox 360 D3D9 ABI types, verified offsets, and function addresses from default.xex.
// Clean-room HLE interface modeled after mc3dr's src/d3d/d3d8.cpp + src/game/*_hle.

#include <array>
#include <cstdint>
#include <cstring>

namespace mcla::d3d9_vk {

// Verified MCLA Xbox 360 D3D9 / grcDevice guest addresses (default.xex).
namespace guest_addrs {
constexpr uint32_t kD3DDevicePtrGlobal = 0x82839254u;
constexpr uint32_t kCachedVertexDeclGlobal = 0x828393A8u;

// High-level grcDevice wrappers (top callers in default.xex).
constexpr uint32_t kGrcSetVertexDecl = 0x82178430u;     // 18 callers
constexpr uint32_t kGrcDrawIndexed = 0x821795F8u;       // 7 callers
constexpr uint32_t kGrcReleaseResource = 0x82178A48u;   // 6 callers
constexpr uint32_t kGrcSetViewport = 0x82177B80u;       // 5 callers
constexpr uint32_t kGrcDrawPrimitive = 0x82179588u;     // 5 callers
constexpr uint32_t kGrcBeginTiling = 0x8217A470u;       // 3 callers

// Underlying Xbox 360 D3D9 device methods.
constexpr uint32_t kD3DFlushRing = 0x82412710u;
constexpr uint32_t kD3DGetViewport = 0x82415D78u;
constexpr uint32_t kD3DSetViewport = 0x82416540u;
constexpr uint32_t kD3DSetVertexDecl = 0x82417E88u;
constexpr uint32_t kD3DEndSceneOrResolve = 0x8241C7C0u;
constexpr uint32_t kD3DDrawIndexedPrimitive = 0x8241D230u;
constexpr uint32_t kD3DDrawPrimitive = 0x8241D620u;
}  // namespace guest_addrs

// Verified IDirect3DDevice9 struct offsets observed in disassembly.
namespace device_offsets {
constexpr uint32_t kDirtyFlags64 = 0x0010u;
constexpr uint32_t kRingWritePtr = 0x0030u;      // +48
constexpr uint32_t kRingWriteLimit = 0x0038u;    // +56
constexpr uint32_t kPendingStateByte = 0x2ABCu;
constexpr uint32_t kVertexDeclaration = 0x2E2Cu;
constexpr uint32_t kViewport = 0x3168u;          // x, y, w, h, min_z, max_z (floats)
constexpr uint32_t kFlushState = 0x31B0u;
constexpr uint32_t kEndSceneWritePtr = 0x3440u;
constexpr uint32_t kEndSceneLimit = 0x3444u;
}  // namespace device_offsets

// Xbox 360 Xenos / D3D9 primitive types.
enum class D3D9PrimitiveType : uint32_t {
  kPointList = 0x01,
  kLineList = 0x02,
  kLineStrip = 0x03,
  kTriangleList = 0x04,
  kTriangleFan = 0x05,
  kTriangleStrip = 0x06,
  kTriangleWithWFlags = 0x07,
  kRectangleList = 0x08,
  kLineLoop = 0x0C,
  kQuadList = 0x0D,
  kQuadStrip = 0x0E,
  kPolygon = 0x0F,
};

struct D3D9Viewport {
  float x = 0.0f;
  float y = 0.0f;
  float width = 1280.0f;
  float height = 720.0f;
  float min_z = 0.0f;
  float max_z = 1.0f;

  bool operator==(const D3D9Viewport& o) const {
    return x == o.x && y == o.y && width == o.width && height == o.height &&
           min_z == o.min_z && max_z == o.max_z;
  }
  bool operator!=(const D3D9Viewport& o) const { return !(*this == o); }
};

struct D3D9Rect {
  int32_t x = 0;
  int32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const D3D9Rect& o) const {
    return x == o.x && y == o.y && width == o.width && height == o.height;
  }
  bool operator!=(const D3D9Rect& o) const { return !(*this == o); }
};

struct BlendState {
  bool enable = false;
  uint32_t src_color = 1;  // D3DBLEND_ONE
  uint32_t dst_color = 0;
  uint32_t color_op = 1;   // ADD
  uint32_t src_alpha = 1;
  uint32_t dst_alpha = 0;
  uint32_t alpha_op = 1;
  uint32_t write_mask = 0xFu;

  bool operator==(const BlendState& o) const {
    return std::memcmp(this, &o, sizeof(*this)) == 0;
  }
  bool operator!=(const BlendState& o) const { return !(*this == o); }
};

struct DepthStencilState {
  bool depth_test = true;
  bool depth_write = true;
  uint32_t depth_func = 4;  // LESSEQUAL
  bool stencil_test = false;
  uint32_t stencil_read_mask = 0xFFu;
  uint32_t stencil_write_mask = 0xFFu;

  bool operator==(const DepthStencilState& o) const {
    return std::memcmp(this, &o, sizeof(*this)) == 0;
  }
  bool operator!=(const DepthStencilState& o) const { return !(*this == o); }
};

struct RasterState {
  bool cull_front = false;
  bool cull_back = true;
  bool front_ccw = false;
  bool scissor_enable = false;

  bool operator==(const RasterState& o) const {
    return std::memcmp(this, &o, sizeof(*this)) == 0;
  }
  bool operator!=(const RasterState& o) const { return !(*this == o); }
};

struct RenderTargetDesc {
  uint32_t guest_addr = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t format = 0;
  uint32_t msaa_samples = 1;

  bool valid() const { return guest_addr != 0 && width != 0 && height != 0; }
  bool operator==(const RenderTargetDesc& o) const {
    return std::memcmp(this, &o, sizeof(*this)) == 0;
  }
  bool operator!=(const RenderTargetDesc& o) const { return !(*this == o); }
};

struct VertexStreamBinding {
  uint32_t guest_addr = 0;
  uint32_t offset = 0;
  uint32_t stride = 0;

  bool operator==(const VertexStreamBinding& o) const {
    return guest_addr == o.guest_addr && offset == o.offset && stride == o.stride;
  }
  bool operator!=(const VertexStreamBinding& o) const { return !(*this == o); }
};

// Helper for reading Xbox 360 big-endian memory safely.
inline uint32_t ReadBe32(const uint8_t* mem, uint32_t offset) {
  const uint8_t* p = mem + offset;
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline float ReadBeFloat(const uint8_t* mem, uint32_t offset) {
  const uint32_t bits = ReadBe32(mem, offset);
  float v;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

inline D3D9Viewport DecodeViewportBe(const uint8_t* mem, uint32_t device_offset) {
  const uint32_t vp = device_offset + device_offsets::kViewport;
  return D3D9Viewport{
      ReadBeFloat(mem, vp + 0x00),
      ReadBeFloat(mem, vp + 0x04),
      ReadBeFloat(mem, vp + 0x08),
      ReadBeFloat(mem, vp + 0x0C),
      ReadBeFloat(mem, vp + 0x10),
      ReadBeFloat(mem, vp + 0x14),
  };
}

// Converts Xenos/D3D9 quad-list or triangle-fan index counts to triangle-list counts.
inline uint32_t ExpandedTriangleListVertexCount(D3D9PrimitiveType prim, uint32_t raw_count) {
  switch (prim) {
    case D3D9PrimitiveType::kQuadList:
      return (raw_count / 4u) * 6u;
    case D3D9PrimitiveType::kTriangleFan:
      return (raw_count >= 3u) ? (raw_count - 2u) * 3u : 0u;
    case D3D9PrimitiveType::kRectangleList:
      return (raw_count / 3u) * 6u;
    default:
      return raw_count;
  }
}

// FNV-1a 64-bit hash for pipeline keys (zero allocations, portable across ARM64/x64).
inline uint64_t HashBytes64(const void* data, size_t size, uint64_t seed = 14695981039346656037ULL) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  uint64_t h = seed;
  for (size_t i = 0; i < size; ++i) {
    h ^= bytes[i];
    h *= 1099511628211ULL;
  }
  return h;
}

}  // namespace mcla::d3d9_vk
