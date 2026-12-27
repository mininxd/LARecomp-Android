# `d3d9_vk` — Direct D3D9 → Vulkan 1.1 HLE Module (`mc3dr`-Style)

Standalone C++20/23 HLE rendering layer modeled directly after `mc3dr`'s architecture (`src/d3d/d3d8.cpp`, `src/game/push_hle.h`, `src/game/stateblock_hle.h`, `src/game/rt_tracker.h`), replacing Xbox 360 PM4/EDRAM emulation with direct Vulkan 1.1 commands for **universal Android** (Qualcomm Adreno, ARM Mali, Samsung Xclipse, Imagination PowerVR).

No existing `la/android/src/` files or runtime boolean switches are modified by this module.

## Files
- `d3d9_types.hpp` — Verified `default.xex` `grcDevice`/D3D9 addresses, device struct offsets, big-endian viewport decoding, primitive expansion (`kQuadList`, `kTriangleFan`, `kRectangleList`), and 64-bit pipeline hashing.
- `d3d9_state.hpp` / `d3d9_state.cpp` — Dirty-bit `D3D9State`, `RenderTargetTracker`, and `StateBlockStore` (`Create`/`Begin`/`End`/`Capture`/`Apply`/`Delete`).
- `d3d9_vdecl.hpp` / `d3d9_vdecl.cpp` — Xbox 360 big-endian `D3DVERTEXELEMENT9` decoder (12-byte XDK layout), `VertexDeclCache`, and Vulkan `VkVertexInputBindingDescription` / `VkVertexInputAttributeDescription` builder.
- `d3d9_texture.hpp` / `d3d9_texture.cpp` — Xenos 6-dword `GPUTEXTURE_FETCH_CONSTANT` decoder, endian-swap helpers (`k8in16`/`k8in32`/`k16in32`), `32×32` macro-tile untiler, sampler mapping, and universal Android BCn fallback format selector.
- `d3d9_vk_resources.hpp` / `d3d9_vk_resources.cpp` — Core Vulkan 1.1 `VkRenderPassCache` (TBDR `LOAD_OP_DONT_CARE` + transient depth `STORE_OP_DONT_CARE`), `VkFramebufferCache`, `VkPipelinePool`, `VkUploadRing`, and `LinearRingAllocator`.
- `d3d9_descriptors.hpp` / `d3d9_descriptors.cpp` — `ConstantBankCache` (VS/PS `float4[256]` bank hashing & dynamic UBO offset reuse), `VkDescriptorManager` (16 sampler slots + dynamic UBOs + 16-byte push constants), and frame-ringed `VkDescriptorPool`.
- `d3d9_shader_cache.hpp` / `d3d9_shader_cache.cpp` — SPIR-V header validator, `ShaderDiskCache` (`MCLASHDR` v1 atomic disk cache with FNV-1a checksums), and `VkShaderModuleCache`.
- `d3d9_hooks.hpp` / `d3d9_hooks.cpp` — Verified `default.xex` `grcDevice`/D3D9 hook bridge (`0x82178430`, `0x821795F8` → `0x8241D230` `DrawPrimitive`, `0x82179588` → `0x8241D620` `DrawIndexedPrimitive`, `0x82177B80` → `0x82416540` `SetViewport` with `0x827D42AC` Z-flip, `0x8241C7C0` `EndScene`/`Resolve`).
- `d3d9_cmd_queue.hpp` / `d3d9_cmd_queue.cpp` — Direct command queue bypassing PM4 serialization, with automatic render-pass coalescing, redundant VB/IB/pipeline state elimination, dual-face draw culling, and TBDR `LOAD_OP_DONT_CARE` detection on full-target clears.
- `d3d9_vk_backend.hpp` / `d3d9_vk_backend.cpp` — Core Vulkan 1.1 replay backend (`-DD3D9_VK_HAS_VULKAN`) with a dry-run host backend for unit testing.
- `d3d9_vk_test.cpp` — Standalone C++20 test suite covering every component.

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
