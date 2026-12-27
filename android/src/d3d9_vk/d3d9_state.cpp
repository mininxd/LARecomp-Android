#include "d3d9_state.hpp"

namespace mcla::d3d9_vk {

PipelineKey D3D9State::ComputePipelineKey(D3D9PrimitiveType prim) const {
  uint64_t h = HashBytes64(&vs_hash, sizeof(vs_hash));
  h = HashBytes64(&ps_hash, sizeof(ps_hash), h);
  h = HashBytes64(&vertex_decl_guest, sizeof(vertex_decl_guest), h);
  const uint32_t prim_u32 = static_cast<uint32_t>(prim);
  h = HashBytes64(&prim_u32, sizeof(prim_u32), h);
  h = HashBytes64(&blend, sizeof(blend), h);
  h = HashBytes64(&depth_stencil, sizeof(depth_stencil), h);
  h = HashBytes64(&raster, sizeof(raster), h);
  for (const auto& rt : color_targets) {
    h = HashBytes64(&rt.format, sizeof(rt.format), h);
    h = HashBytes64(&rt.msaa_samples, sizeof(rt.msaa_samples), h);
  }
  h = HashBytes64(&depth_target.format, sizeof(depth_target.format), h);
  return PipelineKey{h};
}

void RenderTargetTracker::RecordTargetAddr(uint32_t guest_addr) {
  if (guest_addr != 0) {
    known_addrs_.insert(guest_addr);
  }
}

void RenderTargetTracker::RecordActiveTargets(const D3D9State& state) {
  for (const auto& rt : state.color_targets) {
    if (rt.valid()) {
      known_addrs_.insert(rt.guest_addr);
    }
  }
  if (state.depth_target.valid()) {
    known_addrs_.insert(state.depth_target.guest_addr);
  }
}

bool RenderTargetTracker::IsKnownRenderTarget(uint32_t guest_addr) const {
  return guest_addr != 0 && known_addrs_.count(guest_addr) != 0;
}

uint32_t StateBlockStore::Create(const D3D9State& current) {
  const uint32_t token = next_token_++;
  Block b;
  b.mask = dirty_bits::kAll;
  b.snapshot = current;
  blocks_.emplace(token, b);
  return token;
}

bool StateBlockStore::Begin() {
  if (recording_) {
    return false;
  }
  recording_ = true;
  pending_ = {};
  return true;
}

uint32_t StateBlockStore::End() {
  if (!recording_) {
    return 0;
  }
  recording_ = false;
  const uint32_t token = next_token_++;
  blocks_.emplace(token, pending_);
  pending_ = {};
  return token;
}

bool StateBlockStore::Capture(uint32_t token, const D3D9State& current) {
  auto it = blocks_.find(token);
  if (it == blocks_.end()) {
    return false;
  }
  it->second.snapshot = current;
  it->second.mask = dirty_bits::kAll;
  return true;
}

bool StateBlockStore::Apply(uint32_t token, D3D9State& target) const {
  auto it = blocks_.find(token);
  if (it == blocks_.end()) {
    return false;
  }
  const Block& b = it->second;
  if (b.mask & dirty_bits::kViewport) target.viewport = b.snapshot.viewport;
  if (b.mask & dirty_bits::kScissor) target.scissor = b.snapshot.scissor;
  if (b.mask & dirty_bits::kVertexDecl) target.vertex_decl_guest = b.snapshot.vertex_decl_guest;
  if (b.mask & dirty_bits::kBlend) target.blend = b.snapshot.blend;
  if (b.mask & dirty_bits::kDepthStencil) target.depth_stencil = b.snapshot.depth_stencil;
  if (b.mask & dirty_bits::kRaster) target.raster = b.snapshot.raster;
  if (b.mask == dirty_bits::kAll) {
    target = b.snapshot;
  }
  target.dirty |= b.mask;
  return true;
}

bool StateBlockStore::Delete(uint32_t token) {
  return blocks_.erase(token) != 0;
}

void StateBlockStore::RecordViewport(const D3D9Viewport& vp) {
  if (!recording_) return;
  pending_.mask |= dirty_bits::kViewport;
  pending_.snapshot.viewport = vp;
}

void StateBlockStore::RecordBlend(const BlendState& blend) {
  if (!recording_) return;
  pending_.mask |= dirty_bits::kBlend;
  pending_.snapshot.blend = blend;
}

void StateBlockStore::RecordDepthStencil(const DepthStencilState& ds) {
  if (!recording_) return;
  pending_.mask |= dirty_bits::kDepthStencil;
  pending_.snapshot.depth_stencil = ds;
}

void StateBlockStore::RecordRaster(const RasterState& rs) {
  if (!recording_) return;
  pending_.mask |= dirty_bits::kRaster;
  pending_.snapshot.raster = rs;
}

void StateBlockStore::RecordVertexDecl(uint32_t decl_guest) {
  if (!recording_) return;
  pending_.mask |= dirty_bits::kVertexDecl;
  pending_.snapshot.vertex_decl_guest = decl_guest;
}

}  // namespace mcla::d3d9_vk
