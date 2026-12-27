# `d3d9_vk` — Direct D3D9 → Vulkan 1.1 HLE Module (`mc3dr`-Style)

Standalone C++20/23 HLE rendering layer modeled directly after `mc3dr`'s architecture (`src/d3d/d3d8.cpp`, `src/game/push_hle.h`, `src/game/stateblock_hle.h`, `src/game/rt_tracker.h`), replacing Xbox 360 PM4/EDRAM emulation with direct Vulkan 1.1 commands for **universal Android** (Qualcomm Adreno, ARM Mali, Samsung Xclipse, Imagination PowerVR).

No existing `la/android/src/` files or runtime boolean switches are modified by this module.

## Files
- `d3d9_types.hpp` — Verified `default.xex` `grcDevice`/D3D9 addresses, device struct offsets, big-endian viewport decoding, primitive expansion (`kQuadList`, `kTriangleFan`, `kRectangleList`), and 64-bit pipeline hashing.
- `d3d9_state.hpp` / `d3d9_state.cpp` — Dirty-bit `D3D9State`, `RenderTargetTracker`, and `StateBlockStore` (`Create`/`Begin`/`End`/`Capture`/`Apply`/`Delete`).
- `d3d9_vdecl.hpp` / `d3d9_vdecl.cpp` — Xbox 360 big-endian `D3DVERTEXELEMENT9` decoder (12-byte XDK layout), `VertexDeclCache`, and Vulkan `VkVertexInputBindingDescription` / `VkVertexInputAttributeDescription` builder.
- `d3d9_texture.hpp` / `d3d9_texture.cpp` — Xenos 6-dword `GPUTEXTURE_FETCH_CONSTANT` decoder, endian-swap helpers (`k8in16`/`k8in32`/`k16in32`), `32×32` macro-tile untiler, sampler mapping, and universal Android BCn fallback format selector.
- `d3d9_mip_cube.hpp` / `d3d9_mip_cube.cpp` — Mipmap chain, packed mip-tail offsets, and 6-face cubemap layout calculator.
- `d3d9_bcn_decode.hpp` / `d3d9_bcn_decode.cpp` — Pure-C++ BC1 (DXT1), BC2 (DXT3), BC3 (DXT5), and BC5 (DXN) → RGBA8 software fallback for GPUs lacking `textureCompressionBC`.
- `d3d9_prim_expand.hpp` / `d3d9_prim_expand.cpp` — Primitive topology expansion (`kQuadList`, `kTriangleFan`, `kRectangleList`) to Vulkan 1.1 triangle lists.
- `d3d9_buffer_cache.hpp` / `d3d9_buffer_cache.cpp` — ARM64 NEON big-endian byte-swap (`vrev16q_u8`/`vrev32q_u8`) + content-hash vertex/index buffer cache.
- `d3d9_edram_alias.hpp` / `d3d9_edram_alias.cpp` — Xbox 360 10 MiB EDRAM tile-overlap aliasing & Resolve destination tracker.
- `d3d9_device_state_decoder.hpp` / `d3d9_device_state_decoder.cpp` — Direct `IDirect3DDevice9` struct snapshot decoder bypassing Xenos PM4 parsing.
- `d3d9_draw_batcher.hpp` / `d3d9_draw_batcher.cpp` — Contiguous draw-call batcher (merges repeated UI quads & city draws).
- `d3d9_vk_resources.hpp` / `d3d9_vk_resources.cpp` — Core Vulkan 1.1 `VkRenderPassCache` (TBDR `LOAD_OP_DONT_CARE` + transient depth `STORE_OP_DONT_CARE`), `VkFramebufferCache`, `VkPipelinePool`, `VkUploadRing`, and `LinearRingAllocator`.
- `d3d9_vk_dispatch.hpp` / `d3d9_vk_dispatch.cpp` — `VK_NO_PROTOTYPES` dynamic Vulkan 1.1 function-pointer table (70+ core/image/presenter/pipeline-cache pointers) compatible with both system Vulkan and custom Adreno Turnip loaders.
- `d3d9_pipeline_persist.hpp` / `d3d9_pipeline_persist.cpp` — Atomic `MCLAPIP` v1 `VkPipelineCache` disk persistence with GPU vendor/device/driver/UUID validation.
- `d3d9_image_pool.hpp` / `d3d9_image_pool.cpp` — Vulkan 1.1 `VkImagePool`, `VkSamplerCache`, layout barriers, and `PrepareTextureUploadBytes` (untile + endian swap + BCn decode).
- `d3d9_presenter.hpp` / `d3d9_presenter.cpp` — Standalone `VK_NO_PROTOTYPES` `VkSwapchainKHR` & frame-in-flight presenter.
- `d3d9_descriptors.hpp` / `d3d9_descriptors.cpp` — `ConstantBankCache` (VS/PS `float4[256]` bank hashing & dynamic UBO offset reuse), `VkDescriptorManager` (dynamic UBOs + 16 sampler slots + 16-byte push constants), and frame-ringed `VkDescriptorPool`.
- `d3d9_shader_cache.hpp` / `d3d9_shader_cache.cpp` — SPIR-V header validator, `ShaderDiskCache` (`MCLASHDR` v1 atomic disk cache with FNV-1a checksums), and `VkShaderModuleCache`.
- `d3d9_shader_container.hpp` / `d3d9_shader_container.cpp` — Xbox 360 `ShaderContainer` (`0x102A1100`) parser & scanner modeled after `hedge-dev/XenosRecomp`.
- `d3d9_xenos_spirv.hpp` / `d3d9_xenos_spirv.cpp` — Clean-room Xbox 360 Xenos CF/ALU/Fetch decoder (`kCube`, `kDp2Add`, `kMax4`, `kDst`, `kCnd*`, `kKill*`, `kKillsOne`, structured `OpLoopMerge` loops) and pure-C++ SPIR-V 1.3 binary emitter (`spirv-val --target-env vulkan1.1` verified).
- `d3d9_frame_graph.hpp` / `d3d9_frame_graph.cpp` — Universal Android TBDR pass compiler (transient depth `STORE_OP_DONT_CARE`, elided redundant resolves, empty-pass culling, and layout-barrier deduplication).
- `d3d9_intercept_table.hpp` / `d3d9_intercept_table.cpp` — Verified `default.xex` `grcDevice`/D3D9 intercept descriptor table (8 verified entry points).
- `d3d9_hooks.hpp` / `d3d9_hooks.cpp` — Verified `default.xex` `grcDevice`/D3D9 hook bridge (`0x82178430`, `0x821795F8` → `0x8241D230` `DrawPrimitive`, `0x82179588` → `0x8241D620` `DrawIndexedPrimitive`, `0x82177B80` → `0x82416540` `SetViewport` with `0x827D42AC` Z-flip, `0x8241C7C0` `EndScene`/`Resolve`).
- `d3d9_runtime_bridge.hpp` / `d3d9_runtime_bridge.cpp` — Thread-safe `D3D9VulkanRuntime` coordinator + C-ABI entry points (`MclaD3D9Vk_*`) supporting `kDisabled`, `kShadowCapture`, and `kActiveVulkan`.
- `d3d9_guest_adapter.hpp` / `d3d9_guest_adapter.cpp` — Zero-risk shadow parity comparator (`CompareShadowVsReference`) and `driver_log.txt`-style telemetry formatter.
- `d3d9_cmd_queue.hpp` / `d3d9_cmd_queue.cpp` — Direct command queue bypassing PM4 serialization, with automatic render-pass coalescing, redundant VB/IB/pipeline state elimination, dual-face draw culling, and TBDR `LOAD_OP_DONT_CARE` detection on full-target clears.
- `d3d9_vk_backend.hpp` / `d3d9_vk_backend.cpp` — Core Vulkan 1.1 replay backend (`-DD3D9_VK_HAS_VULKAN`) with a dry-run host backend for unit testing.
- `d3d9_vk_executor.hpp` / `d3d9_vk_executor.cpp` — End-to-end live Vulkan 1.1 frame executor (`BuildFrameExecutionPlan` + `VkFrameExecutor`).
- `d3d9_live_hooks.hpp` / `d3d9_live_hooks.cpp` — Drop-in shadow-capture harness for verified `default.xex` wrappers (default OFF).
- `d3d9_vk_test.cpp` — Standalone C++20 test suite covering all 28 suites.

## Run Host Unit Test
```sh
g++ -std=c++20 -Wall -Wextra -Werror \
  d3d9_state.cpp d3d9_vdecl.cpp d3d9_texture.cpp d3d9_vk_resources.cpp \
  d3d9_descriptors.cpp d3d9_shader_cache.cpp \
  d3d9_hooks.cpp d3d9_cmd_queue.cpp d3d9_vk_backend.cpp d3d9_vk_test.cpp \
  -o /tmp/d3d9_vk_test && /tmp/d3d9_vk_test
```

## Compile-Check Vulkan 1.1 Path
```sh
for f in d3d9_state d3d9_vdecl d3d9_texture d3d9_vk_resources d3d9_descriptors d3d9_shader_cache d3d9_hooks d3d9_cmd_queue d3d9_vk_backend; do
  g++ -std=c++20 -Wall -Wextra -Werror -DD3D9_VK_HAS_VULKAN -c "$f.cpp" -o "/tmp/$f.vk.o"
done
```
