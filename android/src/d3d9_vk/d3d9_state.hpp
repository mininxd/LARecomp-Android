#pragma once
// Host-side D3D9 state mirror, StateBlock HLE, and RenderTargetTracker.
// Mirrors mc3dr's src/game/stateblock_hle.h and src/game/rt_tracker.h.

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

constexpr uint32_t kMaxColorTargets = 4;
constexpr uint32_t kMaxVertexStreams = 16;
constexpr uint32_t kMaxTextureSlots = 16;
constexpr uint32_t kMaxFloat4Constants = 256;

namespace dirty_bits {
constexpr uint32_t kViewport = 1u << 0;
constexpr uint32_t kScissor = 1u << 1;
constexpr uint32_t kVertexDecl = 1u << 2;
constexpr uint32_t kVertexStream = 1u << 3;
constexpr uint32_t kIndexBuffer = 1u << 4;
constexpr uint32_t kShaders = 1u << 5;
constexpr uint32_t kBlend = 1u << 6;
constexpr uint32_t kDepthStencil = 1u << 7;
constexpr uint32_t kRaster = 1u << 8;
constexpr uint32_t kRenderTargets = 1u << 9;
constexpr uint32_t kTextures = 1u << 10;
constexpr uint32_t kConstants = 1u << 11;
constexpr uint32_t kAll = 0x0FFFu;
}  // namespace dirty_bits

struct PipelineKey {
  uint64_t hash = 0;

  bool operator==(const PipelineKey& o) const { return hash == o.hash; }
  bool operator!=(const PipelineKey& o) const { return hash != o.hash; }
};

struct D3D9State {
  uint32_t dirty = dirty_bits::kAll;
  D3D9Viewport viewport{};
  D3D9Rect scissor{};
  uint32_t vertex_decl_guest = 0;
  std::array<VertexStreamBinding, kMaxVertexStreams> streams{};
  uint32_t index_buffer_guest = 0;
  uint32_t index_stride = 2;
  uint64_t vs_hash = 0;
  uint64_t ps_hash = 0;
  BlendState blend{};
  DepthStencilState depth_stencil{};
  RasterState raster{};
  std::array<RenderTargetDesc, kMaxColorTargets> color_targets{};
  RenderTargetDesc depth_target{};
  std::array<uint32_t, kMaxTextureSlots> textures{};
  std::array<std::array<float, 4>, kMaxFloat4Constants> vs_constants{};
  std::array<std::array<float, 4>, kMaxFloat4Constants> ps_constants{};

  PipelineKey ComputePipelineKey(D3D9PrimitiveType prim) const;
};

// Tracks guest addresses written as GPU render/depth targets so texture sampling
// resolves directly to live host VkImageViews instead of stale guest RAM.
class RenderTargetTracker {
 public:
  void RecordTargetAddr(uint32_t guest_addr);
  void RecordActiveTargets(const D3D9State& state);
  bool IsKnownRenderTarget(uint32_t guest_addr) const;
  uint32_t TrackedCount() const { return static_cast<uint32_t>(known_addrs_.size()); }
  void Clear() { known_addrs_.clear(); }

 private:
  std::unordered_set<uint32_t> known_addrs_;
};

// Host-side D3D9 StateBlock HLE (Begin / End / Create / Capture / Apply / Delete).
class StateBlockStore {
 public:
  uint32_t Create(const D3D9State& current);
  bool Begin();
  uint32_t End();
  bool Capture(uint32_t token, const D3D9State& current);
  bool Apply(uint32_t token, D3D9State& target) const;
  bool Delete(uint32_t token);
  bool IsRecording() const { return recording_; }

  void RecordViewport(const D3D9Viewport& vp);
  void RecordBlend(const BlendState& blend);
  void RecordDepthStencil(const DepthStencilState& ds);
  void RecordRaster(const RasterState& rs);
  void RecordVertexDecl(uint32_t decl_guest);

 private:
  struct Block {
    uint32_t mask = 0;
    D3D9State snapshot{};
  };

  bool recording_ = false;
  uint32_t next_token_ = 1;
  Block pending_{};
  std::unordered_map<uint32_t, Block> blocks_;
};

}  // namespace mcla::d3d9_vk
