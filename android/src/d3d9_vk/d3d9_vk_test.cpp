#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <unordered_set>
#include <vector>

#include "d3d9_bcn_decode.hpp"
#include "d3d9_buffer_cache.hpp"
#include "d3d9_cmd_queue.hpp"
#include "d3d9_constant_table.hpp"
#include "d3d9_descriptors.hpp"
#include "d3d9_device_state_decoder.hpp"
#include "d3d9_draw_batcher.hpp"
#include "d3d9_edram_alias.hpp"
#include "d3d9_frame_graph.hpp"
#include "d3d9_guest_adapter.hpp"
#include "d3d9_hooks.hpp"
#include "d3d9_image_pool.hpp"
#include "d3d9_intercept_table.hpp"
#include "d3d9_live_hooks.hpp"
#include "d3d9_log_detector.hpp"
#include "d3d9_mip_cube.hpp"
#include "d3d9_pipeline_persist.hpp"
#include "d3d9_presenter.hpp"
#include "d3d9_prim_expand.hpp"
#include "d3d9_runtime_bridge.hpp"
#include "d3d9_shader_cache.hpp"
#include "d3d9_shader_container.hpp"
#include "d3d9_state.hpp"
#include "d3d9_texture.hpp"
#include "d3d9_types.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_backend.hpp"
#include "d3d9_vk_dispatch.hpp"
#include "d3d9_vk_executor.hpp"
#include "d3d9_vk_resources.hpp"
#include "d3d9_debug_metrics.hpp"
#include "d3d9_mc3dr_hle.hpp"
#include "d3d9_rexglue_bridge.hpp"
#include "d3d9_shader_telemetry.hpp"
#include "d3d9_spirv_codec.hpp"
#include "d3d9_tbdr_opt.hpp"
#include "d3d9_vk_shader_pipeline.hpp"
#include "d3d9_xenos_spirv.hpp"

using namespace mcla::d3d9_vk;

static void write_be16(std::vector<uint8_t>& mem, uint32_t offset, uint16_t value) {
  mem[offset + 0] = static_cast<uint8_t>(value >> 8);
  mem[offset + 1] = static_cast<uint8_t>(value);
}

static void write_be32(std::vector<uint8_t>& mem, uint32_t offset, uint32_t value) {
  mem[offset + 0] = static_cast<uint8_t>(value >> 24);
  mem[offset + 1] = static_cast<uint8_t>(value >> 16);
  mem[offset + 2] = static_cast<uint8_t>(value >> 8);
  mem[offset + 3] = static_cast<uint8_t>(value);
}

static void write_be_f32(std::vector<uint8_t>& mem, uint32_t offset, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  write_be32(mem, offset, bits);
}

int main() {
  // 1. Verify big-endian D3D9 viewport decoding matching 0x82415d78 / 0x82416540 offsets.
  std::vector<uint8_t> guest_mem(0x4000, 0);
  const uint32_t dev = 0x100;
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x00, 10.0f);
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x04, 20.0f);
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x08, 1280.0f);
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x0C, 720.0f);
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x10, 0.0f);
  write_be_f32(guest_mem, dev + device_offsets::kViewport + 0x14, 1.0f);
  const D3D9Viewport vp = DecodeViewportBe(guest_mem.data(), dev);
  assert(vp.x == 10.0f && vp.y == 20.0f && vp.width == 1280.0f && vp.height == 720.0f);

  // 2. Verify quad-list / triangle-fan expansion math.
  assert(ExpandedTriangleListVertexCount(D3D9PrimitiveType::kQuadList, 8) == 12);
  assert(ExpandedTriangleListVertexCount(D3D9PrimitiveType::kTriangleFan, 5) == 9);
  assert(ExpandedTriangleListVertexCount(D3D9PrimitiveType::kTriangleList, 9) == 9);
  assert(ComputePrimVertexCount(D3D9PrimitiveType::kTriangleList, 100) == 300);
  assert(ComputePrimVertexCount(D3D9PrimitiveType::kQuadList, 4) == 16);

  // 3. Verify StateBlock HLE Begin / End / Apply.
  StateBlockStore blocks;
  assert(blocks.Begin());
  blocks.RecordViewport(vp);
  BlendState b{};
  b.enable = true;
  blocks.RecordBlend(b);
  const uint32_t tok = blocks.End();
  assert(tok != 0);
  D3D9State s{};
  assert(blocks.Apply(tok, s));
  assert(s.viewport == vp && s.blend.enable);
  assert(blocks.Delete(tok));

  // 4. Verify Xbox 360 big-endian D3DVERTEXELEMENT9 decoder + VertexDeclCache.
  std::vector<uint8_t> vdecl_mem(128, 0);
  constexpr uint32_t kDeclOff = 12;  // non-zero guest address
  // Element 0: stream=0, offset=0, FLOAT3, usage=POSITION(0), idx=0
  write_be16(vdecl_mem, kDeclOff + 0, 0);
  write_be16(vdecl_mem, kDeclOff + 2, 0);
  write_be32(vdecl_mem, kDeclOff + 4, 0x002A23B9u);  // kX360DeclFloat3
  vdecl_mem[kDeclOff + 9] = static_cast<uint8_t>(DeclUsage::kPosition);
  // Element 1: stream=0, offset=12, D3DCOLOR, usage=COLOR(10), idx=0
  write_be16(vdecl_mem, kDeclOff + 12, 0);
  write_be16(vdecl_mem, kDeclOff + 14, 12);
  write_be32(vdecl_mem, kDeclOff + 16, 0x00182886u);  // kX360DeclD3DColor
  vdecl_mem[kDeclOff + 21] = static_cast<uint8_t>(DeclUsage::kColor);
  // Element 2: stream=1, offset=0, FLOAT16_2, usage=TEXCOORD(5), idx=0
  write_be16(vdecl_mem, kDeclOff + 24, 1);
  write_be16(vdecl_mem, kDeclOff + 26, 0);
  write_be32(vdecl_mem, kDeclOff + 28, 0x002C239Fu);  // kX360DeclFloat16_2
  vdecl_mem[kDeclOff + 33] = static_cast<uint8_t>(DeclUsage::kTexCoord);
  // Terminator: stream=0xFF
  write_be16(vdecl_mem, kDeclOff + 36, 0x00FFu);

  VertexDeclCache vdecl_cache;
  const DecodedVertexDecl* decl =
      vdecl_cache.GetOrDecode(vdecl_mem.data(), static_cast<uint32_t>(vdecl_mem.size()), kDeclOff);
  assert(decl != nullptr && decl->valid());
  assert(decl->elements.size() == 3);
  assert(decl->used_streams.size() == 2);
  assert(decl->elements[0].format == VertexFormat::kR32G32B32Sfloat);
  assert(decl->elements[0].byte_size == 12 && decl->elements[0].needs_be_swap32);
  assert(decl->elements[1].format == VertexFormat::kB8G8R8A8Unorm);
  assert(decl->elements[2].format == VertexFormat::kR16G16Sfloat);
  assert(decl->MinStreamStride(0) == 16);
  assert(decl->MinStreamStride(1) == 4);

  std::array<VertexStreamBinding, 16> streams{};
  streams[0] = {0x05000000u, 0, 32};  // Live stride overrides min stride
  const VertexInputLayoutDesc vil = BuildVertexInputLayout(*decl, streams);
  assert(vil.bindings.size() == 2 && vil.attributes.size() == 3);
  assert(vil.bindings[0].stride == 32 && vil.bindings[1].stride == 4);
  assert(vdecl_cache.size() == 1);

  // 5. Verify Xenos GPUTEXTURE_FETCH_CONSTANT decoder, endian swap, and universal format fallback.
  std::array<uint32_t, 6> tex_dwords{};
  tex_dwords[0] = (1u << 31) | (8u << 22) | (2u << 10) | (2u << 13);  // tiled, pitch=256, clamp edge
  tex_dwords[1] = 0x08000000u | (2u << 6) | static_cast<uint32_t>(XenosTextureFormat::kDXT1);
  tex_dwords[2] = (511u) | (511u << 13);  // 512x512 2D
  tex_dwords[3] = (1u << 19) | (1u << 21) | (1u << 23) | 0x688u;
  tex_dwords[4] = (0u << 2) | (9u << 6);  // 0..9 mips
  tex_dwords[5] = 0x08100000u | (1u << 9) | 1u;  // 2D, packed mips
  const TextureFetchDesc tex = DecodeTextureFetch(tex_dwords);
  assert(tex.base_addr == 0x08000000u);
  assert(tex.width == 512 && tex.height == 512 && tex.depth == 1);
  assert(tex.pitch == 256 && tex.tiled && tex.packed_mips);
  assert(tex.format == XenosTextureFormat::kDXT1);
  assert(tex.endian == XenosEndian::k8in32);
  assert(tex.max_mip == 9);
  assert(ChooseUniversalVkFormat(XenosTextureFormat::kDXT1, true) == 133u);   // BC1_RGBA
  assert(ChooseUniversalVkFormat(XenosTextureFormat::kDXT1, false) == 37u);   // RGBA8 fallback

  uint8_t swap_buf[4] = {0x11, 0x22, 0x33, 0x44};
  ApplyXenosEndianSwap(swap_buf, 4, XenosEndian::k8in32);
  assert(swap_buf[0] == 0x44 && swap_buf[3] == 0x11);
  ApplyXenosEndianSwap(swap_buf, 4, XenosEndian::k16in32);
  assert(swap_buf[0] == 0x22 && swap_buf[1] == 0x11 && swap_buf[2] == 0x44 && swap_buf[3] == 0x33);

  // Verify Tiled2DBlockOffset maps every texel inside a 32x32 macro-tile uniquely.
  std::unordered_set<uint32_t> seen_offsets;
  for (uint32_t by = 0; by < 32; ++by) {
    for (uint32_t bx = 0; bx < 32; ++bx) {
      const uint32_t off = Tiled2DBlockOffset(bx, by, 32, 4);
      assert(seen_offsets.insert(off).second && "duplicate offset in 32x32 tile!");
    }
  }
  assert(seen_offsets.size() == 1024);

  // 6. Verify LinearRingAllocator alignment, frame-slot isolation, and OOM guard.
  LinearRingAllocator ring(1024 * 3, 3);
  ring.BeginFrame(0);
  auto a0 = ring.Allocate(100, 16);
  auto a1 = ring.Allocate(200, 256);
  assert(a0.valid && a0.offset == 0);
  assert(a1.valid && a1.offset == 256);
  auto oom = ring.Allocate(2048, 16);
  assert(!oom.valid);
  ring.BeginFrame(1);
  auto b0 = ring.Allocate(64, 16);
  assert(b0.valid && b0.offset == 1024);

  // 7. Verify RenderPassKey hashing & RT/depth format mapping.
  RenderPassKey rk1{MapRenderTargetVkFormat(3), MapDepthTargetVkFormat(1), 1, true, true};
  RenderPassKey rk2{MapRenderTargetVkFormat(3), MapDepthTargetVkFormat(1), 1, false, true};
  assert(rk1.color0_vk_format == 97 && rk1.depth_vk_format == 129);
  assert(rk1.Hash() != rk2.Hash());

  // 8. Verify direct D3D9CmdQueue coalescing, vertex/index bind dedup, culling, and RT tracker.
  D3D9CmdQueue q;
  RenderTargetDesc color0{0x06ACD000u, 1280, 720, 3, 1};
  RenderTargetDesc depth{0x078B0000u, 1280, 720, 1, 1};
  q.SetRenderTargets(color0, depth);
  assert(q.rt_tracker().IsKnownRenderTarget(0x06ACD000u));
  assert(q.rt_tracker().IsKnownRenderTarget(0x078B0000u));

  // Full-RT clear opens pass with load_op_dont_care=true.
  ClearParams cp{};
  cp.flags = 3;
  cp.rect = {0, 0, 1280, 720};
  q.Clear(cp);

  q.SetViewport({0, 0, 1280, 720, 0, 1});
  q.SetScissor({0, 0, 1280, 720});
  q.SetShaders(0x1111ULL, 0x2222ULL);
  q.SetVertexDecl(0x82901000u);
  q.BindVertexStream(0, 0x05000000u, 0, 32);
  q.BindIndexBuffer(0x04000000u, 2);

  // 3 consecutive indexed draws sharing pipeline/RT/VB/IB -> 1 pass, 1 VB bind, 1 IB bind!
  q.DrawIndexedPrimitive(D3D9PrimitiveType::kTriangleList, 0, 0, 300);
  q.DrawIndexedPrimitive(D3D9PrimitiveType::kTriangleList, 0, 300, 300);
  q.DrawIndexedPrimitive(D3D9PrimitiveType::kQuadList, 0, 600, 4);

  // Dual-face culled draw must be skipped entirely.
  RasterState dual{};
  dual.cull_front = true;
  dual.cull_back = true;
  q.SetRaster(dual);
  q.DrawPrimitive(D3D9PrimitiveType::kTriangleList, 0, 100);

  q.Resolve(0x06ACD000u);
  q.Present();

#ifndef D3D9_VK_HAS_VULKAN
  VkBackend backend;
  const ReplaySummary sum = backend.ReplayDryRun(q);
  assert(sum.render_passes == 1);
  assert(sum.dont_care_passes == 1);
  assert(sum.clears == 1);
  assert(sum.pipelines_bound == 2);       // kTriangleList + kQuadList
  assert(sum.vertex_buffers_bound == 1);  // deduplicated across all 3 draws
  assert(sum.index_buffers_bound == 1);   // deduplicated across all 3 draws
  assert(sum.draws == 3);                 // 4th dual-face culled draw skipped
  assert(sum.resolves == 1);
  assert(sum.presents == 1);
  assert(q.stats().coalesced_passes >= 3);
  assert(q.stats().skipped_state_cmds >= 4);
#endif

  // 9. Verify D3D9HookBridge matches default.xex remap/Z-flip/decl-cache semantics.
  D3D9CmdQueue hq;
  hq.SetRenderTargets(color0, depth);
  D3D9HookBridge bridge(hq, vdecl_cache);

  // Guest buffer spanning 0x827D4200..0x827D4400 for remap + flip flag tests.
  std::vector<uint8_t> hook_mem(0x400, 0);
  GuestMemoryView mv{hook_mem.data(), static_cast<uint32_t>(hook_mem.size()), 0x827D4200u};
  // Put a grcVertexDeclaration pointer at 0x827D4200 -> d3d_decl = 0x82902222.
  write_be32(hook_mem, 0x00, 0x82902222u);
  // Put grc_prim=1 -> xenos_prim=4 (kTriangleList) at 0x827D4310 + 4.
  write_be32(hook_mem, 0x110 + 4, static_cast<uint32_t>(D3D9PrimitiveType::kTriangleList));
  // Viewport at 0x827D4220: min_z=0.1, max_z=0.9 (no flip yet).
  write_be_f32(hook_mem, 0x20 + 0x00, 0.0f);
  write_be_f32(hook_mem, 0x20 + 0x04, 0.0f);
  write_be_f32(hook_mem, 0x20 + 0x08, 1280.0f);
  write_be_f32(hook_mem, 0x20 + 0x0C, 720.0f);
  write_be_f32(hook_mem, 0x20 + 0x10, 0.1f);
  write_be_f32(hook_mem, 0x20 + 0x14, 0.9f);

  bridge.OnGrcSetVertexDecl(mv, 0x827D4200u);
  bridge.OnGrcSetVertexDecl(mv, 0x827D4200u);  // duplicate -> skipped
  assert(bridge.stats().set_vertex_decl == 1);
  assert(bridge.stats().skipped_duplicate_decl == 1);
  assert(hq.state().vertex_decl_guest == 0x82902222u);

  bridge.OnD3DSetViewport(mv, 0x827D4220u);
  assert(std::fabs(hq.state().viewport.min_z - 0.1f) < 1e-6f);
  bridge.OnGrcDrawPrimitive(mv, 1, 0, 100);
  bridge.OnGrcDrawIndexedPrimitive(mv, 1, 0, 200);
  bridge.OnD3DEndSceneOrResolve(0x06ACD000u);
  assert(bridge.stats().draw_primitive == 1);
  assert(bridge.stats().draw_indexed_primitive == 1);
  assert(bridge.stats().end_scene_resolve == 1);
  assert(hq.stats().submitted_draws == 2);
  assert(hq.commands().back().type == CmdType::kResolve);

  // 10. Verify ConstantBankCache hashing, reuse, dirty detection & UBO alignment.
  assert(AlignUniformOffset(1, 256) == 256);
  assert(AlignUniformOffset(256, 256) == 256);
  assert(AlignUniformOffset(257, 64) == 320);
  ConstantBankCache bank_cache;
  D3D9State cstate{};
  uint64_t h1 = 0;
  uint64_t h2 = 0;
  assert(bank_cache.NeedsVsUpload(cstate.vs_constants, h1));
  bank_cache.RecordVsUploaded(h1, 0);
  assert(!bank_cache.NeedsVsUpload(cstate.vs_constants, h2));
  bank_cache.RecordVsReused();
  assert(h1 == h2 && bank_cache.vs_uploads == 1 && bank_cache.vs_reused == 1);
  cstate.vs_constants[0][0] = 1.5f;
  assert(bank_cache.NeedsVsUpload(cstate.vs_constants, h2));
  assert(h2 != h1);
  bank_cache.RecordVsUploaded(h2, 4096);
  assert(bank_cache.vs_uploads == 2);
  bank_cache.ResetFrame();
  assert(bank_cache.NeedsVsUpload(cstate.vs_constants, h2));

  // 11. Verify SPIR-V header validation & ShaderDiskCache persistence + tamper rejection.
  std::vector<uint32_t> fake_spv = {
      0x07230203u,  // SPIR-V magic
      0x00010300u,  // version 1.3
      0x000D0001u,  // generator magic
      16u,          // bound
      0u,           // schema
  };
  const SpirvHeaderInfo sh = ValidateSpirvBinary(fake_spv.data(), fake_spv.size());
  assert(sh.valid && sh.version_major == 1 && sh.version_minor == 3 && sh.word_count == 5);
  assert(!ValidateSpirvBinary(fake_spv.data(), 3).valid);
  std::vector<uint32_t> bad_magic = fake_spv;
  bad_magic[0] = 0xDEADBEEFu;
  assert(!ValidateSpirvBinary(bad_magic.data(), bad_magic.size()).valid);
  assert(!ValidateSpirvBytes(reinterpret_cast<const uint8_t*>(fake_spv.data()), 18).valid);

  ShaderDiskCache disk;
  const ShaderKey vs_key{0x1A1AE0FC829859ACULL, ShaderStage::kVertex};
  const ShaderKey ps_key{0x215AB3F9421F30B2ULL, ShaderStage::kPixel};
  assert(disk.Insert(vs_key, fake_spv));
  assert(disk.Insert(ps_key, fake_spv));
  assert(!disk.Insert(vs_key, bad_magic));
  std::vector<uint8_t> serialized;
  assert(disk.Serialize(serialized));

  ShaderDiskCache reloaded;
  assert(reloaded.Deserialize(serialized.data(), serialized.size()));
  assert(reloaded.size() == 2);
  assert(reloaded.Find(vs_key) != nullptr && reloaded.Find(ps_key) != nullptr);

  // Flip a byte in the payload -> checksum must reject corrupted blob.
  std::vector<uint8_t> corrupt = serialized;
  corrupt.back() ^= 0x5Au;
  assert(!reloaded.Deserialize(corrupt.data(), corrupt.size()));

  const std::string cache_path = "/tmp/mcla_d3d9_vk_test_cache.bin";
  assert(disk.SaveToFile(cache_path));
  ShaderDiskCache from_file;
  assert(from_file.LoadFromFile(cache_path));
  assert(from_file.size() == 2);
  std::remove(cache_path.c_str());

  // 12. Verify Xenos CF/ALU decoder & pure-C++ SPIR-V 1.3 emitter (VS + PS + textured PS).
  // Build a real Xenos shader: CF0 = kExec(addr=1, count=1, seq=0 [ALU]), CF1 = kExecEnd(addr=2, count=1, seq=1 [FETCH])
  std::vector<uint32_t> xenos_ps(9, 0);
  // CF0: addr=1, count=1, seq=0, opcode=kExec(1)
  const uint32_t cf0_w0 = 1u | (1u << 12);
  const uint32_t cf0_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExec) << 12);
  // CF1: addr=2, count=1, seq=1 (fetch slot 0), opcode=kExecEnd(2)
  const uint32_t cf1_w0 = 2u | (1u << 12) | (1u << 16);
  const uint32_t cf1_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  xenos_ps[0] = cf0_w0;
  xenos_ps[1] = cf0_w1 | ((cf1_w0 & 0xFFFFu) << 16);
  xenos_ps[2] = (cf1_w0 >> 16) | (cf1_w1 << 16);
  // ALU at dword offset 3: ADD r0.xyzw, r0, c0 (export to color 0)
  xenos_ps[3] = (0u) | (1u << 15) | (0xFu << 16) |
                (static_cast<uint32_t>(XenosAluScalarOp::kRetainPrev) << 26);
  xenos_ps[4] = 0u;  // identity swizzle, no neg
  xenos_ps[5] = (static_cast<uint32_t>(XenosAluVectorOp::kAdd) << 24) | (1u << 31);  // src0=temp r0, src1=const c0
  // FETCH at dword offset 6: texture fetch tf0 (opcode=1, constIndex=0 at bits [24:20])
  xenos_ps[6] = 1u | (0u << 20);

  XenosTranslateResult ps_tr{};
  assert(TranslateXenosToSpirv(xenos_ps.data(), xenos_ps.size(), ShaderStage::kPixel, ps_tr));
  assert(!ps_tr.used_fallback && ps_tr.alu_count == 1 && ps_tr.fetch_count == 1);
  assert((ps_tr.texture_slot_mask & 1u) != 0);
  assert(ValidateSpirvBinary(ps_tr.spirv.data(), ps_tr.spirv.size()).valid);

  // Also build a Vertex shader with kExecEnd(addr=1, count=1, ALU exporting ePos=62 via MAD r0, c0, c1).
  std::vector<uint32_t> xenos_vs(6, 0);
  xenos_vs[0] = 1u | (1u << 12);
  xenos_vs[1] = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  xenos_vs[2] = 0u;
  xenos_vs[3] = 62u | (1u << 15) | (0xFu << 16) |
                (static_cast<uint32_t>(XenosAluScalarOp::kRetainPrev) << 26);
  xenos_vs[4] = 0u;
  xenos_vs[5] = (static_cast<uint32_t>(XenosAluVectorOp::kMad) << 24) | (1u << 31) | 1u;  // MAD r0, c0, c1
  XenosTranslateResult vs_tr{};
  assert(TranslateXenosToSpirv(xenos_vs.data(), xenos_vs.size(), ShaderStage::kVertex, vs_tr));
  assert(!vs_tr.used_fallback && vs_tr.alu_count == 1);
  assert(ValidateSpirvBinary(vs_tr.spirv.data(), vs_tr.spirv.size()).valid);

  // Save emitted SPIR-V blobs for optional external spirv-val verification.
  // Also test complex PS containing DP2ADD, MAX4, DST, CNDGT, KILLGT, and tfetch2D!
  std::vector<uint32_t> xenos_ps_complex(3 + 6 * 3, 0);
  const uint32_t ccf0_w0 = 1u | (5u << 12);  // 5 ALU ops starting at 1
  const uint32_t ccf0_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExec) << 12);
  const uint32_t ccf1_w0 = 6u | (1u << 12) | (1u << 16);  // 1 fetch at 6
  const uint32_t ccf1_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  xenos_ps_complex[0] = ccf0_w0;
  xenos_ps_complex[1] = ccf0_w1 | ((ccf1_w0 & 0xFFFFu) << 16);
  xenos_ps_complex[2] = (ccf1_w0 >> 16) | (ccf1_w1 << 16);
  auto put_alu = [&](size_t idx, uint32_t vdst, bool exp, uint32_t vmask, XenosAluVectorOp vop,
                     XenosAluScalarOp sop, uint32_t smask) {
    const size_t base = (1 + idx) * 3;
    xenos_ps_complex[base + 0] = vdst | (exp ? (1u << 15) : 0u) | (vmask << 16) | (smask << 20) |
                                 (static_cast<uint32_t>(sop) << 26);
    xenos_ps_complex[base + 1] = 0u;
    xenos_ps_complex[base + 2] = (static_cast<uint32_t>(vop) << 24) | (1u << 31);
  };
  put_alu(0, 1, false, 0xFu, XenosAluVectorOp::kDp2Add, XenosAluScalarOp::kRetainPrev, 0);
  put_alu(1, 2, false, 0xFu, XenosAluVectorOp::kMax4, XenosAluScalarOp::kSeqs, 0xFu);
  put_alu(2, 3, false, 0xFu, XenosAluVectorOp::kDst, XenosAluScalarOp::kRetainPrev, 0);
  put_alu(3, 0, true, 0xFu, XenosAluVectorOp::kCndGt, XenosAluScalarOp::kRetainPrev, 0);
  put_alu(4, 0, false, 0xFu, XenosAluVectorOp::kKillGt, XenosAluScalarOp::kKillsGe, 0x1u);
  xenos_ps_complex[6 * 3] = 1u | (2u << 20);  // tfetch tf2 (constIndex at [24:20])
  XenosTranslateResult ps_cx{};
  assert(TranslateXenosToSpirv(xenos_ps_complex.data(), xenos_ps_complex.size(),
                               ShaderStage::kPixel, ps_cx));
  assert(!ps_cx.used_fallback && ps_cx.alu_count == 5 && (ps_cx.texture_slot_mask & (1u << 2)));
  assert(ValidateSpirvBinary(ps_cx.spirv.data(), ps_cx.spirv.size()).valid);

  {
    std::ofstream f("/tmp/mcla_test_vs.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(vs_tr.spirv.data()),
            static_cast<std::streamsize>(vs_tr.spirv.size() * 4));
  }
  {
    std::ofstream f("/tmp/mcla_test_ps.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(ps_tr.spirv.data()),
            static_cast<std::streamsize>(ps_tr.spirv.size() * 4));
  }
  {
    std::ofstream f("/tmp/mcla_test_ps_complex.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(ps_cx.spirv.data()),
            static_cast<std::streamsize>(ps_cx.spirv.size() * 4));
  }

  // Fallback shaders must also pass SPIR-V validation.
  const auto fb_vs = BuildFallbackSpirv(ShaderStage::kVertex, 1);
  const auto fb_ps = BuildFallbackSpirv(ShaderStage::kPixel, 1);
  assert(ValidateSpirvBinary(fb_vs.data(), fb_vs.size()).valid);
  assert(ValidateSpirvBinary(fb_ps.data(), fb_ps.size()).valid);

  // 13. Verify D3D9VulkanRuntime C-ABI shadow mode & shader registration.
  MclaD3D9Vk_SetMode(static_cast<uint32_t>(BridgeMode::kShadowCapture));
  auto& rt = GetRuntime();
  rt.BeginFrame(0);
  assert(rt.RegisterXenosShader(0x1A1AE0FC829859ACULL, ShaderStage::kVertex,
                                xenos_vs.data(), xenos_vs.size()));
  assert(rt.RegisterXenosShader(0x215AB3F9421F30B2ULL, ShaderStage::kPixel,
                                xenos_ps.data(), xenos_ps.size()));
  MclaD3D9Vk_SetVertexDecl(hook_mem.data(), static_cast<uint32_t>(hook_mem.size()),
                           0x827D4200u, 0x827D4200u);
  MclaD3D9Vk_DrawPrimitive(hook_mem.data(), static_cast<uint32_t>(hook_mem.size()),
                          0x827D4200u, 1, 0, 120);
  MclaD3D9Vk_DrawIndexedPrimitive(hook_mem.data(), static_cast<uint32_t>(hook_mem.size()),
                                 0x827D4200u, 1, 0, 240, 0);
  MclaD3D9Vk_EndSceneResolve(0x06ACD000u);
  MclaD3D9Vk_Present();
  const RuntimeStats rstats = rt.GetStats();
  assert(rstats.frames_presented == 1);
  assert(rstats.submitted_draws == 2);
  assert(rstats.shader_disk_entries == 2);
  assert(rstats.hook_draw_prim == 1 && rstats.hook_draw_indexed == 1);
  MclaD3D9Vk_SetMode(static_cast<uint32_t>(BridgeMode::kDisabled));

  // 14. Verify software BC1/BC2/BC3/BC5 -> RGBA8 decoder for GPUs without textureCompressionBC.
  // BC1: solid red (RGB565 = 0xF800) in both endpoints, all indices 0.
  const uint8_t bc1_blk[8] = {0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  std::vector<uint8_t> rgba(4 * 4 * 4, 0);
  DecodeBc1ToRgba8(bc1_blk, 4, 4, rgba.data());
  assert(rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 255);
  // BC2: alpha nibble 0x8 -> 0x88 (136).
  uint8_t bc2_blk[16]{};
  bc2_blk[0] = 0x88;
  bc2_blk[8] = 0x00;
  bc2_blk[9] = 0xF8;
  DecodeBc2ToRgba8(bc2_blk, 4, 4, rgba.data());
  assert(rgba[0] == 255 && rgba[3] == 136);
  // BC3: a0=200, a1=100, all indices 0 -> alpha=200.
  uint8_t bc3_blk[16]{};
  bc3_blk[0] = 200;
  bc3_blk[1] = 100;
  bc3_blk[8] = 0x1F;  // blue
  DecodeBc3ToRgba8(bc3_blk, 4, 4, rgba.data());
  assert(rgba[2] == 255 && rgba[3] == 200);
  // BC5: ch0=120, ch1=240 -> (120, 240, 255, 255).
  uint8_t bc5_blk[16]{};
  bc5_blk[0] = 120;
  bc5_blk[1] = 100;
  bc5_blk[8] = 240;
  bc5_blk[9] = 100;
  DecodeBc5ToRgba8(bc5_blk, 4, 4, rgba.data());
  assert(rgba[0] == 120 && rgba[1] == 240 && rgba[2] == 255 && rgba[3] == 255);

  // Verify PrepareTextureUploadBytes automatically falls back to RGBA8 when !has_bc_compression.
  TextureFetchDesc bc1_desc{};
  bc1_desc.format = XenosTextureFormat::kDXT1;
  bc1_desc.width = 4;
  bc1_desc.height = 4;
  std::vector<uint8_t> prepared;
  uint32_t chosen_fmt = 0;
  assert(PrepareTextureUploadBytes(bc1_blk, 4, 4, bc1_desc, false, prepared, chosen_fmt));
  assert(chosen_fmt == 37u && prepared.size() == 64u && prepared[0] == 255);

  // 15. Verify FrameGraphCompiler: transient depth STORE_OP_DONT_CARE & elided resolve.
  D3D9CmdQueue fgq;
  fgq.SetRenderTargets(color0, depth);
  fgq.Clear(cp);  // Full clear -> load_op_dont_care=true
  fgq.SetShaders(0xAAAULL, 0xBBBULL);
  fgq.DrawPrimitive(D3D9PrimitiveType::kTriangleList, 0, 30);
  fgq.Resolve(0x06ACD000u);  // Overwritten immediately by next full clear!
  fgq.Clear(cp);
  fgq.DrawPrimitive(D3D9PrimitiveType::kTriangleList, 0, 30);
  fgq.Present();
  FrameGraphCompiler fg;
  fg.Compile(fgq);
  const auto& fgs = fg.stats();
  assert(fgs.original_passes == 2 && fgs.active_passes == 2);
  assert(fgs.elided_resolves == 1);
  assert(fgs.transient_depth_passes == 2);
  assert(fgs.dont_care_load_passes == 2);

  // 16. Verify Xenos kCube + kMaxA + kKillsOne + kLoopStart/kLoopEnd -> SPIR-V 1.3.
  std::vector<uint32_t> xenos_cube(3 + 4 * 3, 0);
  xenos_cube[0] = 1u | (3u << 12);  // exec 3 ALU ops at 1
  xenos_cube[1] = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  auto put_cube_alu = [&](size_t idx, uint32_t vdst, bool exp, uint32_t vmask,
                          XenosAluVectorOp vop, XenosAluScalarOp sop, uint32_t smask) {
    const size_t base = (1 + idx) * 3;
    xenos_cube[base + 0] = vdst | (exp ? (1u << 15) : 0u) | (vmask << 16) | (smask << 20) |
                           (static_cast<uint32_t>(sop) << 26);
    xenos_cube[base + 1] = 0u;
    xenos_cube[base + 2] = (static_cast<uint32_t>(vop) << 24) | (1u << 31);
  };
  put_cube_alu(0, 1, false, 0xFu, XenosAluVectorOp::kCube, XenosAluScalarOp::kRetainPrev, 0);
  put_cube_alu(1, 0, true, 0xFu, XenosAluVectorOp::kMaxA, XenosAluScalarOp::kRetainPrev, 0);
  put_cube_alu(2, 0, false, 0x0u, XenosAluVectorOp::kAdd, XenosAluScalarOp::kKillsOne, 0x1u);
  XenosTranslateResult cube_tr{};
  assert(TranslateXenosToSpirv(xenos_cube.data(), xenos_cube.size(), ShaderStage::kPixel, cube_tr));
  assert(!cube_tr.used_fallback && cube_tr.alu_count == 3);
  assert(ValidateSpirvBinary(cube_tr.spirv.data(), cube_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_ps_cube.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(cube_tr.spirv.data()),
            static_cast<std::streamsize>(cube_tr.spirv.size() * 4));
  }

  // 17. Verify ShadowParityReport & driver_log-style telemetry formatter.
  const ShadowParityReport parity =
      CompareShadowVsReference(rstats, ReferenceFrameCounters{2, 1, 1});
  assert(parity.exact_draw_match && parity.resolve_delta == 0);
  const std::string tline = FormatTelemetryLine(rstats, fgs);
  assert(tline.find("[D3D9_VK]") == 0 && tline.find("elided_res=1") != std::string::npos);

  // 18. Verify primitive expansion (kQuadList, kTriangleFan, kRectangleList).
  std::vector<uint32_t> expanded;
  assert(ExpandNonIndexedToTriangleList(D3D9PrimitiveType::kQuadList, 4, 10, expanded) == 6);
  assert(expanded[0] == 10 && expanded[2] == 12 && expanded[5] == 13);
  assert(ExpandNonIndexedToTriangleList(D3D9PrimitiveType::kTriangleFan, 5, 0, expanded) == 9);
  const float rv0[4] = {0, 0, 0, 1}, rv1[4] = {10, 0, 0, 1}, rv2[4] = {0, 20, 0, 1};
  float rv3[4]{};
  ComputeRectListFourthVertex(rv0, rv1, rv2, rv3);
  assert(rv3[0] == 10.0f && rv3[1] == 20.0f && rv3[3] == 1.0f);

  // 19. Verify mipmap chain & 6-face cubemap layout plan.
  TextureFetchDesc cube_desc{};
  cube_desc.dimension = XenosDimension::kCube;
  cube_desc.format = XenosTextureFormat::kDXT1;
  cube_desc.width = 64;
  cube_desc.height = 64;
  cube_desc.min_mip = 0;
  cube_desc.max_mip = 6;
  cube_desc.packed_mips = true;
  const TextureLayoutPlan plan = BuildTextureLayoutPlan(cube_desc);
  assert(plan.layer_count == 6 && plan.mip_count == 7 && plan.mips[0].byte_size == 2048);
  assert(plan.packed_tail_level == 2 && plan.mips[2].in_packed_tail);
  assert(MapXenosDimToVkViewType(XenosDimension::kCube) == 3u);

  // 20. Verify NEON/portable byte-swap & BufferContentCache hit/miss dedup.
  const uint8_t ib_be[4] = {0x00, 0x05, 0x00, 0x0A};
  BufferContentCache bcache;
  const auto* e0 = bcache.GetOrTranslateIndexBuffer(0x04000000u, ib_be, 4, 2, 1);
  const auto* e1 = bcache.GetOrTranslateIndexBuffer(0x04000000u, ib_be, 4, 2, 2);
  assert(e0 && e1 && e0 == e1);
  assert(e0->translated_bytes[0] == 0x05 && e0->translated_bytes[1] == 0x00);
  assert(bcache.stats().misses == 1 && bcache.stats().hits == 1);

  // 21. Verify PipelineCacheIdentity MCLAPIP envelope & GPU/driver mismatch rejection.
  PipelineCacheIdentity id_a{0x13B5u, 0x9091u, 32u, {1, 2, 3, 4}};
  PipelineCacheIdentity id_b{0x5143u, 0x0640u, 10u, {9, 8, 7, 6}};
  const std::vector<uint8_t> raw_pipe = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
  std::vector<uint8_t> env, decoded_pipe;
  assert(EncodePipelineCacheEnvelope(id_a, raw_pipe, env));
  assert(DecodePipelineCacheEnvelope(env.data(), env.size(), id_a, decoded_pipe));
  assert(decoded_pipe == raw_pipe);
  assert(!DecodePipelineCacheEnvelope(env.data(), env.size(), id_b, decoded_pipe));

  // 22. Verify universal Android swap format & present mode selectors + intercept table.
  const uint32_t fmt_idx = ChooseUniversalSwapFormatIndex({{4, 0}, {37, 0}});
  assert(fmt_idx == 1);
  assert(ChooseUniversalPresentMode({2, 1}, true) == 1u);
  assert(ChooseUniversalPresentMode({2}, true) == 2u);
  size_t icount = 0;
  const InterceptEntry* itbl = GetInterceptTable(icount);
  assert(itbl != nullptr && icount == 20);
  assert(FindInterceptByAddr(0x821795F8u)->role == InterceptRole::kDrawPrimitive);
  assert(FindInterceptByAddr(0x82179588u)->role == InterceptRole::kDrawIndexedPrimitive);

  // 23. Verify structured OpLoopMerge loop emitted when Xenos CF contains kLoopStart.
  std::vector<uint32_t> xenos_loop(3 + 3, 0);
  // CF0 = kLoopStart(addr=1), CF1 = kExecEnd(addr=1, count=1, ALU)
  const uint32_t lcf0_w0 = 1u;
  const uint32_t lcf0_w1 = (static_cast<uint32_t>(XenosCfOpcode::kLoopStart) << 12);
  const uint32_t lcf1_w0 = 1u | (1u << 12);
  const uint32_t lcf1_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  xenos_loop[0] = lcf0_w0;
  xenos_loop[1] = lcf0_w1 | ((lcf1_w0 & 0xFFFFu) << 16);
  xenos_loop[2] = (lcf1_w0 >> 16) | (lcf1_w1 << 16);
  xenos_loop[3] = 0u | (1u << 15) | (0xFu << 16) |
                  (static_cast<uint32_t>(XenosAluScalarOp::kRetainPrev) << 26);
  xenos_loop[5] = (static_cast<uint32_t>(XenosAluVectorOp::kAdd) << 24) | (1u << 31);
  XenosTranslateResult loop_tr{};
  assert(TranslateXenosToSpirv(xenos_loop.data(), xenos_loop.size(), ShaderStage::kPixel, loop_tr));
  assert(!loop_tr.used_fallback && ValidateSpirvBinary(loop_tr.spirv.data(), loop_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_ps_loop.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(loop_tr.spirv.data()),
            static_cast<std::streamsize>(loop_tr.spirv.size() * 4));
  }

  // 24. Verify DrawBatcher collapses 1,000 contiguous 4-vertex UI quads into 1 draw!
  D3D9CmdQueue uiq;
  uiq.SetRenderTargets(color0, depth);
  uiq.SetShaders(0x88F617431F7D9C9BULL, 0x46BE7CEEBA3ECD76ULL);
  for (uint32_t i = 0; i < 1000; ++i) {
    uiq.DrawPrimitive(D3D9PrimitiveType::kQuadList, i * 6u, 4u);
  }
  uiq.Present();
  const FrameExecutionPlan ui_plan = BuildFrameExecutionPlan(uiq);
  assert(ui_plan.batch_stats.input_draws == 1000);
  assert(ui_plan.batch_stats.output_draws == 1);
  assert(ui_plan.batch_stats.merged_draws == 999);

  // 25. Verify DecodeGuestDevice reads exact verified IDirect3DDevice9 offsets.
  std::vector<uint8_t> dev_mem(0x4000, 0);
  const uint32_t dev_va = 0x82900000u;
  GuestMemoryView dev_mv{dev_mem.data(), static_cast<uint32_t>(dev_mem.size()), dev_va};
  write_be32(dev_mem, device_offsets::kVertexDeclaration, 0x82AA1111u);
  write_be32(dev_mem, hook_globals::kDevColorRT0, 0x82BB2222u);
  write_be32(dev_mem, hook_globals::kDevDefaultRT0, 0x82CC3333u);
  write_be_f32(dev_mem, device_offsets::kViewport + 0x08, 1280.0f);
  write_be_f32(dev_mem, device_offsets::kViewport + 0x0C, 720.0f);
  const DecodedDeviceSnapshot snap = DecodeGuestDevice(dev_mv, dev_va);
  assert(snap.valid && snap.vertex_decl_ptr == 0x82AA1111u);
  assert(snap.color_rt0_ptr == 0x82BB2222u && snap.default_rt0_ptr == 0x82CC3333u);
  assert(snap.viewport.width == 1280.0f && snap.viewport.height == 720.0f);
  D3D9State applied_state{};
  ApplyDeviceSnapshotToState(snap, applied_state);
  assert(applied_state.vertex_decl_guest == 0x82AA1111u &&
         (applied_state.dirty & dirty_bits::kVertexDecl) != 0);

  // 26. Verify EdramAliasTracker tile overlap invalidation & resolve address binding.
  EdramAliasTracker edram;
  const uint32_t hdr_tiles = EdramAliasTracker::ComputeTileCount(1280, 720, 3, 1);
  assert(hdr_tiles == 16 * 45 * 2);  // 1440 tiles for 1280x720 64bpp
  edram.RecordSurfaceWrite({0x0, hdr_tiles, 0, 1280, 720, 3, 1, 0, false}, 1);
  assert(edram.BindResolveDestination(0x0, 0x06ACD000u));
  assert(edram.FindByResolveAddr(0x06ACD000u) != nullptr);
  assert(edram.HasOverlap(0x100, 100));
  // Overlapping write into tile 0x400 invalidates the old surface.
  edram.RecordSurfaceWrite({0x400, 400, 0, 520, 512, 3, 1, 0, false}, 2);
  assert(edram.stats().alias_invalidations == 1);
  assert(edram.FindByResolveAddr(0x06ACD000u) == nullptr);

  // 27. Verify 7-texture MCLA uber-shader (tex=0x1B83: slots 0,1,7,8,9,11,12) -> SPIR-V 1.3.
  const uint32_t slots_1b83[] = {0, 1, 7, 8, 9, 11, 12};
  std::vector<uint32_t> uber(3 + 8 * 3, 0);
  // CF0 = kExec(addr=1, count=1, ALU), CF1 = kExecEnd(addr=2, count=6, all fetches)? Use 2 pairs:
  // Pair 0: CF0=kExec(addr=2, count=1, ALU), CF1=kExec(addr=3, count=4, 4 fetches seq=0x55)
  // Pair 1: CF2=kExecEnd(addr=7, count=3, 3 fetches seq=0x15)
  const uint32_t u0_w0 = 2u | (1u << 12);
  const uint32_t u0_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExec) << 12);
  const uint32_t u1_w0 = 3u | (4u << 12) | (0x55u << 16);
  const uint32_t u1_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExec) << 12);
  uber[0] = u0_w0;
  uber[1] = u0_w1 | ((u1_w0 & 0xFFFFu) << 16);
  uber[2] = (u1_w0 >> 16) | (u1_w1 << 16);
  const uint32_t u2_w0 = 7u | (3u << 12) | (0x15u << 16);
  const uint32_t u2_w1 = (static_cast<uint32_t>(XenosCfOpcode::kExecEnd) << 12);
  uber[3] = u2_w0;
  uber[4] = u2_w1;
  uber[5] = 0u;
  // ALU at dword 6 (slot 2): ADD eColor0, r0, c0
  uber[6] = 0u | (1u << 15) | (0xFu << 16) |
            (static_cast<uint32_t>(XenosAluScalarOp::kRetainPrev) << 26);
  uber[8] = (static_cast<uint32_t>(XenosAluVectorOp::kAdd) << 24) | (1u << 31);
  // 7 texture fetches at slots 3..9
  uber.resize(10 * 3, 0);
  for (int i = 0; i < 7; ++i) {
    uber[(3 + i) * 3] = 1u | (slots_1b83[i] << 20);  // constIndex at [24:20]
  }
  XenosTranslateResult uber_tr{};
  assert(TranslateXenosToSpirv(uber.data(), uber.size(), ShaderStage::kPixel, uber_tr));
  assert(!uber_tr.used_fallback && uber_tr.texture_slot_mask == 0x1B83u);
  assert(ValidateSpirvBinary(uber_tr.spirv.data(), uber_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_ps_1b83.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(uber_tr.spirv.data()),
            static_cast<std::streamsize>(uber_tr.spirv.size() * 4));
  }

  // 28. Verify live_hooks drop-in shadow harness defaults OFF and records telemetry when ON.
  assert(!live_hooks::IsShadowEnabled());
  live_hooks::SetShadowEnabled(true);
  assert(live_hooks::IsShadowEnabled());
  live_hooks::Hook_SetVertexDecl(hook_mem.data(), static_cast<uint32_t>(hook_mem.size()), 0x827D4200u);
  live_hooks::Hook_DrawPrimitive(hook_mem.data(), static_cast<uint32_t>(hook_mem.size()), 1, 0, 10);
  const std::string live_line = live_hooks::FinishFrameAndFormatTelemetry();
  assert(live_line.find("[D3D9_VK] mode=shadow") == 0);
  live_hooks::SetShadowEnabled(false);

  // 29. Verify Xbox 360 ShaderContainer (0x102A1100) parser & buffer scanner.
  std::vector<uint8_t> sc_buf(16 + 128, 0);  // 16B leading padding + 128B container
  constexpr uint32_t kSc = 16;
  write_be32(sc_buf, kSc + 0x00, 0x102A1101u);  // VS container
  write_be32(sc_buf, kSc + 0x04, 96u);          // virtualSize
  write_be32(sc_buf, kSc + 0x08, 32u);          // physicalSize (total=128)
  write_be32(sc_buf, kSc + 0x18, 36u);          // shaderOffset
  write_be32(sc_buf, kSc + 36 + 0x00, 0u);      // physicalOffset
  write_be32(sc_buf, kSc + 36 + 0x04, 24u);     // microcode bytes
  const auto hits = ScanBufferForShaderContainers(sc_buf.data(), sc_buf.size());
  assert(hits.size() == 1 && hits[0] == kSc);
  const ParsedShaderContainer parsed =
      ParseShaderContainerBe(sc_buf.data() + kSc, sc_buf.size() - kSc);
  assert(parsed.valid && parsed.stage == ShaderStage::kVertex);
  assert(parsed.total_size == 128 && parsed.microcode_offset == 96 && parsed.microcode_bytes == 24);

  // 30. Verify XenosRecomp flat-32 NEON vertex swap + ComputeSwappedTexcoordMask.
  const uint8_t flat_in[8] = {0x11, 0x22, 0x33, 0x44, 0xAA, 0xBB, 0xCC, 0xDD};
  uint8_t flat_out[8]{};
  TranslateVertexBufferFlat32(flat_in, flat_out, 8);
  assert(flat_out[0] == 0x44 && flat_out[3] == 0x11 && flat_out[4] == 0xDD && flat_out[7] == 0xAA);
  assert((ComputeSwappedTexcoordMask(*decl) & 1u) != 0u);  // decl elem 2 is FLOAT16_2 TEXCOORD0

  // 31. Verify IsSimpleControlFlow classifier (flat vs looped).
  assert(IsSimpleControlFlow(xenos_vs.data(), xenos_vs.size()));
  assert(!IsSimpleControlFlow(xenos_loop.data(), xenos_loop.size()));

  // 32. Verify XenosRecomp VS (g_SwappedTexcoords .yxwz + g_HalfPixelOffset).
  XenosTranslateOptions vs_opts{};
  vs_opts.emit_half_pixel_offset = true;
  vs_opts.swapped_texcoord_mask = 1u;
  XenosTranslateResult xr_vs{};
  assert(TranslateXenosToSpirvEx(xenos_vs.data(), xenos_vs.size(), ShaderStage::kVertex, vs_opts,
                                 xr_vs));
  assert(xr_vs.simple_control_flow &&
         (xr_vs.spec_constants_mask & (xenos_spec::kHalfPixelOffset | xenos_spec::kSwappedTexcoords)));
  assert(ValidateSpirvBinary(xr_vs.spirv.data(), xr_vs.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_vs.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(xr_vs.spirv.data()),
            static_cast<std::streamsize>(xr_vs.spirv.size() * 4));
  }

  // 33. Verify XenosRecomp PS (hardware TextureCube + SpecId-0 alpha-test OpKill).
  XenosTranslateOptions ps_opts{};
  ps_opts.use_hw_cubemap = true;
  ps_opts.emit_alpha_test_spec = true;
  XenosTranslateResult xr_ps{};
  assert(TranslateXenosToSpirvEx(xenos_ps.data(), xenos_ps.size(), ShaderStage::kPixel, ps_opts,
                                 xr_ps));
  assert((xr_ps.spec_constants_mask & xenos_spec::kAlphaTest) != 0);
  assert(ValidateSpirvBinary(xr_ps.spirv.data(), xr_ps.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_ps.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(xr_ps.spirv.data()),
            static_cast<std::streamsize>(xr_ps.spirv.size() * 4));
  }

  // 34. Verify d3d9_log_detector flags exact real anomalies from 11:32 driver_log / app_logs.
  LogDetectorReport log_rep{};
  InspectLogLine(
      "[   84.050] [DIAG] Placeholder skipped draw (compiling async #16): vs=CFF7F7E1343C3C9E ps=E3F5830D1E60ED9C",
      log_rep);
  InspectLogLine(
      "[   87.804] [TEXTURES] cleared 1 stale slot(s) for destroyed texture stream/va_semitruck_00_cab_maxdamage (0xbcce9430)",
      log_rep);
  InspectLogLine(
      "[    6.378] VulkanTextureCache: Format k_DXT1 (unsigned) is supported via a fallback format (using the Vulkan format 37 instead of the preferred 133)",
      log_rep);
  InspectLogLine(
      "[   88.816] [INFO ] [RUNTIME] present=5.83 FPS p50=170.76ms p95=182.13ms (12 samples) | game=6.0 FPS p95=244.1ms (10 samples) | res=20% target=20 path=scaled msaa=1 scene=256x144 output=1280x720 cpu=34% gpu_queue_avg=45.7ms gpu_queue=5262521 us/101 submissions | pipeline_wait=49109 us/9 | submission_handoff=5840 us/1 | fence_wait=204625 us/1 | submits=102/106982 us | draw_cpu=2968096 us draws=55470/52575 culled=1536 desc_hits=82869 rp=4547 occ_q=32 dontcare=0 area_saved=84.1% | resolves=930 clears=336 pskip=92 shm=46480/3648 KB hot_pages=65 | idx_bind=34991 skip=860 | samp_use=60102 reuse=27429 | stages(1/16)=pre:50 samp:2 texrt:32 pipe:2 state:2 bind:5 sync:5 rec:0 post:3",
      log_rep);
  assert(log_rep.total_placeholder_skips == 1);
  assert(log_rep.total_vehicle_tex_clears == 1);
  assert(log_rep.total_bcn_fallbacks == 1);
  assert(log_rep.total_pacing_stalls == 1);
  assert(log_rep.findings.size() >= 5);
  assert(FormatAnomalyFinding(log_rep.findings[0]).find("[DIAG_WATCHDOG]") == 0);

  // 35. Verify XenosRecomp TextureFetch/VertexFetch bitfields + ConstantTable reflection parser.
  const DecodedTexFetch tf_chk = DecodeXenosTexFetch(
      1u | (3u << 5) | (5u << 12) | (12u << 20), 0x688u,
      (3u << 14) | (static_cast<uint32_t>(30) << 16) | (1u << 21));  // dim=Cube, offX=-2, offY=+1
  assert(tf_chk.opcode == 1 && tf_chk.src_reg == 3 && tf_chk.dst_reg == 5);
  assert(tf_chk.const_index == 12 && tf_chk.dimension == 3);
  assert(tf_chk.offset_x == -2 && tf_chk.offset_y == 1);

  const DecodedVtxFetch vf_chk =
      DecodeXenosVtxFetch(0u | (1u << 5) | (7u << 12) | (2u << 20), (1u << 30), 32u | (16u << 8));
  assert(vf_chk.dst_reg == 7 && vf_chk.const_index == 2 && vf_chk.is_mini_fetch);
  assert(vf_chk.stride == 32 && vf_chk.offset == 16);

  // Build synthetic big-endian D3DXSHADER_CONSTANTTABLE with 1 Float4 + 1 Sampler.
  std::vector<uint8_t> ct_buf(128, 0);
  write_be32(ct_buf, 0x00, 120u);  // container size
  const uint32_t ctb = 4u;
  write_be32(ct_buf, ctb + 0x00, 28u);        // ConstantTable header size
  write_be32(ct_buf, ctb + 0x04, 72u);        // creator string offset
  write_be32(ct_buf, ctb + 0x08, 0xFFFE0300u);  // vs_3_0
  write_be32(ct_buf, ctb + 0x0C, 2u);         // 2 constants
  write_be32(ct_buf, ctb + 0x10, 28u);        // constantInfo array offset
  // Entry 0: Float4 "g_MVP" at c0 count=4
  write_be32(ct_buf, ctb + 28 + 0, 80u);
  write_be16(ct_buf, ctb + 28 + 4, 2u);
  write_be16(ct_buf, ctb + 28 + 6, 0u);
  write_be16(ct_buf, ctb + 28 + 8, 4u);
  // Entry 1: Sampler "sDiffuse" at s2 count=1
  write_be32(ct_buf, ctb + 48 + 0, 88u);
  write_be16(ct_buf, ctb + 48 + 4, 3u);
  write_be16(ct_buf, ctb + 48 + 6, 2u);
  write_be16(ct_buf, ctb + 48 + 8, 1u);
  std::memcpy(ct_buf.data() + ctb + 72, "XDK", 4);
  std::memcpy(ct_buf.data() + ctb + 80, "g_MVP", 6);
  std::memcpy(ct_buf.data() + ctb + 88, "sDiffuse", 9);
  const ParsedConstantTable pct = ParseConstantTableBe(ct_buf.data(), ct_buf.size());
  assert(pct.valid && pct.constants.size() == 2 && pct.creator == "XDK");
  assert(pct.FindFloat4(2) && pct.FindFloat4(2)->name == "g_MVP");
  assert(pct.FindSampler(2) && pct.FindSampler(2)->name == "sDiffuse");

  // Validate -fvk-invert-y emitted VS with spirv-val.
  XenosTranslateOptions invy_opts = vs_opts;
  invy_opts.emit_invert_clip_y = true;
  XenosTranslateResult xr_vs_invy{};
  assert(TranslateXenosToSpirvEx(xenos_vs.data(), xenos_vs.size(), ShaderStage::kVertex,
                                 invy_opts, xr_vs_invy));
  {
    std::ofstream f("/tmp/mcla_test_xr_vs_invy.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(xr_vs_invy.spirv.data()),
            static_cast<std::streamsize>(xr_vs_invy.spirv.size() * 4));
  }

  // 36. Verify XenosRecomp p0/ps/a0, Mulsc0..Subsc1, dynamic const bounds, and NaN/Inf clamps.
  assert(static_cast<uint32_t>(XenosAluScalarOp::kMulsc0) == 42u);
  assert(static_cast<uint32_t>(XenosAluScalarOp::kSubsc1) == 47u);
  assert(static_cast<uint32_t>(XenosAluScalarOp::kRetainPrev) == 50u);

  // Build 4-instruction ALU block exercising SetpGt, predicated AddsPrev+MaxA, Mulsc0, Rcp clamp:
  // CF pair at dwords[0..2]: ExecEnd at address=2, count=4, sequence=0 (all ALU).
  auto make_cf = [](uint32_t addr, uint32_t cnt, uint32_t seq, XenosCfOpcode op) -> uint64_t {
    uint64_t v = uint64_t(addr & 0xFFFu) | (uint64_t(cnt & 0x7u) << 12) |
                 (uint64_t(seq & 0xFFFu) << 16) |
                 (uint64_t(static_cast<uint32_t>(op) & 0xFu) << 44);
    return v;
  };
  auto pack_cfs = [](uint64_t c0, uint64_t c1, std::vector<uint32_t>& dst) {
    dst.push_back(static_cast<uint32_t>(c0 & 0xFFFFFFFFull));
    dst.push_back(static_cast<uint32_t>(((c0 >> 32) & 0xFFFFull) | ((c1 & 0xFFFFull) << 16)));
    dst.push_back(static_cast<uint32_t>((c1 >> 16) & 0xFFFFFFFFull));
  };
  auto push_alu = [](std::vector<uint32_t>& dst, uint32_t vdst, uint32_t sdst, bool is_exp,
                     uint32_t vmask, uint32_t smask, XenosAluVectorOp vop, XenosAluScalarOp sop,
                     uint32_t w1_flags, uint32_t r1, uint32_t r2, uint32_t r3, bool t1, bool t2,
                     bool t3) {
    const uint32_t w0 = (vdst & 0x3Fu) | ((sdst & 0x3Fu) << 8) | ((is_exp ? 1u : 0u) << 15) |
                        ((vmask & 0xFu) << 16) | ((smask & 0xFu) << 20) |
                        ((static_cast<uint32_t>(sop) & 0x3Fu) << 26);
    const uint32_t w1 = w1_flags;  // swizzles=0, caller supplies pred / rel bits
    const uint32_t w2 = (r3 & 0xFFu) | ((r2 & 0xFFu) << 8) | ((r1 & 0xFFu) << 16) |
                        ((static_cast<uint32_t>(vop) & 0x1Fu) << 24) | ((t3 ? 1u : 0u) << 29) |
                        ((t2 ? 1u : 0u) << 30) | ((t1 ? 1u : 0u) << 31);
    dst.push_back(w0);
    dst.push_back(w1);
    dst.push_back(w2);
  };

  std::vector<uint32_t> pred_ps_ucode;
  pack_cfs(make_cf(2, 4, 0, XenosCfOpcode::kExecEnd), 0ull, pred_ps_ucode);
  pred_ps_ucode.resize(6, 0u);  // pad to instruction slot 2 (dword 6)
  // Slot 2: MaxA (set a0) + SetpGt (set p0 when r0.x > 0)
  push_alu(pred_ps_ucode, 1, 1, false, 0xF, 0x1, XenosAluVectorOp::kMaxA,
           XenosAluScalarOp::kSetpGt, 0u, 0, 0, 0, true, true, true);
  // Slot 3: Predicated if (p0) Mul (dyn rel c[1+a0]) + Mulsc0
  push_alu(pred_ps_ucode, 2, 2, false, 0xF, 0x1, XenosAluVectorOp::kMul,
           XenosAluScalarOp::kMulsc0, (1u << 28) | (1u << 27) | (1u << 29) | (1u << 30),
           1, 1, 2, true, false, true);
  // Slot 4: Unpredicated AddsPrev + Rcp (clamped finite)
  push_alu(pred_ps_ucode, 3, 3, false, 0xF, 0x1, XenosAluVectorOp::kAdd,
           XenosAluScalarOp::kAddsPrev, 0u, 2, 1, 3, true, true, true);
  // Slot 5: Rcp + export PSColor0 & PSColor1
  push_alu(pred_ps_ucode, 0, 0, true, 0xF, 0x1, XenosAluVectorOp::kMad, XenosAluScalarOp::kRcp,
           0u, 3, 0, 2, true, true, true);

  const DecodedAluInst dec_mulsc = DecodeXenosAlu(pred_ps_ucode[9], pred_ps_ucode[10], pred_ps_ucode[11]);
  assert(dec_mulsc.is_predicated && dec_mulsc.pred_condition);
  assert(dec_mulsc.const_addr_reg_relative && dec_mulsc.const_1_relative);
  assert(dec_mulsc.scalar_op == XenosAluScalarOp::kMulsc0);
  assert(dec_mulsc.ScalarConstReg1() == 2u);  // (42&1=0) | (t3=1<<1=2)

  XenosTranslateResult pred_tr{};
  assert(TranslateXenosToSpirvEx(pred_ps_ucode.data(), pred_ps_ucode.size(), ShaderStage::kPixel,
                                 {}, pred_tr));
  assert(!pred_tr.used_fallback);
  assert(pred_tr.used_constant_count == 224u);
  assert(pred_tr.predicated_alu_count == 1u);
  assert(ValidateSpirvBinary(pred_tr.spirv.data(), pred_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_pred_ps.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(pred_tr.spirv.data()),
            static_cast<std::streamsize>(pred_tr.spirv.size() * 4));
  }

  // 37. Verify PS 224-const OOB protection, GetTextureWeights (op 19), AlphaToCoverage, Multi-MRT+Depth.
  std::vector<uint32_t> mrt_ucode;
  // ExecEnd at slot 2, count=3: [0]=ALU OOB c230 read, [1]=GetTextureWeights(s1), [2]=TextureFetch(s1)
  pack_cfs(make_cf(2, 3, 0x14u /* bit1=fetch? slot1=(1<<2), slot2=(1<<4) -> 0x14 */,
                   XenosCfOpcode::kExecEnd),
           0ull, mrt_ucode);
  mrt_ucode.resize(6, 0u);
  // Slot 2 (ALU): read static OOB constant c230 safely -> export MRT0
  push_alu(mrt_ucode, 0, 61, true, 0xF, 0x1, XenosAluVectorOp::kAdd, XenosAluScalarOp::kMulsPrev2,
           0u, 230, 0, 0, false, true, true);
  // Slot 3 (Fetch op=19 GetTextureWeights on s1 -> r2)
  mrt_ucode.push_back(static_cast<uint32_t>(XenosFetchOpcode::kGetTextureWeights) | (0u << 5) |
                      (2u << 12) | (1u << 20));
  mrt_ucode.push_back(0x688u);
  mrt_ucode.push_back(1u << 14);
  // Slot 4 (Fetch op=1 TextureFetch on s1 with swizzle 0..3/Keep/0/1 -> r1)
  mrt_ucode.push_back(static_cast<uint32_t>(XenosFetchOpcode::kTextureFetch) | (0u << 5) |
                      (1u << 12) | (1u << 20));
  mrt_ucode.push_back(0u | (1u << 3) | (4u << 6) | (5u << 9));  // .rg01
  mrt_ucode.push_back(1u << 14);

  ParsedShaderContainer mrt_ct{};
  mrt_ct.valid = true;
  mrt_ct.stage = ShaderStage::kPixel;
  mrt_ct.ps_output_mask = kPsOutColor0 | kPsOutColor1 | kPsOutColor2 | kPsOutDepth;
  mrt_ct.interpolators = {{5, 0, 0}, {10, 0, 1}};
  XenosTranslateOptions mrt_opts{};
  mrt_opts.emit_alpha_test_spec = true;
  mrt_opts.emit_alpha_to_coverage_spec = true;
  mrt_opts.container = &mrt_ct;

  XenosTranslateResult mrt_tr{};
  assert(TranslateXenosToSpirvEx(mrt_ucode.data(), mrt_ucode.size(), ShaderStage::kPixel, mrt_opts,
                                 mrt_tr));
  assert(mrt_tr.get_weights_count == 1u);
  assert(mrt_tr.ps_output_mask == (kPsOutColor0 | kPsOutColor1 | kPsOutColor2 | kPsOutDepth));
  assert((mrt_tr.spec_constants_mask & xenos_spec::kAlphaToCoverage) != 0u);
  assert((mrt_tr.spec_constants_mask & xenos_spec::kAlphaTest) != 0u);
  assert((mrt_tr.spec_constants_mask & xenos_spec::kBicubicFilter) != 0u);
  assert(ValidateSpirvBinary(mrt_tr.spirv.data(), mrt_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_mrt_a2c.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(mrt_tr.spirv.data()),
            static_cast<std::streamsize>(mrt_tr.spirv.size() * 4));
  }

  // 38 & 39. Verify DefinitionTableBe + ShaderContainer -> SPIR-V -> C++ Vulkan bundle export & Runtime.
  // Construct a valid big-endian Xbox 360 VS ShaderContainer with ConstantTable + DefinitionTable + microcode.
  const uint32_t virt_size = 256u;
  const uint32_t phys_size = 64u;
  std::vector<uint8_t> vs_cont(virt_size + phys_size, 0u);
  write_be32(vs_cont, 0x00, 0x102A1101u);  // magic + VS flag (0x01)
  write_be32(vs_cont, 0x04, virt_size);
  write_be32(vs_cont, 0x08, phys_size);
  write_be32(vs_cont, 0x10, 0x24u);  // constantTableOffset = 0x24
  write_be32(vs_cont, 0x14, 0x9Cu);  // definitionTableOffset = 0x9C
  write_be32(vs_cont, 0x18, 0xD0u);  // shaderOffset = 0xD0
  write_be32(vs_cont, 0x1C, 0u);
  write_be32(vs_cont, 0x20, 0u);
  // Copy valid ConstantTable container (with "g_MVP") at 0x24 (120 bytes fits 0x24..0x9C).
  std::memcpy(vs_cont.data() + 0x24u, ct_buf.data(), 120u);
  // DefinitionTable at 0x9C (size 52 bytes -> 0x9C..0xD0):
  write_be32(vs_cont, 0x9C + 0x10, 52u);
  write_be16(vs_cont, 0x9C + 0x14, 4u);   // Float4Definition reg c4
  write_be16(vs_cont, 0x9C + 0x16, 1u);   // count = 1
  write_be32(vs_cont, 0x9C + 0x18, 36u);  // physicalOffset = 36 (values stored at virt_size + 36)
  write_be32(vs_cont, 0x9C + 0x1C, 0u);   // float4 terminator
  write_be16(vs_cont, 0x9C + 0x20, 0u);   // Int4Definition reg i0
  write_be16(vs_cont, 0x9C + 0x22, 1u);   // count = 1
  write_be32(vs_cont, 0x9C + 0x24, 8u);   // i0.x = 8
  write_be32(vs_cont, 0x9C + 0x28, 1u);
  write_be32(vs_cont, 0x9C + 0x2C, 2u);
  write_be32(vs_cont, 0x9C + 0x30, 3u);
  // Float4 default value for c4 at physical offset 36: (0.25, 0.5, 0.75, 1.0)
  write_be_f32(vs_cont, virt_size + 36u + 0u, 0.25f);
  write_be_f32(vs_cont, virt_size + 36u + 4u, 0.50f);
  write_be_f32(vs_cont, virt_size + 36u + 8u, 0.75f);
  write_be_f32(vs_cont, virt_size + 36u + 12u, 1.00f);
  // Shader header at 0xD0: mc_phys_off=0, mc_size=36 (9 dwords = CF + ALU), 1 interp.
  write_be32(vs_cont, 0xD0 + 0x00, 0u);
  write_be32(vs_cont, 0xD0 + 0x04, 36u);
  write_be32(vs_cont, 0xD0 + 0x14, 1u << 5);  // 1 interpolator
  write_be32(vs_cont, 0xD0 + 0x24, (5u << 4) | (0u << 8));  // TEXCOORD0 in reg 0
  // Put xenos_vs[0..8] in big-endian at physical offset 0..36.
  for (size_t i = 0; i < 9u && i < xenos_vs.size(); ++i) {
    write_be32(vs_cont, virt_size + static_cast<uint32_t>(i * 4u), xenos_vs[i]);
  }

  CompiledXenosShader compiled_vs{};
  XenosTranslateOptions cont_opts{};
  cont_opts.emit_invert_clip_y = true;
  cont_opts.emit_half_pixel_offset = true;
  assert(CompileShaderContainerToSpirv(vs_cont.data(), vs_cont.size(), cont_opts, compiled_vs));
  assert(compiled_vs.valid && compiled_vs.stage == ShaderStage::kVertex);
  assert(compiled_vs.constant_table.valid && compiled_vs.constant_table.constants.size() == 2);
  assert(compiled_vs.definition_table.valid &&
         compiled_vs.definition_table.float4_defs.size() == 1 &&
         compiled_vs.definition_table.int4_defs.size() == 1);
  assert(compiled_vs.definition_table.float4_defs[0].reg_index == 4);
  assert(std::fabs(compiled_vs.definition_table.float4_defs[0].values[0][1] - 0.50f) < 1e-5f);
  assert(compiled_vs.definition_table.int4_defs[0].values[0][0] == 8);
  {
    std::ofstream f("/tmp/mcla_test_xr_vdecl_vs.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(compiled_vs.spirv_result.spirv.data()),
            static_cast<std::streamsize>(compiled_vs.spirv_result.spirv.size() * 4));
  }

  D3D9State state_from_def{};
  ApplyShaderDefaultsToState(compiled_vs, state_from_def);
  assert(std::fabs(state_from_def.vs_constants[4][0] - 0.25f) < 1e-5f);
  assert(std::fabs(state_from_def.vs_constants[4][3] - 1.00f) < 1e-5f);

  const std::string cpp_bundle = ExportSpirvCppBundle({compiled_vs});
  assert(cpp_bundle.find("kShaderWords_") != std::string::npos);
  assert(cpp_bundle.find("kShaderBundle[]") != std::string::npos);
  assert(cpp_bundle.find("name=g_MVP") != std::string::npos);
  assert(cpp_bundle.find("256u") != std::string::npos);

  D3D9VulkanRuntime& rt_cont = GetRuntime();
  CompiledXenosShader rt_comp{};
  assert(rt_cont.RegisterShaderContainer(vs_cont.data(), vs_cont.size(), cont_opts, &rt_comp));
  assert(rt_cont.GetStats().shader_disk_entries >= 1u);

  // 40. Verify forward CondJmp (ifEndLabels nested OpSelectionMerge flattening).
  std::vector<uint32_t> if_cf_ucode;
  auto make_cond_jmp_cf = [](uint32_t target_pc, bool uncond, bool pred, bool cond, bool dir) -> uint64_t {
    uint64_t w0 = uint64_t(target_pc & 0x1FFFu) | (uint64_t(uncond ? 1u : 0u) << 13) |
                  (uint64_t(pred ? 1u : 0u) << 14);
    uint64_t w1 = (uint64_t(dir ? 1u : 0u) << 1) | (uint64_t(cond ? 1u : 0u) << 10) |
                  (uint64_t(static_cast<uint32_t>(XenosCfOpcode::kCondJmp)) << 12);
    return w0 | (w1 << 32);
  };
  pack_cfs(make_cf(3, 1, 0, XenosCfOpcode::kExec),
           make_cond_jmp_cf(3u, false, true, true, false), if_cf_ucode);
  pack_cfs(make_cf(4, 1, 0, XenosCfOpcode::kExec),
           make_cf(5, 1, 0, XenosCfOpcode::kExecEnd), if_cf_ucode);
  if_cf_ucode.resize(9, 0u);  // pad to instruction slot 3 (dword 9)
  push_alu(if_cf_ucode, 0, 0, false, 0xF, 0x1, XenosAluVectorOp::kMax, XenosAluScalarOp::kSetpGt,
           0u, 0, 0, 0, true, true, true);
  push_alu(if_cf_ucode, 0, 0, false, 0xF, 0x0, XenosAluVectorOp::kAdd, XenosAluScalarOp::kRetainPrev,
           0u, 0, 1, 0, true, false, true);
  push_alu(if_cf_ucode, 0, 0, true, 0xF, 0x0, XenosAluVectorOp::kAdd, XenosAluScalarOp::kRetainPrev,
           0u, 0, 0, 0, true, true, true);

  XenosTranslateResult if_tr{};
  assert(TranslateXenosToSpirvEx(if_cf_ucode.data(), if_cf_ucode.size(), ShaderStage::kPixel, {},
                                 if_tr));
  assert(if_tr.simple_control_flow && !if_tr.used_general_cf_loop);
  assert(if_tr.cond_jmp_count == 1u);
  assert(ValidateSpirvBinary(if_tr.spirv.data(), if_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_if_cf.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(if_tr.spirv.data()),
            static_cast<std::streamsize>(if_tr.spirv.size() * 4));
  }

  // 41. Verify general CF dispatcher (while / switch(pc)) with LoopStart + LoopEnd.
  std::vector<uint32_t> sw_cf_ucode;
  auto make_loop_cf = [](uint32_t addr, uint32_t loop_id, XenosCfOpcode op) -> uint64_t {
    uint64_t w0 = uint64_t(addr & 0x1FFFu) | (uint64_t(loop_id & 0x1Fu) << 16);
    uint64_t w1 = uint64_t(static_cast<uint32_t>(op) & 0xFu) << 12;
    return w0 | (w1 << 32);
  };
  pack_cfs(make_loop_cf(0u, 0u, XenosCfOpcode::kLoopStart),
           make_cf(3, 1, 0, XenosCfOpcode::kExec), sw_cf_ucode);
  pack_cfs(make_loop_cf(1u, 0u, XenosCfOpcode::kLoopEnd),
           make_cf(4, 1, 0, XenosCfOpcode::kExecEnd), sw_cf_ucode);
  sw_cf_ucode.resize(9, 0u);  // pad to slot 3 (dword 9)
  push_alu(sw_cf_ucode, 0, 0, false, 0xF, 0x0, XenosAluVectorOp::kAdd, XenosAluScalarOp::kRetainPrev,
           0u, 0, 1, 0, true, false, true);
  push_alu(sw_cf_ucode, 0, 0, true, 0xF, 0x0, XenosAluVectorOp::kMul, XenosAluScalarOp::kRetainPrev,
           0u, 0, 0, 0, true, true, true);

  XenosTranslateResult sw_tr{};
  assert(TranslateXenosToSpirvEx(sw_cf_ucode.data(), sw_cf_ucode.size(), ShaderStage::kPixel, {},
                                 sw_tr));
  assert(!sw_tr.simple_control_flow && sw_tr.used_general_cf_loop);
  assert(ValidateSpirvBinary(sw_tr.spirv.data(), sw_tr.spirv.size()).valid);
  {
    std::ofstream f("/tmp/mcla_test_xr_switch_cf.spv", std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(sw_tr.spirv.data()),
            static_cast<std::streamsize>(sw_tr.spirv.size() * 4));
  }

  // 42. Verify MSPV SPIR-V compression codec, ExportCompressedSpirvCppBundle, and registration.
  std::vector<uint8_t> comp_spv;
  SpirvCodecStats codec_stats{};
  assert(CompressSpirvWords(mrt_tr.spirv.data(), mrt_tr.spirv.size(), comp_spv, &codec_stats));
  assert(codec_stats.valid && codec_stats.compressed_bytes < codec_stats.raw_bytes);
  std::vector<uint32_t> decomp_spv;
  assert(DecompressSpirvWords(comp_spv.data(), comp_spv.size(), decomp_spv));
  assert(decomp_spv == mrt_tr.spirv);

  const std::string comp_cpp = ExportCompressedSpirvCppBundle({compiled_vs});
  assert(comp_cpp.find("kShaderMspv_") != std::string::npos);
  assert(comp_cpp.find("kCompressedBundle[]") != std::string::npos);

  std::vector<uint8_t> vs_comp_spv;
  assert(CompressSpirvWords(compiled_vs.spirv_result.spirv.data(),
                            compiled_vs.spirv_result.spirv.size(), vs_comp_spv));
  CompressedShaderBundleEntry reg_entry{};
  reg_entry.hash64 = compiled_vs.hash64;
  reg_entry.stage = static_cast<uint8_t>(compiled_vs.stage);
  reg_entry.mspv_bytes = vs_comp_spv.data();
  reg_entry.mspv_size = vs_comp_spv.size();
  ShaderDiskCache reg_cache;
  assert(RegisterCompressedShaderBundle(&reg_entry, 1u, reg_cache) == 1u);
  const auto* cached_vs = reg_cache.Find(ShaderKey{compiled_vs.hash64, ShaderStage::kVertex});
  assert(cached_vs && *cached_vs == compiled_vs.spirv_result.spirv);

  // 43. Verify live ReXGlue <-> d3d9_vk C-ABI bridge hooks (scale_only MSAA, SPIR-V, draw, BCn).
  ResetRexGlueBridgeStats();
  assert(MclaD3D9Vk_RexGlueShouldForceScaleOnly(50u, 4u, 1280u) == 1);
  assert(MclaD3D9Vk_RexGlueShouldForceScaleOnly(50u, 2u, 1280u) == 1);
  assert(MclaD3D9Vk_RexGlueShouldForceScaleOnly(100u, 4u, 1280u) == 0);
  assert(MclaD3D9Vk_RexGlueShouldForceScaleOnly(50u, 4u, 320u) == 0);
  MclaD3D9Vk_RexGlueOnShaderTranslated(compiled_vs.hash64, 0u,
                                       compiled_vs.spirv_result.spirv.data(),
                                       static_cast<uint32_t>(compiled_vs.spirv_result.spirv.size()));
  MclaD3D9Vk_RexGlueOnDraw(0x4D181C0D99016B72ULL, 0xEEFF113E5FD82321ULL, 3u, 1u, 1280u, 720u,
                           4u, 4u, 1024u, 0x3u);
  MclaD3D9Vk_RexGlueOnResolve(0x06C5D000u, 960u, 640u);
  MclaD3D9Vk_RexGlueOnPresent();
  const RexGlueBridgeSnapshot bsnap = GetRexGlueBridgeSnapshot();
  assert(bsnap.scale_only_forced == 2u);
  assert(bsnap.shaders_captured == 1u && bsnap.shaders_valid_spirv == 1u);
  assert(bsnap.spirv_mspv_bytes > 0u && bsnap.spirv_mspv_bytes < bsnap.spirv_raw_bytes);
  assert(bsnap.total_draws == 1u && bsnap.msaa4_draws == 1u);
  assert(bsnap.resolves == 1u && bsnap.presents == 1u);
  char bsum[320]{};
  assert(MclaD3D9Vk_RexGlueFormatSummary(bsum, sizeof(bsum)) > 0u);
  assert(std::string(bsum).find("[REX+D3D9VK]") == 0u);
  const uint8_t br_bc1_blk[8] = {0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  uint8_t br_bc1_out[4 * 4 * 4]{};
  assert(MclaD3D9Vk_RexGlueDecodeBcn(1u, br_bc1_blk, 4u, 4u, br_bc1_out) == 1);
  assert(br_bc1_out[0] == 255 && br_bc1_out[1] == 0 && br_bc1_out[2] == 0);

  // 44. Verify expanded reverse-engineered MCLA grcDevice/IDirect3DDevice9 intercept table.
  size_t ic_count = 0;
  const InterceptEntry* ic_tbl = GetInterceptTable(ic_count);
  assert(ic_tbl && ic_count >= 40u);
  assert(FindInterceptByAddr(0x8217BDE8u) &&
         FindInterceptByAddr(0x8217BDE8u)->direct_target_addr == 0x82417678u);
  assert(FindInterceptByAddr(0x82189CE0u) &&
         FindInterceptByAddr(0x82189CE0u)->caller_count == 137u);
  assert(FindInterceptByAddr(0x8217A140u) &&
         FindInterceptByAddr(0x8217A140u)->direct_target_addr == 0x8241CD88u);
  assert(mcla_d3d9_globals::kD3DDevicePtr == 0x82839254u);
  assert(mcla_d3d9_globals::kViewportYFlipSentinel == 0x1A220197u);

  // 45. Verify mc3dr-style dedicated render-thread HLE (dirty skips, +0x80 BE consts, batching).
  std::vector<uint8_t> hle_mem(0x400u, 0u);
  // Put 16 big-endian float4 constants starting at block_va(0x40) + 0x80 = 0xC0.
  write_be_f32(hle_mem, 0xC0u + 0u, 1.5f);
  write_be_f32(hle_mem, 0xC0u + 12u, 2.25f);
  GuestMemoryView hle_view{hle_mem.data(), static_cast<uint32_t>(hle_mem.size()), 0u};

  Mc3drGrcDeviceHle hle;
  hle.StartRenderThread();
  hle.OnSetRenderTarget(0u, 0x100000u, 1280u, 720u, 3u);
  hle.OnSetRenderTarget(0u, 0x100000u, 1280u, 720u, 3u);  // duplicate -> dirty skip
  hle.OnSetDepthStencil(0x200000u, 1280u, 720u, 1u);
  hle.OnSetVertexDecl(hle_view, 0x300000u);
  hle.OnSetVertexDecl(hle_view, 0x300000u);  // duplicate -> dirty skip
  hle.OnSetTexture(0u, 0x400000u);
  hle.OnSetTexture(0u, 0x400000u);  // duplicate -> dirty skip
  hle.OnUploadGlobalConstants(hle_view, 0x40u, true);
  hle.OnClear(0x7u, 0xFF112233u, 0, 0, 1280u, 720u, 1.0f, 0u);
  hle.OnBeginTiling();
  for (int i = 0; i < 6; ++i) {
    hle.OnDrawPrimitive(hle_view, 4u, static_cast<uint32_t>(i * 36), 12u);
  }
  hle.OnDrawIndexedPrimitive(hle_view, 4u, 0u, 24u);
  hle.OnBeginVerticesQuad(8u, 3u, 28u);
  hle.OnEndTiling();
  const uint64_t f_id = hle.OnPresent();
  hle.WaitBatch(f_id);
  hle.StopRenderThread();

  const Mc3drHleStats hs = hle.GetStats();
  assert(hs.batches_submitted >= 1u && hs.batches_executed == hs.batches_submitted);
  assert(hs.dirty_skips == 3u);
  assert(hs.constant_uploads == 1u);
  assert(hs.draws_recorded == 8u);
  assert(hs.draws_merged >= 5u);
  assert(hs.frames_presented == 1u);
  assert(std::fabs(hle.render_state().vs_constants[0][0] - 1.5f) < 1e-5f);
  assert(std::fabs(hle.render_state().ps_constants[0][3] - 2.25f) < 1e-5f);

  // 46. Verify TbdrCoveragePlanner horizontal-band interval merging + pass-key normalizer.
  TbdrCoveragePlanner cov;
  cov.Reset(1280u, 720u);
  cov.AddRect({0, 0, 1280, 360});
  assert(!cov.CoversFullTarget());
  cov.AddRect({0, 360, 1280, 720});
  assert(cov.CoversFullTarget());
  assert(TbdrCoveragePlanner::NormalizeRenderPassKey(0x0400001Fu) == 0x0000001Fu);

  // 47. Verify HotPageDiffTracker dirty detection and unchanged upload skipping.
  HotPageDiffTracker shm_diff;
  std::vector<uint8_t> page_a(4096u, 0x11u);
  assert(shm_diff.MarkPageIfDirty(7u, page_a.data(), page_a.size()));
  assert(!shm_diff.MarkPageIfDirty(7u, page_a.data(), page_a.size()));
  page_a[12] = 0x22u;
  assert(shm_diff.MarkPageIfDirty(7u, page_a.data(), page_a.size()));
  assert(shm_diff.stats().pages_dirty == 2u && shm_diff.stats().pages_skipped == 1u);

  // 48. Verify PipelineSeedRegistry pre-seeded placeholder-skip pairs from 15:07 phone log.
  PipelineSeedRegistry seed_reg;
  assert(seed_reg.IsKnownPlaceholderPair(0x655715E3FCFA8DD8ULL, 0x318F3EE4E6A33CACULL));
  assert(seed_reg.IsKnownPlaceholderPair(0x9A20518C475B144BULL, 0xF10DE4E9F0432A69ULL));
  assert(!seed_reg.IsKnownPlaceholderPair(0x1234ULL, 0x5678ULL));

  // 49. Verify ShaderTelemetryLog + mc3dr-style DebugMetrics formatting.
  ShaderTelemetryLog sh_log;
  sh_log.RecordShader(0xABCDEFULL, true, true, 1000u, 400u, true);
  assert(sh_log.GetStats().unique_shaders == 1u && sh_log.GetStats().placeholder_hits == 1u);
  DebugMetrics_Reset();
  const auto dm_start = DebugMetrics_GetSnapshot();
  DebugMetrics_RecordDraw(300u, 100u);
  DebugMetrics_RecordPresent();
  DebugMetrics_UpdatePacing(24.0f, 41.6f, 52.0f, 65.0f, 18.5f);
  const auto dm_snap = DebugMetrics_GetSnapshot();
  assert(dm_snap.verts == 300u && dm_snap.tris == 100u);
  const auto dm_first = DebugMetrics_GetInterval(dm_snap, dm_start);
  assert(dm_first.frames == 1u && dm_first.draws == 1u && dm_first.verts == 300u);
  DebugMetrics_RecordDraw(6000u, 2000u);
  DebugMetrics_RecordDraw(12000u, 4000u);
  DebugMetrics_RecordDraw(6000u, 2000u);
  DebugMetrics_RecordBatch(1u, 0u, 0u);
  DebugMetrics_RecordBatch(0u, 0u, 0u);
  DebugMetrics_RecordRtSwitch();
  DebugMetrics_RecordPresent();
  DebugMetrics_RecordPresent();
  const auto dm_next = DebugMetrics_GetSnapshot();
  const auto dm_interval = DebugMetrics_GetInterval(dm_next, dm_snap);
  assert(dm_next.verts == 24300u && dm_interval.verts == 24000u);
  assert(dm_interval.frames == 2u && dm_interval.draws == 3u);
  assert(DebugMetrics_FormatOverlayLine(dm_interval, dm_next).find(
             "V:12.0k T:4.0k D:1.5 B:1.0 M:0.5 RT:0.5 /frame") == 0u);
  assert(DebugMetrics_FormatOverlayLine(DebugMetrics_GetInterval(dm_next, dm_next), dm_next)
             .find("V:N/A T:N/A D:N/A") == 0u);
  assert(DebugMetrics_FormatReportLine(dm_next).find("[MC3DR_DEBUG] scope=total") == 0u);
  DebugMetrics_Reset();
  // Reset detection must also work when replacement totals exceed the old sample.
  for (unsigned i = 0; i < 4; ++i) {
    DebugMetrics_RecordDraw(30000u, 10000u);
    DebugMetrics_RecordBatch(1u, 0u, 0u);
    DebugMetrics_RecordRtSwitch();
    DebugMetrics_RecordPresent();
  }
  const auto dm_reset = DebugMetrics_GetSnapshot();
  const auto dm_reset_interval = DebugMetrics_GetInterval(dm_reset, dm_next);
  assert(dm_reset_interval.frames == 0u && dm_reset_interval.draws == 0u);
  DebugMetrics_RecordDraw(600u, 200u);
  DebugMetrics_RecordPresent();
  const auto dm_after_reset = DebugMetrics_GetInterval(DebugMetrics_GetSnapshot(), dm_reset);
  assert(dm_after_reset.frames == 1u && dm_after_reset.verts == 600u);

  // 50. Verify DynamicBufferArena alignment, wrap-around, and frame reset.
  DynamicBufferArena arena(128u);
  const auto a1 = arena.Allocate(48u, 16u);
  const auto a2 = arena.Allocate(96u, 16u);
  assert(a1.valid() && a2.valid() && a2.wrapped && arena.stats().wrap_count == 1u);
  arena.ResetFrame();
  assert(arena.stats().used_bytes == 0u);

  // 51. Verify DecodeGrcTextureXenonBe + SetRexGluePresentObserver + VkReplayRecorder.
  std::vector<uint8_t> tex_mem(0x100u, 0u);
  write_be32(tex_mem, 0x10u + 28u, 0x50u);  // grcTextureXenon+28 -> D3DTexture at 0x50
  write_be32(tex_mem, 0x50u + 0x1Cu + 4u, 0x00001000u);
  write_be32(tex_mem, 0x50u + 0x1Cu + 8u, (63u << 0) | (63u << 13));  // 64x64
  const GrcTextureInfo gti = DecodeGrcTextureXenonBe(tex_mem.data(), 0x100u, 0x10u);
  assert(gti.valid && gti.fetch.width == 64u && gti.fetch.height == 64u);
  assert(FormatTextureLogLine(gti).find("[TEX]") == 0u);
  static uint32_t g_obs_count = 0u;
  g_obs_count = 0u;
  SetRexGluePresentObserver([]() { ++g_obs_count; });
  MclaD3D9Vk_RexGlueOnPresent();
  assert(g_obs_count == 1u);
  SetRexGluePresentObserver(nullptr);
  VkReplayRecorder rec;
  const ExecutionStats rec_st = rec.RecordPlanDryRun(ui_plan);
  assert(rec_st.batched_draws == ui_plan.batch_stats.output_draws);

  std::cout << "d3d9_vk_test PASSED: all 51 suites green!"
            << " ic_entries=" << ic_count
            << " mc3dr_draws=" << hs.draws_recorded
            << " mc3dr_merged=" << hs.draws_merged
            << " mc3dr_dirty_skips=" << hs.dirty_skips
            << " ui_batch=1000->" << ui_plan.batch_stats.output_draws << "\n";
  return 0;
}
