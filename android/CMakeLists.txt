cmake_minimum_required(VERSION 3.25)
project(mcla LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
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
)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_library(mcla SHARED ${MCLA_SOURCES})
set_target_properties(mcla PROPERTIES OUTPUT_NAME main)
rexglue_setup_target(mcla GPU_PLUGINS xenos)
if(ANDROID)
    target_link_libraries(mcla PRIVATE log)
    target_link_options(mcla PRIVATE -Wl,--wrap=pthread_create)
endif()
