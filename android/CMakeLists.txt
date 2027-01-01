cmake_minimum_required(VERSION 3.25)
project(mcla LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(MCLA_XEXRECOMP "Use Xbox360XEXRecomp C++ CPU code with Android platform services" ON)
include(../cmake/rexglue_android.cmake)

set(MCLA_SOURCES
    src/main.cpp
    src/mcla_app.cpp
    src/android_threads.cpp
    src/aspect_ratio.cpp
    src/crash_trace.cpp
    src/audio_fallback.cpp
    src/audio_mixer.cpp
    src/fma_fast.cpp
    src/frame_timing.cpp
    src/fps_counter.cpp
    src/fps_overlay.cpp
    src/dynamic_resolution.cpp
    src/render_perf.cpp
    src/perf_options.cpp
    src/pause_world.cpp
    src/poll_wait.cpp
    src/warp_fix.cpp
    src/button_prompts.cpp
    src/settings_menu.cpp
    src/graphics_options.cpp
    src/pad_probe.cpp
    src/save_wait.cpp
    src/display_gamma.cpp
    src/render_markers.cpp
    src/vehicle_telemetry.cpp
    src/vibration.cpp
    src/stick_deadzone.cpp
    src/pc_triggers.cpp
    src/sampling_profiler.cpp
    src/code_pointer_scan.cpp
    src/shader_prepare.cpp
    src/shader_storage_files.cpp
    src/dev_pad.cpp
    src/android_log.cpp
    src/lzx_native.cpp
    src/inflate_fast.cpp
    src/job_workers.cpp
    src/freed_textures.cpp
    src/object_diagnostics.cpp
    src/mcla_mc3dr_shadow.cpp
    src/mcla_diag_watchdog.cpp
)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_library(mcla SHARED ${MCLA_SOURCES})
set_target_properties(mcla PROPERTIES OUTPUT_NAME main)
rexglue_setup_target(mcla GPU_PLUGINS xenos)
if(ANDROID)
    target_link_libraries(mcla PRIVATE log)
    target_link_options(mcla PRIVATE -Wl,--wrap=pthread_create)
endif()

# Standalone mc3dr-style D3D9 -> Vulkan 1.1 HLE module (universal Android).
# Compiled as a static library so it is verified by Android NDK 28 arm64 builds
# without modifying existing runtime boolean switches or adding DT_NEEDED libvulkan.so.
set(MCLA_D3D9_VK_SOURCES
    src/d3d9_vk/d3d9_state.cpp
    src/d3d9_vk/d3d9_vdecl.cpp
    src/d3d9_vk/d3d9_texture.cpp
    src/d3d9_vk/d3d9_mip_cube.cpp
    src/d3d9_vk/d3d9_bcn_decode.cpp
    src/d3d9_vk/d3d9_prim_expand.cpp
    src/d3d9_vk/d3d9_buffer_cache.cpp
    src/d3d9_vk/d3d9_edram_alias.cpp
    src/d3d9_vk/d3d9_device_state_decoder.cpp
    src/d3d9_vk/d3d9_draw_batcher.cpp
    src/d3d9_vk/d3d9_vk_resources.cpp
    src/d3d9_vk/d3d9_vk_dispatch.cpp
    src/d3d9_vk/d3d9_pipeline_persist.cpp
    src/d3d9_vk/d3d9_image_pool.cpp
    src/d3d9_vk/d3d9_presenter.cpp
    src/d3d9_vk/d3d9_descriptors.cpp
    src/d3d9_vk/d3d9_shader_cache.cpp
    src/d3d9_vk/d3d9_shader_container.cpp
    src/d3d9_vk/d3d9_constant_table.cpp
    src/d3d9_vk/d3d9_xenos_spirv.cpp
    src/d3d9_vk/d3d9_spirv_codec.cpp
    src/d3d9_vk/d3d9_vk_shader_pipeline.cpp
    src/d3d9_vk/d3d9_frame_graph.cpp
    src/d3d9_vk/d3d9_intercept_table.cpp
    src/d3d9_vk/d3d9_hooks.cpp
    src/d3d9_vk/d3d9_cmd_queue.cpp
    src/d3d9_vk/d3d9_vk_backend.cpp
    src/d3d9_vk/d3d9_vk_executor.cpp
    src/d3d9_vk/d3d9_runtime_bridge.cpp
    src/d3d9_vk/d3d9_rexglue_bridge.cpp
    src/d3d9_vk/d3d9_debug_metrics.cpp
    src/d3d9_vk/d3d9_tbdr_opt.cpp
    src/d3d9_vk/d3d9_shader_telemetry.cpp
    src/d3d9_vk/d3d9_mc3dr_hle.cpp
    src/d3d9_vk/d3d9_live_hooks.cpp
    src/d3d9_vk/d3d9_guest_adapter.cpp
    src/d3d9_vk/d3d9_log_detector.cpp
)
add_library(mcla_d3d9_vk STATIC ${MCLA_D3D9_VK_SOURCES})
target_include_directories(mcla_d3d9_vk PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/d3d9_vk)
target_compile_definitions(mcla_d3d9_vk PRIVATE D3D9_VK_HAS_VULKAN VK_NO_PROTOTYPES)
if(ANDROID)
    target_compile_options(mcla_d3d9_vk PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(mcla PRIVATE mcla_d3d9_vk)
endif()
