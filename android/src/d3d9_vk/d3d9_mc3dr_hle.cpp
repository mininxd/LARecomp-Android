#include "d3d9_mc3dr_hle.hpp"

#include <cstring>

#include "d3d9_debug_metrics.hpp"
#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

namespace {

D3D9PrimitiveType ResolveMc3drPrimType(uint32_t raw_prim) {
  switch (raw_prim) {
    case 1u:
      return D3D9PrimitiveType::kPointList;
    case 2u:
      return D3D9PrimitiveType::kLineList;
    case 3u:
      return D3D9PrimitiveType::kLineStrip;
    case 4u:
      return D3D9PrimitiveType::kTriangleList;
    case 5u:
      return D3D9PrimitiveType::kTriangleFan;
    case 6u:
      return D3D9PrimitiveType::kTriangleStrip;
    case 8u:
      return D3D9PrimitiveType::kRectangleList;
    case 13u:
      return D3D9PrimitiveType::kQuadList;
    case 14u:
      return D3D9PrimitiveType::kQuadStrip;
    default:
      return D3D9PrimitiveType::kTriangleList;
  }
}

uint64_t ComputeTriangleEstimate(D3D9PrimitiveType prim, uint32_t prim_count) {
  switch (prim) {
    case D3D9PrimitiveType::kTriangleList:
    case D3D9PrimitiveType::kTriangleStrip:
    case D3D9PrimitiveType::kTriangleFan:
    case D3D9PrimitiveType::kRectangleList:
      return prim_count;
    case D3D9PrimitiveType::kQuadList:
    case D3D9PrimitiveType::kQuadStrip:
      return static_cast<uint64_t>(prim_count) * 2u;
    default:
      return 0u;
  }
}

}  // namespace

Mc3drGrcDeviceHle::Mc3drGrcDeviceHle() {
  pending_.cmds.reserve(kBatchCommands);
}

Mc3drGrcDeviceHle::~Mc3drGrcDeviceHle() {
  StopRenderThread();
}

void Mc3drGrcDeviceHle::StartRenderThread() {
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) return;
  stop_requested_ = false;
  running_ = true;
  worker_ = std::thread(&Mc3drGrcDeviceHle::RenderThreadMain, this);
}

void Mc3drGrcDeviceHle::StopRenderThread() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!running_) return;
    if (!pending_.cmds.empty()) {
      FlushBatchLocked(false);
    }
    stop_requested_ = true;
  }
  cv_work_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
  std::lock_guard<std::mutex> lock(mu_);
  running_ = false;
}

void Mc3drGrcDeviceHle::FlushBatchLocked(bool wait_for_slot) {
  (void)wait_for_slot;
  if (pending_.cmds.empty()) return;
  pending_.id = next_batch_id_++;
  pending_.dirty_mask = dirty_mask_;
  dirty_mask_ = kMc3drDirtyNone;
  queue_.push_back(std::move(pending_));
  pending_ = Mc3drBatch{};
  pending_.cmds.reserve(kBatchCommands);
  batches_submitted_.fetch_add(1u, std::memory_order_relaxed);
  cv_work_.notify_one();
}

void Mc3drGrcDeviceHle::FlushAndWait() {
  uint64_t target = 0;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!pending_.cmds.empty()) {
      FlushBatchLocked(false);
    }
    target = next_batch_id_ - 1u;
  }
  WaitBatch(target);
}

void Mc3drGrcDeviceHle::WaitBatch(uint64_t batch_id) {
  if (batch_id == 0u) return;
  std::unique_lock<std::mutex> lock(mu_);
  if (!running_) {
    // Synchronous drain when running headless/without a background thread.
    while (!queue_.empty()) {
      Mc3drBatch b = std::move(queue_.front());
      queue_.pop_front();
      lock.unlock();
      ExecuteBatch(b);
      lock.lock();
      completed_batch_id_ = b.id;
    }
    return;
  }
  cv_done_.wait(lock, [this, batch_id] { return completed_batch_id_ >= batch_id; });
}

void Mc3drGrcDeviceHle::PushCmd(const Mc3drCmd& cmd, const void* payload, uint32_t payload_size) {
  std::lock_guard<std::mutex> lock(mu_);
  Mc3drCmd c = cmd;
  if (payload && payload_size > 0u) {
    c.data_offset = static_cast<uint32_t>(pending_.bytes.size());
    c.data_size = payload_size;
    const auto* p = static_cast<const uint8_t*>(payload);
    pending_.bytes.insert(pending_.bytes.end(), p, p + payload_size);
  }
  pending_.cmds.push_back(c);
  if (pending_.cmds.size() >= kBatchCommands) {
    FlushBatchLocked(false);
  }
}

void Mc3drGrcDeviceHle::OnSetVertexDecl(const GuestMemoryView& /*mem*/, uint32_t grc_decl_va) {
  if (grc_decl_va != 0u && grc_decl_va == cached_decl_va_) {
    dirty_skips_.fetch_add(1u, std::memory_order_relaxed);
    return;
  }
  cached_decl_va_ = grc_decl_va;
  dirty_mask_ |= kMc3drDirtyVertexDecl;
  vdecl_switches_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordVdeclSwitch();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kSetVertexDecl;
  c.a = grc_decl_va;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnSetRenderTarget(uint32_t index, uint32_t surf_va,
                                          uint32_t width, uint32_t height, uint32_t format) {
  if (index == 0u && surf_va == cached_rt0_va_) {
    dirty_skips_.fetch_add(1u, std::memory_order_relaxed);
    return;
  }
  if (index == 0u) cached_rt0_va_ = surf_va;
  dirty_mask_ |= kMc3drDirtyRenderTarget;
  rt_switches_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordRtSwitch();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kSetRenderTarget;
  c.a = index;
  c.b = surf_va;
  c.c = width;
  c.d = height;
  c.hash = format;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnSetDepthStencil(uint32_t surf_va, uint32_t width,
                                          uint32_t height, uint32_t format) {
  if (surf_va == cached_ds_va_) {
    dirty_skips_.fetch_add(1u, std::memory_order_relaxed);
    return;
  }
  cached_ds_va_ = surf_va;
  dirty_mask_ |= kMc3drDirtyRenderTarget;
  ds_switches_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordDsSwitch();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kSetDepthStencil;
  c.a = surf_va;
  c.b = width;
  c.c = height;
  c.d = format;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnResetRenderTargets() {
  cached_rt0_va_ = 0u;
  cached_ds_va_ = 0u;
  dirty_mask_ |= kMc3drDirtyRenderTarget;
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kResetRenderTargets;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnUploadGlobalConstants(const GuestMemoryView& mem, uint32_t block_va,
                                                bool mirror_to_ps) {
  // Verified from sub_8217BDE8: copies 16 big-endian float4 vectors starting at block_va + 0x80.
  uint32_t off = 0u;
  if (!mem.Translate(block_va + 0x80u, 256u, off)) return;
  float host_consts[16 * 4]{};
  for (uint32_t i = 0; i < 64u; ++i) {
    const uint32_t bits = ReadBe32(mem.base, off + i * 4u);
    std::memcpy(&host_consts[i], &bits, sizeof(float));
  }
  dirty_mask_ |= kMc3drDirtyVsc | (mirror_to_ps ? kMc3drDirtyPsc : 0u);
  constant_uploads_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordConstUpload();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kUploadConstants;
  c.a = 0u;
  c.b = 16u;
  c.c = mirror_to_ps ? 1u : 0u;
  PushCmd(c, host_consts, sizeof(host_consts));
}

void Mc3drGrcDeviceHle::OnClear(uint32_t flags, uint32_t color, int32_t x, int32_t y,
                                uint32_t w, uint32_t h, float z, uint32_t stencil) {
  clear_calls_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordClear();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kClear;
  c.a = flags;
  c.b = color;
  c.c = (static_cast<uint32_t>(x) & 0xFFFFu) | ((static_cast<uint32_t>(y) & 0xFFFFu) << 16);
  c.d = (w & 0xFFFFu) | ((h & 0xFFFFu) << 16);
  c.f0 = z;
  c.f1 = static_cast<float>(stencil);
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnSetTexture(uint32_t slot, uint32_t grc_tex_va) {
  if (slot >= 16u) return;
  if (cached_tex_[slot] == grc_tex_va) {
    dirty_skips_.fetch_add(1u, std::memory_order_relaxed);
    return;
  }
  cached_tex_[slot] = grc_tex_va;
  dirty_mask_ |= kMc3drDirtyTextures;
  tex_binds_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordTexBind();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kSetTexture;
  c.a = slot;
  c.b = grc_tex_va;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnDrawPrimitive(const GuestMemoryView& /*mem*/, uint32_t grc_prim,
                                        uint32_t start_vtx, uint32_t prim_count) {
  const D3D9PrimitiveType pt = ResolveMc3drPrimType(grc_prim);
  const uint32_t vcnt = ComputePrimVertexCount(pt, prim_count);
  const uint64_t tcnt = ComputeTriangleEstimate(pt, prim_count);
  draws_recorded_.fetch_add(1u, std::memory_order_relaxed);
  total_vertices_.fetch_add(vcnt, std::memory_order_relaxed);
  total_triangles_.fetch_add(tcnt, std::memory_order_relaxed);
  DebugMetrics_RecordDraw(vcnt, tcnt);
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kDraw;
  c.a = static_cast<uint32_t>(pt);
  c.b = start_vtx;
  c.c = prim_count;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnDrawIndexedPrimitive(const GuestMemoryView& /*mem*/, uint32_t grc_prim,
                                               uint32_t start_idx, uint32_t prim_count) {
  const D3D9PrimitiveType pt = ResolveMc3drPrimType(grc_prim);
  const uint32_t icnt = ComputePrimVertexCount(pt, prim_count);
  const uint64_t tcnt = ComputeTriangleEstimate(pt, prim_count);
  draws_recorded_.fetch_add(1u, std::memory_order_relaxed);
  total_vertices_.fetch_add(icnt, std::memory_order_relaxed);
  total_triangles_.fetch_add(tcnt, std::memory_order_relaxed);
  DebugMetrics_RecordDraw(icnt, tcnt);
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kDrawIndexed;
  c.a = static_cast<uint32_t>(pt);
  c.b = start_idx;
  c.c = prim_count;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnBeginVerticesQuad(uint32_t prim, uint32_t vert_count, uint32_t stride) {
  draws_recorded_.fetch_add(1u, std::memory_order_relaxed);
  total_vertices_.fetch_add(vert_count, std::memory_order_relaxed);
  total_triangles_.fetch_add(vert_count / 3u, std::memory_order_relaxed);
  DebugMetrics_RecordDraw(vert_count, vert_count / 3u);
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kDrawImmediateQuad;
  c.a = prim;
  c.b = vert_count;
  c.c = stride;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnBeginTiling() {
  tiling_regions_.fetch_add(1u, std::memory_order_relaxed);
  DebugMetrics_RecordTiling();
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kBeginTiling;
  PushCmd(c);
}

void Mc3drGrcDeviceHle::OnEndTiling() {
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kEndTiling;
  PushCmd(c);
}

uint64_t Mc3drGrcDeviceHle::OnPresent() {
  Mc3drCmd c{};
  c.op = Mc3drCmdOp::kPresent;
  uint64_t id = 0;
  {
    std::lock_guard<std::mutex> lock(mu_);
    pending_.cmds.push_back(c);
    FlushBatchLocked(false);
    id = next_batch_id_ - 1u;
  }
  frames_presented_.fetch_add(1u, std::memory_order_relaxed);
  return id;
}

void Mc3drGrcDeviceHle::RenderThreadMain() {
  while (true) {
    Mc3drBatch batch;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_work_.wait(lock, [this] { return !queue_.empty() || stop_requested_; });
      if (queue_.empty() && stop_requested_) break;
      batch = std::move(queue_.front());
      queue_.pop_front();
    }
    ExecuteBatch(batch);
    {
      std::lock_guard<std::mutex> lock(mu_);
      completed_batch_id_ = batch.id;
    }
    cv_done_.notify_all();
  }
}

void Mc3drGrcDeviceHle::ExecuteBatch(Mc3drBatch& batch) {
  for (const Mc3drCmd& c : batch.cmds) {
    commands_executed_.fetch_add(1u, std::memory_order_relaxed);
    switch (c.op) {
      case Mc3drCmdOp::kSetVertexDecl:
        rt_queue_.SetVertexDecl(c.a);
        break;
      case Mc3drCmdOp::kSetRenderTarget:
        if (c.a < kMaxColorTargets) {
          RenderTargetDesc rt{};
          rt.guest_addr = c.b;
          rt.width = c.c;
          rt.height = c.d;
          rt.format = static_cast<uint32_t>(c.hash);
          rt_queue_.state().color_targets[c.a] = rt;
          if (c.a == 0u) {
            rt_queue_.SetRenderTargets(rt, rt_queue_.state().depth_target);
          }
        }
        break;
      case Mc3drCmdOp::kSetDepthStencil: {
        RenderTargetDesc ds{};
        ds.guest_addr = c.a;
        ds.width = c.b;
        ds.height = c.c;
        ds.format = c.d;
        rt_queue_.SetRenderTargets(rt_queue_.state().color_targets[0], ds);
        break;
      }
      case Mc3drCmdOp::kResetRenderTargets:
        rt_queue_.SetRenderTargets(RenderTargetDesc{}, RenderTargetDesc{});
        break;
      case Mc3drCmdOp::kUploadConstants:
        if (c.data_size == 16u * 16u && c.data_offset + c.data_size <= batch.bytes.size()) {
          std::memcpy(rt_queue_.state().vs_constants.data(), batch.bytes.data() + c.data_offset,
                      c.data_size);
          if (c.c != 0u) {
            std::memcpy(rt_queue_.state().ps_constants.data(), batch.bytes.data() + c.data_offset,
                        c.data_size);
          }
          rt_queue_.state().dirty |= dirty_bits::kConstants;
        }
        break;
      case Mc3drCmdOp::kSetTexture:
        if (c.a < kMaxTextureSlots) {
          rt_queue_.state().textures[c.a] = c.b;
          rt_queue_.state().dirty |= dirty_bits::kTextures;
        }
        break;
      case Mc3drCmdOp::kClear: {
        ClearParams cp{};
        cp.flags = c.a;
        cp.rgba[0] = static_cast<float>((c.b >> 16) & 0xFFu) / 255.0f;
        cp.rgba[1] = static_cast<float>((c.b >> 8) & 0xFFu) / 255.0f;
        cp.rgba[2] = static_cast<float>(c.b & 0xFFu) / 255.0f;
        cp.rgba[3] = static_cast<float>((c.b >> 24) & 0xFFu) / 255.0f;
        cp.depth = c.f0;
        cp.stencil = static_cast<uint32_t>(c.f1);
        cp.rect.x = static_cast<int16_t>(c.c & 0xFFFFu);
        cp.rect.y = static_cast<int16_t>((c.c >> 16) & 0xFFFFu);
        cp.rect.width = c.d & 0xFFFFu;
        cp.rect.height = (c.d >> 16) & 0xFFFFu;
        rt_queue_.Clear(cp);
        break;
      }
      case Mc3drCmdOp::kDraw: {
        const D3D9PrimitiveType pt = ResolveMc3drPrimType(c.a);
        rt_queue_.DrawPrimitive(pt, c.b, ComputePrimVertexCount(pt, c.c));
        break;
      }
      case Mc3drCmdOp::kDrawIndexed: {
        const D3D9PrimitiveType pt = ResolveMc3drPrimType(c.a);
        rt_queue_.DrawIndexedPrimitive(pt, 0, c.b, ComputePrimVertexCount(pt, c.c));
        break;
      }
      case Mc3drCmdOp::kDrawImmediateQuad:
        rt_queue_.DrawPrimitive(D3D9PrimitiveType::kTriangleList, 0u, c.b);
        break;
      case Mc3drCmdOp::kBeginTiling:
        break;
      case Mc3drCmdOp::kEndTiling:
        rt_queue_.FlushOpenPass();
        break;
      case Mc3drCmdOp::kPresent: {
        rt_queue_.Present();
        const FrameExecutionPlan plan = BuildFrameExecutionPlan(rt_queue_);
        draws_merged_.fetch_add(plan.batch_stats.merged_draws, std::memory_order_relaxed);
        passes_elided_.fetch_add(plan.fg_stats.elided_passes, std::memory_order_relaxed);
        DebugMetrics_RecordBatch(plan.batch_stats.merged_draws, plan.fg_stats.elided_passes, 0u);
        rt_queue_.Reset();
        break;
      }
      default:
        break;
    }
  }
  batches_executed_.fetch_add(1u, std::memory_order_relaxed);
}

Mc3drHleStats Mc3drGrcDeviceHle::GetStats() const {
  Mc3drHleStats s{};
  s.batches_submitted = batches_submitted_.load(std::memory_order_relaxed);
  s.batches_executed = batches_executed_.load(std::memory_order_relaxed);
  s.commands_executed = commands_executed_.load(std::memory_order_relaxed);
  s.draws_recorded = draws_recorded_.load(std::memory_order_relaxed);
  s.total_vertices = total_vertices_.load(std::memory_order_relaxed);
  s.total_triangles = total_triangles_.load(std::memory_order_relaxed);
  s.draws_merged = draws_merged_.load(std::memory_order_relaxed);
  s.passes_elided = passes_elided_.load(std::memory_order_relaxed);
  s.dirty_skips = dirty_skips_.load(std::memory_order_relaxed);
  s.constant_uploads = constant_uploads_.load(std::memory_order_relaxed);
  s.rt_switches = rt_switches_.load(std::memory_order_relaxed);
  s.ds_switches = ds_switches_.load(std::memory_order_relaxed);
  s.vdecl_switches = vdecl_switches_.load(std::memory_order_relaxed);
  s.tex_binds = tex_binds_.load(std::memory_order_relaxed);
  s.clear_calls = clear_calls_.load(std::memory_order_relaxed);
  s.tiling_regions = tiling_regions_.load(std::memory_order_relaxed);
  s.frames_presented = frames_presented_.load(std::memory_order_relaxed);
  std::lock_guard<std::mutex> lock(mu_);
  s.completed_batch_id = completed_batch_id_;
  return s;
}

}  // namespace mcla::d3d9_vk
