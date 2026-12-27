#include "d3d9_cmd_queue.hpp"

namespace mcla::d3d9_vk {

void D3D9CmdQueue::Reset() {
  commands_.clear();
  stats_ = {};
  pass_open_ = false;
  active_color0_ = {};
  active_depth_ = {};
  has_last_pipeline_ = false;
  has_last_viewport_ = false;
  has_last_scissor_ = false;
  last_index_addr_ = 0;
  last_index_stride_ = 0;
  last_streams_ = {};
  has_last_stream_.fill(false);
  state_.dirty = dirty_bits::kAll;
}

void D3D9CmdQueue::SetViewport(const D3D9Viewport& vp) {
  if (state_.viewport == vp) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.viewport = vp;
  state_.dirty |= dirty_bits::kViewport;
}

void D3D9CmdQueue::SetScissor(const D3D9Rect& rect) {
  if (state_.scissor == rect) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.scissor = rect;
  state_.dirty |= dirty_bits::kScissor;
}

void D3D9CmdQueue::SetRenderTargets(const RenderTargetDesc& color0,
                                    const RenderTargetDesc& depth) {
  if (state_.color_targets[0] == color0 && state_.depth_target == depth) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.color_targets[0] = color0;
  state_.depth_target = depth;
  state_.dirty |= dirty_bits::kRenderTargets;
  rt_tracker_.RecordActiveTargets(state_);
}

void D3D9CmdQueue::SetVertexDecl(uint32_t decl_guest) {
  if (state_.vertex_decl_guest == decl_guest) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.vertex_decl_guest = decl_guest;
  state_.dirty |= dirty_bits::kVertexDecl;
}

void D3D9CmdQueue::SetShaders(uint64_t vs_hash, uint64_t ps_hash) {
  if (state_.vs_hash == vs_hash && state_.ps_hash == ps_hash) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.vs_hash = vs_hash;
  state_.ps_hash = ps_hash;
  state_.dirty |= dirty_bits::kShaders;
}

void D3D9CmdQueue::SetBlend(const BlendState& blend) {
  if (state_.blend == blend) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.blend = blend;
  state_.dirty |= dirty_bits::kBlend;
}

void D3D9CmdQueue::SetDepthStencil(const DepthStencilState& ds) {
  if (state_.depth_stencil == ds) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.depth_stencil = ds;
  state_.dirty |= dirty_bits::kDepthStencil;
}

void D3D9CmdQueue::SetRaster(const RasterState& rs) {
  if (state_.raster == rs) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.raster = rs;
  state_.dirty |= dirty_bits::kRaster;
}

void D3D9CmdQueue::BindVertexStream(uint32_t slot, uint32_t guest_addr,
                                    uint32_t offset, uint32_t stride) {
  if (slot >= kMaxVertexStreams) return;
  const VertexStreamBinding b{guest_addr, offset, stride};
  if (state_.streams[slot] == b) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.streams[slot] = b;
  state_.dirty |= dirty_bits::kVertexStream;
}

void D3D9CmdQueue::BindIndexBuffer(uint32_t guest_addr, uint32_t stride) {
  if (state_.index_buffer_guest == guest_addr && state_.index_stride == stride) {
    ++stats_.skipped_state_cmds;
    return;
  }
  state_.index_buffer_guest = guest_addr;
  state_.index_stride = stride;
  state_.dirty |= dirty_bits::kIndexBuffer;
}

bool D3D9CmdQueue::IsFullTargetClear(const ClearParams& params) const {
  if ((params.flags & 1u) == 0u || !state_.color_targets[0].valid()) {
    return false;
  }
  const auto& rt = state_.color_targets[0];
  if (params.rect.width == 0 || params.rect.height == 0) {
    return true;  // Empty rect means full-target clear in D3D9.
  }
  return params.rect.x <= 0 && params.rect.y <= 0 &&
         int64_t(params.rect.x) + int64_t(params.rect.width) >= int64_t(rt.width) &&
         int64_t(params.rect.y) + int64_t(params.rect.height) >= int64_t(rt.height);
}

void D3D9CmdQueue::EnsurePassOpen(bool triggered_by_full_clear) {
  if (pass_open_) {
    if (active_color0_ == state_.color_targets[0] && active_depth_ == state_.depth_target) {
      ++stats_.coalesced_passes;
      return;
    }
    FlushOpenPass();
  }
  DrawCmd begin;
  begin.type = CmdType::kBeginPass;
  begin.load_op_dont_care = triggered_by_full_clear;
  begin.color0 = state_.color_targets[0];
  begin.depth = state_.depth_target;
  commands_.push_back(begin);
  pass_open_ = true;
  active_color0_ = state_.color_targets[0];
  active_depth_ = state_.depth_target;
  ++stats_.render_passes;
  if (triggered_by_full_clear) {
    ++stats_.dont_care_passes;
  }
  // Reset per-pass dynamic bindings inside the new Vulkan render pass.
  has_last_pipeline_ = false;
  has_last_viewport_ = false;
  has_last_scissor_ = false;
  last_index_addr_ = 0;
  last_index_stride_ = 0;
  has_last_stream_.fill(false);
}

void D3D9CmdQueue::FlushOpenPass() {
  if (!pass_open_) return;
  DrawCmd end;
  end.type = CmdType::kEndPass;
  commands_.push_back(end);
  pass_open_ = false;
}

void D3D9CmdQueue::SyncDrawState(D3D9PrimitiveType prim) {
  const PipelineKey key = state_.ComputePipelineKey(prim);
  if (!has_last_pipeline_ || last_pipeline_ != key) {
    DrawCmd c;
    c.type = CmdType::kBindPipeline;
    c.pipeline = key;
    c.u0 = static_cast<uint32_t>(prim);
    commands_.push_back(c);
    last_pipeline_ = key;
    has_last_pipeline_ = true;
  } else {
    ++stats_.skipped_state_cmds;
  }
  if (!has_last_viewport_ || last_viewport_ != state_.viewport) {
    DrawCmd c;
    c.type = CmdType::kSetViewport;
    c.viewport = state_.viewport;
    commands_.push_back(c);
    last_viewport_ = state_.viewport;
    has_last_viewport_ = true;
  }
  if (!has_last_scissor_ || last_scissor_ != state_.scissor) {
    DrawCmd c;
    c.type = CmdType::kSetScissor;
    c.scissor = state_.scissor;
    commands_.push_back(c);
    last_scissor_ = state_.scissor;
    has_last_scissor_ = true;
  }
  for (uint32_t slot = 0; slot < kMaxVertexStreams; ++slot) {
    const VertexStreamBinding& b = state_.streams[slot];
    if (b.guest_addr == 0) continue;
    if (!has_last_stream_[slot] || last_streams_[slot] != b) {
      DrawCmd vb;
      vb.type = CmdType::kBindVertexBuffer;
      vb.i0 = static_cast<int32_t>(slot);
      vb.u0 = b.guest_addr;
      vb.u1 = b.offset;
      vb.u2 = b.stride;
      commands_.push_back(vb);
      last_streams_[slot] = b;
      has_last_stream_[slot] = true;
    } else {
      ++stats_.skipped_state_cmds;
    }
  }
  state_.dirty = 0;
}

void D3D9CmdQueue::Clear(const ClearParams& params) {
  const bool full = IsFullTargetClear(params);
  EnsurePassOpen(full);
  DrawCmd c;
  c.type = CmdType::kClear;
  c.clear = params;
  commands_.push_back(c);
}

void D3D9CmdQueue::DrawPrimitive(D3D9PrimitiveType prim, uint32_t start_vertex,
                                 uint32_t vertex_count) {
  if (vertex_count == 0) return;
  // Universal culling: skip dual-face culled polygonal draws before Vulkan bind work.
  if (state_.raster.cull_front && state_.raster.cull_back &&
      prim != D3D9PrimitiveType::kPointList && prim != D3D9PrimitiveType::kLineList &&
      prim != D3D9PrimitiveType::kLineStrip) {
    return;
  }
  EnsurePassOpen(false);
  SyncDrawState(prim);
  DrawCmd c;
  c.type = CmdType::kDraw;
  c.u0 = start_vertex;
  c.u1 = ExpandedTriangleListVertexCount(prim, vertex_count);
  commands_.push_back(c);
  ++stats_.submitted_draws;
}

void D3D9CmdQueue::DrawIndexedPrimitive(D3D9PrimitiveType prim, int32_t base_vertex,
                                        uint32_t start_index, uint32_t index_count) {
  if (index_count == 0) return;
  if (state_.raster.cull_front && state_.raster.cull_back &&
      prim != D3D9PrimitiveType::kPointList && prim != D3D9PrimitiveType::kLineList &&
      prim != D3D9PrimitiveType::kLineStrip) {
    return;
  }
  EnsurePassOpen(false);
  SyncDrawState(prim);
  if (last_index_addr_ != state_.index_buffer_guest ||
      last_index_stride_ != state_.index_stride) {
    DrawCmd ib;
    ib.type = CmdType::kBindIndexBuffer;
    ib.u0 = state_.index_buffer_guest;
    ib.u1 = state_.index_stride;
    commands_.push_back(ib);
    last_index_addr_ = state_.index_buffer_guest;
    last_index_stride_ = state_.index_stride;
  } else {
    ++stats_.skipped_state_cmds;
  }
  DrawCmd c;
  c.type = CmdType::kDrawIndexed;
  c.i0 = base_vertex;
  c.u0 = start_index;
  c.u1 = ExpandedTriangleListVertexCount(prim, index_count);
  commands_.push_back(c);
  ++stats_.submitted_draws;
}

void D3D9CmdQueue::Resolve(uint32_t dest_guest_addr) {
  rt_tracker_.RecordTargetAddr(dest_guest_addr);
  FlushOpenPass();
  DrawCmd c;
  c.type = CmdType::kResolve;
  c.u0 = dest_guest_addr;
  commands_.push_back(c);
  ++stats_.resolves;
}

void D3D9CmdQueue::Present() {
  FlushOpenPass();
  DrawCmd c;
  c.type = CmdType::kPresent;
  commands_.push_back(c);
}

}  // namespace mcla::d3d9_vk
