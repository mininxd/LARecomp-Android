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
  // FETCH at dword offset 6: texture fetch tf0 (opcode=1, tf_idx=0)
  xenos_ps[6] = 1u | (0u << 12);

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
  xenos_ps_complex[6 * 3] = 1u | (2u << 12);  // tfetch tf2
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
  assert(itbl != nullptr && icount == 8);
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
    uber[(3 + i) * 3] = 1u | (slots_1b83[i] << 12);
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

  std::cout << "d3d9_vk_test PASSED: all 34 suites green!"
            << " ui_batch=1000->" << ui_plan.batch_stats.output_draws
            << " uber_0x1b83=" << uber_tr.spirv.size() << "w"
            << " xr_vs=" << xr_vs.spirv.size() << "w"
            << " xr_ps=" << xr_ps.spirv.size() << "w"
            << " sc_hits=" << hits.size()
            << " diag_findings=" << log_rep.findings.size() << "\n";
  return 0;
}
