#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <unordered_set>
#include <vector>

#include "d3d9_cmd_queue.hpp"
#include "d3d9_descriptors.hpp"
#include "d3d9_hooks.hpp"
#include "d3d9_shader_cache.hpp"
#include "d3d9_state.hpp"
#include "d3d9_texture.hpp"
#include "d3d9_types.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_backend.hpp"
#include "d3d9_vk_resources.hpp"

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

  std::cout << "d3d9_vk_test PASSED: passes=1 dont_care=1 vdecl=3 tex_tile=1024"
            << " draws=3 hook_draws=2 skipped_decl=" << bridge.stats().skipped_duplicate_decl
            << " skipped_state=" << q.stats().skipped_state_cmds
            << " ubo_reused=" << bank_cache.vs_reused
            << " shdr_cache=" << from_file.size() << "\n";
  return 0;
}
