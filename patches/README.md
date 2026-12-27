# Android SDK patches

The active recipe targets ReXGlue v0.10.0 at commit
`f5337cdc947ff6d4c4196737e2c807a48f2a1fc2`. Apply these patches in order to a
clean checkout:

1. `rexglue-android-arm64.patch` — the reviewed SDK/fork Android ARM64 delta.
2. `rexglue-turnip-loader.patch` — optional user-selected Turnip loading.
3. `rexglue-driver-cache-path.patch` — Vulkan cache separation by driver.
4. `rexglue-vulkan-pipeline-background-work.patch` — on Android, run pipeline
   compilation and pipeline-cache writes below the game and render threads, and
   keep the driver pipeline-cache save out of a burst of new pipelines (for
   example while a car loads).
5. `rexglue-vulkan-occlusion-query-pipeline-wait.patch` — time the pipeline
   creation and the pipeline wait of the draws inside an occlusion query, and
   let both be bounded by a cvar (`vulkan_occlusion_query_pipeline_wait_ms`,
   `vulkan_occlusion_query_async_pipelines`) so their cost can be measured on
   the device before the behavior is changed.
6. `rexglue-android-present-filters.patch` — compile the presenter's spatial
   scaling filters (FidelityFX's Contrast Adaptive Sharpening and FSR 1, whose
   shaders are in the SDK tree and need neither its source nor its runtime)
   into the Android build, so `present_effect = cas` or `fsr` can be tried
   there. The temporal upscaler still needs the runtime and is not offered.
7. `rexglue-android-sdl-event-pump.patch` — avoid a second joystick/HIDAPI
   maintenance pump before the first Android event wait when the entry pump
   has already run. Later wakeups and lifecycle events retain the SDL path.
8. `rexglue-pipeline-storage-layout.patch` — expose the native Vulkan pipeline
   record size so importers can reject incompatible packed-bitfield layouts.
9. `rexglue-android-present-stats.patch` — retain the last 256 successful
   Android host-presentation timestamps for optional FPS and timing summaries.
10. `rexglue-vulkan-frame-start-sync.patch` — experimental, opt-in Vulkan
    submission-fence waits at the start of each guest frame, each new
    submission, or only after an eligible guest primary command buffer ends.
    All are disabled by default. On the tested A740, waiting at frame start
    did not help; waiting before every submission removed the artifact but
    reduced FPS substantially. The selective wait also did not remove the
    artifact and reduced FPS. Keep all three modes disabled by default.
11. `rexglue-android-bionic-link.patch` — link Android against `dl` without
    requesting separate `pthread` or `rt` libraries: Bionic provides those
    functions in libc, and the NDK does not ship those two libraries. No
    change to the observed gameplay behavior is intended.
12. `rexglue-android-numeric-from-chars.patch` — use `portable_float_from_chars`
    on Android (`REX_PLATFORM_ANDROID`) and `libc++` where floating-point
    `std::from_chars` is unavailable.
13. `rexglue-android-mobile-vulkan.patch` — mobile-GPU Vulkan compatibility and
    TBDR/big.LITTLE tuning: honor `vulkan_require_vertex_pipeline_stores_and_atomics`,
    `vulkan_require_fragment_stores_and_atomics`, `vulkan_require_geometry_shader`,
    and `vulkan_require_fill_mode_non_solid` (all false by default on Android)
    so ARM Mali/PowerVR/Adreno GPUs initialize and skip vertex memexport safely;
    default `vulkan_dynamic_rendering=false` on Android TBDR; cap background
    pipeline/shader threads to avoid big.LITTLE contention; disable immediate and
    mailbox present modes by default on Android (use FIFO to avoid 200-400 FPS
    UI spin); run mobile SPIR-V optimization (`spirv_mobile_opt`) on shader
    modules before `vkCreateShaderModule`; log mobile GPU vendor architecture.
14. `rexglue-dynamic-resolution.patch` — add hot-reload `scene_resolution_percent`
    (20%–100%) to ReXGlue's squeezed scene rendering + direct resolve stretch
    path without requiring FSR or Vulkan 1.3, keeping HUD/menus at native size
    while scaling 3D gameplay resolution dynamically.
15. `rexglue-android-fp16-spirv.patch` — add safe FP16 `RelaxedPrecision` ALU
    decorations to fragment shaders in `spirv_mobile_opt` while protecting UVs,
    derivatives, depth writes, and divisions at FP32.
16. `rexglue-android-async-startup.patch` — bound synchronous startup warmup of
    stored pipelines (`vulkan_startup_pipeline_warm_budget_ms`, default 1200 ms on
    Android) and compile remaining stored pipelines asynchronously in background
    workers; persist `vk_pipeline_cache_` on a shorter mobile idle interval.
17. `rexglue-android-fast-io.patch` — add `POSIX_FADV_WILLNEED` header readahead
    and a 16x64 KiB read-only block cache in `PosixFileHandle` to cut Android FUSE
    syscall overhead on `.rpf` archive reads.
18. `rexglue-vulkan-rt-7e3-clamp.patch` — sanitize Host Render Target writes and
    clears/transfers (`k_2_10_10_10_FLOAT` [0, 31.875], float16 [-65504, 65504],
    NaN/Inf -> 0), use NaN-safe SPIR-V min/max helpers, and gate fragment FP16
    `RelaxedPrecision` behind `vulkan_mobile_fp16_spirv` (default `false`).
19. `rexglue-android-render-diagnostics.patch` — log host RT Vulkan format
    selection, swap/gamma/PWL/compute state, TAA squeeze state, and per-pass
    shader/RT/blend/exposure draw signatures (`[DIAG]`) to `driver_log.txt`.
20. `rexglue-android-tbdr-engine-opt.patch` — fix descriptor layout mask UB on
    pipeline layout switch (`VK_ERROR_DEVICE_LOST`), serialize
    `VulkanPresenter` deferred refresher submission tracking, fix scratch buffer
    stage/access mask swap, run occlusion queries inside active render passes
    with coalesced reset/copy and mobile non-precise flag, dynamically tighten
    `VkRenderPassBeginInfo.renderArea` to 32x32-tile-aligned scissor unions,
    enable `LOAD_OP_DONT_CARE` for full-RT clear-only passes, add dual-face
    and empty-viewport draw culling, guard `split_draws` mid-render-pass,
    replace nested `DontFlattenMask` 7e3 export branches with branchless
    `OpSelect`+`NClamp`, extend FP16 `fp32_protected` propagation to fixed
    point, downgrade physical device list logs to `INFO`, and add TBDR telemetry
    counters (`render_passes`, `occ_queries`, `rp_load_dont_care`,
    `tight_area_saved_pixels`, `full_area_pixels`).
21. `rexglue-android-perf-threads-vulkan.patch` — Android system-level audio,
    threading, and cross-GPU Vulkan sync fixes: default `audio_android_force_stereo`
    to `true` on Android (reclaiming ~30% CPU core from `audioserver` 5.1 fold),
    enable Android nice priority tuning in `EnterAudioThreadMmcss` and
    `RaiseCallingAudioThread`, enforce 8 MiB minimum pthread stack size on
    Android (`threading_posix.cpp`), parse `/sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq`
    to pin high-priority threads to performance clusters only when `perf_cores >= 3`
    (preserving all cores on 2+6 SoCs with `nice` priority separation) and
    loop `vkWaitForFences` in 250 ms slices on `VK_TIMEOUT`
    (`command_processor.cpp`, `vulkan_submission_tracker.cpp`) for Adreno driver
    safety.
22. `rexglue-android-render-catalog-telemetry.patch` — align zero-dirty-work TBDR
    `renderArea` cleanly to 32-px tile bounds, lower slow pipeline compile
    threshold to 150 ms, track every unique shader/pipeline, texture creation,
    resolve/clear, placeholder skip, omitted memexport, cull breakdown,
    SharedMemory upload/hot-page counters, and top-shader 5s telemetry (`[DIAG]`).
23. `rexglue-android-draw-hotpath-opt.patch` — cache resolved sampler bindings
    across adjacent draws within a submission (keyed by shader, fetch constants,
    TAA LOD bias, and anisotropy override), suppress redundant
    `vkCmdBindIndexBuffer` calls with state reset at each submission, reuse
    texture descriptor cache key storage to avoid per-draw allocations, fast-path
    per-draw shader diagnostics, and report IssueDraw stage timings plus
    index-bind and sampler-use/reuse counters in the Android driver log.
24. `rexglue-android-frame-telemetry.patch` — report actual scene and output
    dimensions and scale, and collect nonblocking Vulkan timestamp pairs around
    queue submissions for average GPU queue time in Android telemetry.
25. `rexglue-android-universal-tbdr-opt.patch` — sample per-draw CPU timing
    at 1/16 to cut `steady_clock::now()` and atomic cache-line overhead in
    `IssueDraw`, defer diagnostic register reads behind the signature cache,
    and use signed 64-bit bounds math for `LOAD_OP_DONT_CARE` full-RT clears.

The first patch is a combined source delta and is intentionally pinned by
SHA-256 in `scripts/ci/check_pins.py`; it is not described as Android-only.
See [android-build.md](../docs/android-build.md) and
[android-sdk-source.md](../docs/android-sdk-source.md) for the full recipe.

The inherited Windows/PS5 patch catalogue remains in
[`docs/fork-base/patches/README.md`](../docs/fork-base/patches/README.md) for
historical provenance. Those patches are not part of the active Android CI or
build recipe.
