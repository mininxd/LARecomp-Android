#pragma once
// mc3dr-style pure C++ D3D9 / grcDevice HLE & dedicated render-thread batch engine.
// Modeled directly after mc3dr/src/d3d/{gpu_frame.h, d3d8.cpp, render_thread.cpp}:
//   - Intercepts MCLA's verified grcDevice / IDirect3DDevice9 machine-code calls directly.
//   - Tracks dirty state ranges (StateDirtyBits) to skip redundant constant/state uploads.
//   - Packs draws into decoupled 128-command batches executed on a dedicated render thread.
//   - Feeds BuildFrameExecutionPlan (DrawBatcher + FrameGraphCompiler) for pure Vulkan 1.1 replay.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_hooks.hpp"
#include "d3d9_state.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_executor.hpp"

namespace mcla::d3d9_vk {

// Dirty-range bitmask mirroring mc3dr/src/d3d/gpu_frame.h.
enum Mc3drDirtyBits : uint32_t {
  kMc3drDirtyNone = 0u,
  kMc3drDirtyState = 1u << 0,
  kMc3drDirtyVsc = 1u << 1,
  kMc3drDirtyPsc = 1u << 2,
  kMc3drDirtyViewport = 1u << 3,
  kMc3drDirtyRenderTarget = 1u << 4,
  kMc3drDirtyTextures = 1u << 5,
  kMc3drDirtyVertexDecl = 1u << 6,
  kMc3drDirtyAll = 0x7Fu,
};

enum class Mc3drCmdOp : uint8_t {
  kSetVertexDecl,
  kSetRenderTarget,
  kSetDepthStencil,
  kResetRenderTargets,
  kUploadConstants,
  kSetTexture,
  kSetViewport,
  kClear,
  kDraw,
  kDrawIndexed,
  kDrawImmediateQuad,
  kBeginTiling,
  kEndTiling,
  kPresent,
};

struct Mc3drCmd {
  Mc3drCmdOp op = Mc3drCmdOp::kDraw;
  uint32_t a = 0;
  uint32_t b = 0;
  uint32_t c = 0;
  uint32_t d = 0;
  float f0 = 0.0f;
  float f1 = 0.0f;
  uint32_t data_offset = 0;
  uint32_t data_size = 0;
  uint64_t hash = 0;
};

struct Mc3drBatch {
  uint64_t id = 0;
  uint32_t dirty_mask = 0;
  std::vector<Mc3drCmd> cmds;
  std::vector<uint8_t> bytes;
};

struct Mc3drHleStats {
  uint64_t batches_submitted = 0;
  uint64_t batches_executed = 0;
  uint64_t commands_executed = 0;
  uint64_t draws_recorded = 0;
  uint64_t total_vertices = 0;
  uint64_t total_triangles = 0;
  uint64_t draws_merged = 0;
  uint64_t passes_elided = 0;
  uint64_t dirty_skips = 0;
  uint64_t constant_uploads = 0;
  uint64_t rt_switches = 0;
  uint64_t ds_switches = 0;
  uint64_t vdecl_switches = 0;
  uint64_t tex_binds = 0;
  uint64_t clear_calls = 0;
  uint64_t tiling_regions = 0;
  uint64_t frames_presented = 0;
  uint64_t completed_batch_id = 0;
};

class Mc3drGrcDeviceHle {
 public:
  static constexpr uint32_t kBatchCommands = 128u;

  Mc3drGrcDeviceHle();
  ~Mc3drGrcDeviceHle();

  Mc3drGrcDeviceHle(const Mc3drGrcDeviceHle&) = delete;
  Mc3drGrcDeviceHle& operator=(const Mc3drGrcDeviceHle&) = delete;

  void StartRenderThread();
  void StopRenderThread();
  void FlushAndWait();
  void WaitBatch(uint64_t batch_id);

  // Verified MCLA grcDevice / IDirect3DDevice9 HLE entry points:
  void OnSetVertexDecl(const GuestMemoryView& mem, uint32_t grc_decl_va);        // 0x82178430
  void OnSetRenderTarget(uint32_t index, uint32_t surf_va,
                         uint32_t width = 1280, uint32_t height = 720,
                         uint32_t format = 0);                                   // 0x82178330
  void OnSetDepthStencil(uint32_t surf_va, uint32_t width = 1280,
                         uint32_t height = 720, uint32_t format = 1);            // 0x82177E48
  void OnResetRenderTargets();                                                   // 0x82179AE0
  void OnUploadGlobalConstants(const GuestMemoryView& mem, uint32_t block_va,
                               bool mirror_to_ps);                               // 0x8217BDE8
  void OnClear(uint32_t flags, uint32_t color, int32_t x, int32_t y,
               uint32_t w, uint32_t h, float z, uint32_t stencil);               // 0x82178C40
  void OnSetTexture(uint32_t slot, uint32_t grc_tex_va);                         // 0x82189CE0
  void OnDrawPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                       uint32_t start_vtx, uint32_t prim_count);                 // 0x821795F8
  void OnDrawIndexedPrimitive(const GuestMemoryView& mem, uint32_t grc_prim,
                              uint32_t start_idx, uint32_t prim_count);          // 0x82179588
  void OnBeginVerticesQuad(uint32_t prim, uint32_t vert_count, uint32_t stride); // 0x8217A140
  void OnBeginTiling();                                                          // 0x82178950
  void OnEndTiling();                                                            // 0x82178990
  uint64_t OnPresent();

  Mc3drHleStats GetStats() const;
  const D3D9State& render_state() const { return rt_queue_.state(); }

 private:
  void PushCmd(const Mc3drCmd& cmd, const void* payload = nullptr, uint32_t payload_size = 0);
  void FlushBatchLocked(bool wait_for_slot);
  void RenderThreadMain();
  void ExecuteBatch(Mc3drBatch& batch);

  // Guest-side shadow state (eliminates duplicate Set* calls like mc3dr/d3d8.cpp).
  uint32_t dirty_mask_ = kMc3drDirtyAll;
  uint32_t cached_decl_va_ = 0;
  uint32_t cached_rt0_va_ = 0;
  uint32_t cached_ds_va_ = 0;
  uint32_t cached_tex_[16]{};
  Mc3drBatch pending_{};
  uint64_t next_batch_id_ = 1;

  // Render thread queue & completion tracking.
  mutable std::mutex mu_;
  std::condition_variable cv_work_;
  std::condition_variable cv_done_;
  std::deque<Mc3drBatch> queue_;
  bool running_ = false;
  bool stop_requested_ = false;
  std::thread worker_;
  uint64_t completed_batch_id_ = 0;

  // Render-thread owned command queue & stats.
  D3D9CmdQueue rt_queue_{};
  VertexDeclCache rt_vdecl_cache_{};
  std::atomic<uint64_t> batches_submitted_{0};
  std::atomic<uint64_t> batches_executed_{0};
  std::atomic<uint64_t> commands_executed_{0};
  std::atomic<uint64_t> draws_recorded_{0};
  std::atomic<uint64_t> total_vertices_{0};
  std::atomic<uint64_t> total_triangles_{0};
  std::atomic<uint64_t> draws_merged_{0};
  std::atomic<uint64_t> passes_elided_{0};
  std::atomic<uint64_t> dirty_skips_{0};
  std::atomic<uint64_t> constant_uploads_{0};
  std::atomic<uint64_t> rt_switches_{0};
  std::atomic<uint64_t> ds_switches_{0};
  std::atomic<uint64_t> vdecl_switches_{0};
  std::atomic<uint64_t> tex_binds_{0};
  std::atomic<uint64_t> clear_calls_{0};
  std::atomic<uint64_t> tiling_regions_{0};
  std::atomic<uint64_t> frames_presented_{0};
};

}  // namespace mcla::d3d9_vk
