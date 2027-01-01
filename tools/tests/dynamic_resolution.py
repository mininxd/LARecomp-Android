#!/usr/bin/env python3
"""Exercise the patched SDK's scene selection, viewport scaling and resolve stretch.

Usage: CXX=g++ python3 tools/tests/dynamic_resolution.py /path/to/patched/rexglue-sdk
Compiles the actual SDK functions with register/device mocks; no GPU or APK build.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


def block(text, signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


HARNESS = r'''
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <type_traits>

#define REXCVAR_GET(name) scene_resolution_percent
#define REXGPU_INFO(...) ((void)0)
int32_t scene_resolution_percent = 20;
constexpr uint32_t XE_GPU_REG_PA_CL_VPORT_XSCALE = 0;
namespace fmt {
template <typename... Args> std::string format(const char*, Args...) { return "unsupported resolve"; }
}
namespace xenos {
enum class MsaaSamples : uint32_t { k1X, k2X, k4X };
enum class PrimitiveType : uint32_t { kTriangleList, kRectangleList };
}
namespace reg {
struct RB_SURFACE_INFO {
  uint32_t value = 0;
  uint32_t surface_pitch = 0;
  xenos::MsaaSamples msaa_samples = xenos::MsaaSamples::k1X;
};
struct RB_COLOR_INFO { uint32_t value = 0, color_format = 0, color_base = 0; };
struct RB_DEPTH_INFO { uint32_t value = 0, depth_format = 0, depth_base = 0; };
struct PA_CL_CLIP_CNTL { bool clip_disable = false; };
struct PA_CL_VTE_CNTL {
  bool vport_x_scale_ena = true, vport_y_scale_ena = true;
  bool vport_x_offset_ena = true, vport_y_offset_ena = true;
};
}
struct RegisterFile {
  reg::RB_SURFACE_INFO surface;
  template <typename T> T Get(uint32_t = 0) const {
    if constexpr (std::is_same_v<T, reg::RB_SURFACE_INFO>) return surface;
    else if constexpr (std::is_same_v<T, float>) return float(surface.surface_pitch) / 2;
    else return T{};
  }
};
void Check(bool condition, const char* expression, int line) {
  if (!condition) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)

class CommandProcessor {
 public:
  enum class TaaMode : uint32_t { kOff, kFsr, kVectors };
  // SDK_TYPES
  TaaFrame taa_frame_;
  TaaUpscale taa_up_;
  mutable std::mutex taa_scene_resolution_mutex_;
  uint32_t taa_scene_render_width_ = 0, taa_scene_render_height_ = 0;
  uint32_t taa_scene_output_width_ = 0, taa_scene_output_height_ = 0;
  uint32_t taa_scene_scale_percent_ = 100, taa_scene_target_percent_ = 100;
  uint32_t taa_scene_path_ = 0, taa_scene_msaa_samples_ = 1;
  uint32_t hdr_output_width_ = 1280, hdr_output_height_ = 720;
  uint32_t scale_x = 1, scale_y = 1, selection_calls = 0, failures = 0;
  uint32_t taa_up_frames_ = 0, taa_up_resolve_logs_ = 0;
  bool host_targets = true, scale_supported = true;
  RegisterFile registers;
  RegisterFile* register_file_ = &registers;

  static uint32_t TaaDebug() { return 0; }
  bool HdrHostRenderTargets() const { return host_targets; }
  bool TaaUpscaleSupported() const { return scale_supported; }
  void HdrDrawResolutionScale(uint32_t& x, uint32_t& y) {
    ++selection_calls; x = scale_x; y = scale_y;
  }
  void TaaUpscaleFail(const char*) { ++failures; }
  bool TaaSqueezingScene() const {
    return taa_frame_.up_state == 1 && (taa_frame_.in_scene || taa_frame_.post);
  }
  void TaaJitterNdcOffset(xenos::PrimitiveType, bool, const uint32_t[2], float[3]);
  void TaaUpscaleDecide();
  void TaaUpscaleSizes(bool, double);
  bool TaaDrawSqueezed() const;
  void TaaSqueeze(uint32_t[2], uint32_t[2], uint32_t[2], uint32_t[2]);
  void TaaResolveStretch(const TaaResolveInfo&, TaaStretch&);

  void NewFrame(bool scale_only = true, bool armed = true, double ratio = 5.0) {
    taa_frame_ = TaaFrame{};
    taa_frame_.in_scene = true;
    taa_frame_.scale_only = scale_only;
    taa_frame_.up_armed = armed;
    taa_frame_.up_wanted = ratio > 1;
    taa_frame_.up_ratio = ratio;
    taa_frame_.armed = !scale_only && armed;
    taa_frame_.jitter[0] = 0.25f;
    taa_frame_.jitter[1] = -0.25f;
    taa_up_.out_width = hdr_output_width_;
    taa_up_.out_height = hdr_output_height_;
    TaaUpscaleSizes(true, ratio);
  }
  std::array<float, 3> Draw(uint32_t pitch, xenos::MsaaSamples samples = xenos::MsaaSamples::k1X) {
    registers.surface = {pitch | (uint32_t(samples) << 16), pitch, samples};
    const uint32_t extent[2] = {hdr_output_width_, hdr_output_height_};
    std::array<float, 3> offset{};
    TaaJitterNdcOffset(xenos::PrimitiveType::kTriangleList, false, extent, offset.data());
    return offset;
  }
};

// SDK_FUNCTIONS

void ExpectScale(CommandProcessor& p, uint32_t percent, uint32_t path, uint32_t msaa) {
  CHECK(p.taa_scene_scale_percent_ == percent);
  CHECK(p.taa_scene_target_percent_ == uint32_t(scene_resolution_percent));
  CHECK(p.taa_scene_path_ == path);
  CHECK(p.taa_scene_msaa_samples_ == msaa);
}
void ExpectSqueeze(CommandProcessor& p, uint32_t width, uint32_t height) {
  uint32_t offset[2] = {}, extent[2] = {p.hdr_output_width_, p.hdr_output_height_};
  uint32_t scissor[2] = {}, scissor_extent[2] = {p.hdr_output_width_, p.hdr_output_height_};
  p.TaaSqueeze(offset, extent, scissor, scissor_extent);
  CHECK(offset[0] == 0 && offset[1] == 0);
  CHECK(extent[0] == width && extent[1] == height);
  CHECK(scissor_extent[0] == width && scissor_extent[1] == height);
}
CommandProcessor::TaaStretch Resolve(CommandProcessor& p, uint32_t pitch, uint32_t samples = 1,
                                   bool copy_ok = true, bool depth = false) {
  CommandProcessor::TaaResolveInfo resolve;
  resolve.pitch_px = pitch; resolve.msaa_samples = samples;
  resolve.copy_ok = copy_ok; resolve.direct_source = copy_ok; resolve.is_depth = depth;
  CommandProcessor::TaaStretch stretch;
  p.TaaResolveStretch(resolve, stretch);
  return stretch;
}

int main() {
  {
    CommandProcessor p; p.NewFrame();
    CHECK(p.Draw(320) == (std::array<float, 3>{}));
    CHECK(p.taa_frame_.up_state == 2); ExpectScale(p, 100, 4, 1);
    ExpectSqueeze(p, 1280, 720); CHECK(!Resolve(p, 320).active);
    for (unsigned i = 0; i < 20; ++i) p.Draw(320);
    CHECK(p.selection_calls == 1);
    p.Draw(1280); CHECK(p.selection_calls == 2);
    CHECK(p.taa_frame_.up_state == 1); ExpectScale(p, 20, 1, 1);
    CHECK(p.taa_scene_render_width_ == 256 && p.taa_scene_render_height_ == 144);
    ExpectSqueeze(p, 256, 144);
    for (bool depth : {false, true}) {
      auto stretch = Resolve(p, 1280, 1, true, depth); CHECK(stretch.active);
      CHECK(stretch.num[0] == 256 && stretch.num[1] == 144);
      CHECK(stretch.den[0] == 1280 && stretch.den[1] == 720);
    }
    CHECK(!Resolve(p, 320).active);
    p.Draw(1280, xenos::MsaaSamples::k4X);
    ExpectSqueeze(p, 1280, 720); CHECK(!Resolve(p, 1280, 4).active);
    CHECK(p.failures == 0);
  }
  {
    CommandProcessor p; p.NewFrame();
    p.Draw(1280, xenos::MsaaSamples::k4X); ExpectScale(p, 100, 3, 4);
    ExpectSqueeze(p, 1280, 720); CHECK(!Resolve(p, 1280, 4).active);
    p.Draw(320, xenos::MsaaSamples::k2X); ExpectScale(p, 100, 3, 2);
    p.Draw(640); ExpectScale(p, 100, 4, 1);
    p.Draw(1280); ExpectScale(p, 20, 1, 1); ExpectSqueeze(p, 256, 144);
    CHECK(Resolve(p, 1280).active); CHECK(p.failures == 0);
  }
  {
    CommandProcessor p; p.NewFrame(false);
    p.Draw(320); ExpectScale(p, 100, 4, 1);
    CHECK(p.Draw(1280) == (std::array<float, 3>{}));
    CHECK(p.selection_calls == 1 && p.taa_frame_.up_state == 2);
    ExpectSqueeze(p, 1280, 720); CHECK(!Resolve(p, 1280).active);
    p.NewFrame(false); auto offset = p.Draw(1280);
    CHECK(offset[0] != 0 && offset[1] != 0); ExpectScale(p, 20, 1, 1);
    ExpectSqueeze(p, 256, 144); CHECK(Resolve(p, 1280).active);
  }
  {
    CommandProcessor p; p.NewFrame(true, false);
    p.Draw(320); p.Draw(1280); CHECK(p.selection_calls == 0);
    ExpectScale(p, 100, 2, 1); CHECK(!Resolve(p, 1280).active);
    p.host_targets = false; p.NewFrame(); p.Draw(1280);
    ExpectScale(p, 100, 5, 1); ExpectSqueeze(p, 1280, 720);
  }
  {
    CommandProcessor p; p.NewFrame(true, true, 1.0);
    p.Draw(320); ExpectScale(p, 100, 4, 1);
    p.Draw(1280); ExpectScale(p, 100, 6, 1); ExpectSqueeze(p, 1280, 720);
    CHECK(!Resolve(p, 1280).active);
  }
  {
    CommandProcessor p; p.scale_x = p.scale_y = 2;
    p.hdr_output_width_ = 2560; p.hdr_output_height_ = 1440; p.NewFrame();
    p.Draw(640); ExpectScale(p, 100, 4, 1);
    p.Draw(1280); ExpectScale(p, 20, 1, 1); ExpectSqueeze(p, 512, 288);
    auto stretch = Resolve(p, 1280); CHECK(stretch.active);
    CHECK(stretch.num[0] == 512 && stretch.den[0] == 2560);
  }
  {
    CommandProcessor p; p.NewFrame(); p.Draw(1280);
    CHECK(!Resolve(p, 1280, 1, false).active);
    CHECK(p.taa_up_.failed && p.failures == 1);
    p.NewFrame(); p.Draw(1280); ExpectScale(p, 100, 6, 1);
    ExpectSqueeze(p, 1280, 720);
  }
  std::puts("scene scaling passed: surface retry, 1x squeeze/stretch, MSAA fallback, FSR latch, telemetry");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path)
    args = parser.parse_args()
    source = (args.sdk/'src/graphics/temporal_aa.cpp').read_text()
    header = (args.sdk/'include/rex/graphics/command_processor.h').read_text()
    vulkan = (args.sdk/'src/graphics/vulkan/command_processor.cpp').read_text()
    if not re.search(r'REXCVAR_DEFINE_BOOL\(vulkan_dynamic_rendering,\s*true\s*,', vulkan):
        raise AssertionError('Vulkan dynamic rendering default is not restored')
    guards = []
    for name, expected in (('command_processor.cpp', 2), ('pipeline_cache.cpp', 2),
                           ('render_target_cache.cpp', 2)):
        text = (args.sdk/'src/graphics/vulkan'/name).read_text()
        expressions = re.findall(r'bool use_dynamic_rendering\s*=\s*(.*?);', text, re.S)
        if len(expressions) != expected:
            raise AssertionError(f'{name}: expected {expected} rendering path decisions')
        for expression in expressions:
            expression = expression.replace('REXCVAR_GET(vulkan_dynamic_rendering)', 'enabled')
            expression = expression.replace('REX_PLATFORM_ANDROID', 'android')
            expression = expression.replace('vulkan_device->properties().dynamicRendering',
                                            'supported')
            expression = expression.replace('device_properties.dynamicRendering', 'supported')
            index = len(guards)
            function = f'UseDynamicRendering{index}'
            guards.append(f'constexpr bool {function}(bool android, bool enabled, '
                          f'bool supported) {{ return {expression}; }}')
            for android in (False, True):
                for enabled in (False, True):
                    for supported in (False, True):
                        inputs = ", ".join(str(value).lower() for value in
                                           (android, enabled, supported))
                        expected_result = str(supported and (android or enabled)).lower()
                        guards.append(f'static_assert({function}({inputs}) == {expected_result});')
    if 'Android Vulkan render path: {} (device dynamicRendering={})' not in vulkan:
        raise AssertionError('Android Vulkan path log is missing')
    types = '\n'.join(block(header, f'struct {name} {{')+';'
                      for name in ('TaaFrame', 'TaaUpscale', 'TaaStretch', 'TaaResolveInfo'))
    signatures = ('void CommandProcessor::TaaJitterNdcOffset(',
                  'void CommandProcessor::TaaUpscaleSizes(',
                  'void CommandProcessor::TaaUpscaleDecide(',
                  'bool CommandProcessor::TaaDrawSqueezed(',
                  'void CommandProcessor::TaaSqueeze(',
                  'void CommandProcessor::TaaResolveStretch(')
    functions = '\n\n'.join(block(source, signature) for signature in signatures)
    cpp = '\n'.join(guards) + HARNESS.replace('// SDK_TYPES', types).replace('// SDK_FUNCTIONS', functions)
    with tempfile.TemporaryDirectory(prefix='mcla-scene-scale-test-') as directory:
        path = Path(directory)
        (path/'scene.cpp').write_text(cpp)
        compiler = shlex.split(os.environ.get('CXX', 'c++'))
        subprocess.run(compiler + ['-std=c++20', '-O2', '-Wall', '-Wextra',
                                  '-Wno-unused-parameter', '-pthread', str(path/'scene.cpp'),
                                  '-o', str(path/'scene')], check=True)
        subprocess.run([str(path/'scene')], check=True)
    print('Vulkan rendering passed: all six path decisions, Android automatic support, '
          'unsupported fallback, desktop toggle')


if __name__ == '__main__':
    main()
