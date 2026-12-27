#pragma once
// Direct D3D9 -> Vulkan command queue bypassing Xbox 360 PM4 serialization.
// Performs automatic redundant-state elimination and TBDR LOAD_OP_DONT_CARE tracking.

#include <cstdint>
#include <vector>

#include "d3d9_state.hpp"
#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

enum class CmdType : uint8_t {
  kBeginPass,
  kEndPass,
  kSetViewport,
  kSetScissor,
  kBindPipeline,
  kBindVertexBuffer,
  kBindIndexBuffer,
  kClear,
  kDraw,
  kDrawIndexed,
  kResolve,
  kPresent,
};

struct ClearParams {
  uint32_t flags = 0;  // bit 0 = color, bit 1 = depth, bit 2 = stencil
  float rgba[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  float depth = 1.0f;
  uint32_t stencil = 0;
  D3D9Rect rect{};
};

struct DrawCmd {
  CmdType type = CmdType::kDraw;
  bool load_op_dont_care = false;
  uint32_t u0 = 0;
  uint32_t u1 = 0;
  uint32_t u2 = 0;
  int32_t i0 = 0;
  PipelineKey pipeline{};
  D3D9Viewport viewport{};
  D3D9Rect scissor{};
  RenderTargetDesc color0{};
  RenderTargetDesc depth{};
  ClearParams clear{};
};

struct QueueStats {
  uint64_t submitted_draws = 0;
  uint64_t skipped_state_cmds = 0;
  uint64_t render_passes = 0;
  uint64_t dont_care_passes = 0;
  uint64_t coalesced_passes = 0;
  uint64_t resolves = 0;
};

class D3D9CmdQueue {
 public:
  void Reset();

  void SetViewport(const D3D9Viewport& vp);
  void SetScissor(const D3D9Rect& rect);
  void SetRenderTargets(const RenderTargetDesc& color0, const RenderTargetDesc& depth);
  void SetVertexDecl(uint32_t decl_guest);
  void SetShaders(uint64_t vs_hash, uint64_t ps_hash);
  void SetBlend(const BlendState& blend);
  void SetDepthStencil(const DepthStencilState& ds);
  void SetRaster(const RasterState& rs);
  void BindVertexStream(uint32_t slot, uint32_t guest_addr, uint32_t offset, uint32_t stride);
  void BindIndexBuffer(uint32_t guest_addr, uint32_t stride);

  void Clear(const ClearParams& params);
  void DrawPrimitive(D3D9PrimitiveType prim, uint32_t start_vertex, uint32_t vertex_count);
  void DrawIndexedPrimitive(D3D9PrimitiveType prim, int32_t base_vertex,
                            uint32_t start_index, uint32_t index_count);
  void Resolve(uint32_t dest_guest_addr);
  void Present();

  void FlushOpenPass();

  const std::vector<DrawCmd>& commands() const { return commands_; }
  const QueueStats& stats() const { return stats_; }
  const RenderTargetTracker& rt_tracker() const { return rt_tracker_; }
  D3D9State& state() { return state_; }
  const D3D9State& state() const { return state_; }

 private:
  void EnsurePassOpen(bool triggered_by_full_clear);
  void SyncDrawState(D3D9PrimitiveType prim);
  bool IsFullTargetClear(const ClearParams& params) const;

  D3D9State state_{};
  RenderTargetTracker rt_tracker_{};
  std::vector<DrawCmd> commands_;
  QueueStats stats_{};

  bool pass_open_ = false;
  RenderTargetDesc active_color0_{};
  RenderTargetDesc active_depth_{};
  PipelineKey last_pipeline_{};
  bool has_last_pipeline_ = false;
  D3D9Viewport last_viewport_{};
  bool has_last_viewport_ = false;
  D3D9Rect last_scissor_{};
  bool has_last_scissor_ = false;
  uint32_t last_index_addr_ = 0;
  uint32_t last_index_stride_ = 0;
  std::array<VertexStreamBinding, kMaxVertexStreams> last_streams_{};
  std::array<bool, kMaxVertexStreams> has_last_stream_{};
};

}  // namespace mcla::d3d9_vk
