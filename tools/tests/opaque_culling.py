#!/usr/bin/env python3
"""Exercise automatic opaque backface policy using the SDK's real register types.

Usage: CXX=clang++ CXXFLAGS='-stdlib=libc++' python3 tools/tests/opaque_culling.py SDK
Requires a C++23 compiler and the SDK dependency headers. No GPU or APK build.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


HARNESS = r'''
#include <rex/graphics/vulkan/opaque_culling.h>
#include <cstdio>
#include <cstdlib>
namespace rex::graphics {
RegisterFile::RegisterFile() { std::memset(values, 0, sizeof(values)); }
const Register reg::RB_BLENDCONTROL::rt_register_indices[4] = {
    XE_GPU_REG_RB_BLENDCONTROL0, XE_GPU_REG_RB_BLENDCONTROL1,
    XE_GPU_REG_RB_BLENDCONTROL2, XE_GPU_REG_RB_BLENDCONTROL3};
}
using namespace rex::graphics;
using rex::graphics::vulkan::CullOpaqueBackfaces;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct Fixture {
  RegisterFile regs;
  reg::RB_DEPTHCONTROL depth{};
  bool scene = true, query = false, triangles = true, effects = false;
  uint32_t mask = 0xF;
  Fixture() {
    depth.z_enable = depth.z_write_enable = 1;
    depth.zfunc = xenos::CompareFunction::kLessEqual;
    for (auto index : reg::RB_BLENDCONTROL::rt_register_indices) regs[index] = 0x00010001;
  }
  bool Cull() const {
    return CullOpaqueBackfaces(regs, depth, mask, scene, query, triangles, effects);
  }
  template <typename T> void Set(T value) { regs[T::register_index] = value.value; }
};

struct MarkerProcessor {
  ENUM
  bool guest_opaque_scene_ = false;
  void Marker(uint32_t kind) { TRACK }
};

int main() {
  unsigned cases = 0;
  // Every depth function and write/stencil combination uses the real Xenos bitfields.
  for (unsigned compare = 0; compare < 8; ++compare)
    for (unsigned enabled = 0; enabled < 2; ++enabled)
      for (unsigned write = 0; write < 2; ++write)
        for (unsigned stencil = 0; stencil < 2; ++stencil) {
          Fixture f;
          f.depth.zfunc = xenos::CompareFunction(compare);
          f.depth.z_enable = enabled; f.depth.z_write_enable = write;
          f.depth.stencil_enable = stencil;
          CHECK(f.Cull() == (enabled && write && !stencil && (compare == 1 || compare == 3)));
          ++cases;
        }
  for (unsigned flags = 0; flags < 16; ++flags) {
    Fixture f;
    f.scene = flags & 1; f.query = flags & 2;
    f.triangles = flags & 4; f.effects = flags & 8;
    CHECK(f.Cull() == (f.scene && !f.query && f.triangles && !f.effects)); ++cases;
  }
  // Explicit front/back culling is never replaced; both winding conventions qualify.
  for (unsigned face = 0; face < 2; ++face)
    for (unsigned front = 0; front < 2; ++front)
      for (unsigned back = 0; back < 2; ++back) {
        Fixture f; reg::PA_SU_SC_MODE_CNTL raster{};
        raster.face = face; raster.cull_front = front; raster.cull_back = back;
        f.Set(raster); CHECK(f.Cull() == (!front && !back)); ++cases;
      }
  { Fixture f; reg::PA_SU_SC_MODE_CNTL r{}; r.poly_mode = xenos::PolygonModeEnable::kDualMode;
    f.Set(r); CHECK(!f.Cull()); }
  { Fixture f; reg::PA_CL_CLIP_CNTL c{}; c.clip_disable = 1; f.Set(c); CHECK(!f.Cull()); }
  for (unsigned flags = 0; flags < 4; ++flags) {
    Fixture f; reg::RB_COLORCONTROL color{};
    color.alpha_test_enable = flags & 1; color.alpha_to_mask_enable = (flags >> 1) & 1;
    f.Set(color); CHECK(f.Cull() == (flags == 0)); ++cases;
  }
  // A blending attachment in any written MRT disables forced backfaces.
  for (unsigned rt = 0; rt < 4; ++rt)
    for (unsigned component = 0; component < 6; ++component) {
      Fixture f; f.mask = 0xFu << (4 * rt);
      CHECK(f.Cull()); reg::RB_BLENDCONTROL blend{}; blend.value = 0x00010001;
      switch (component) {
        case 0: blend.color_srcblend = xenos::BlendFactor::kSrcAlpha; break;
        case 1: blend.color_destblend = xenos::BlendFactor::kOne; break;
        case 2: blend.color_comb_fcn = xenos::BlendOp::kSubtract; break;
        case 3: blend.alpha_srcblend = xenos::BlendFactor::kZero; break;
        case 4: blend.alpha_destblend = xenos::BlendFactor::kOne; break;
        case 5: blend.alpha_comb_fcn = xenos::BlendOp::kSubtract; break;
      }
      f.regs[reg::RB_BLENDCONTROL::rt_register_indices[rt]] = blend.value;
      CHECK(!f.Cull()); f.mask = 0xFFFF; CHECK(!f.Cull()); ++cases;
    }
  { Fixture f; f.mask = 0; CHECK(!f.Cull()); }
  // The real command-stream phase tracker works even with AA and scaling absent.
  MarkerProcessor p;
  using Kind = MarkerProcessor::GuestMarkerKind;
  CHECK(!p.guest_opaque_scene_);
  p.Marker(uint32_t(Kind::kSceneBegin)); CHECK(p.guest_opaque_scene_);
  p.Marker(0x12345678); CHECK(p.guest_opaque_scene_);
  for (auto kind : {Kind::kFrameBegin, Kind::kFrameEnd, Kind::kRenderEnd,
                    Kind::kSceneTranslucent, Kind::kSceneComposite, Kind::kSceneEnd,
                    Kind::kTonemapBegin, Kind::kUIBegin}) {
    p.Marker(uint32_t(Kind::kSceneBegin)); CHECK(p.guest_opaque_scene_);
    p.Marker(uint32_t(kind)); CHECK(!p.guest_opaque_scene_); ++cases;
  }
  std::printf("PASS automatic opaque backfaces: %u state/phase cases\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path)
    parser.add_argument('--include', action='append', default=[], type=Path)
    args = parser.parse_args()
    sdk = args.sdk.resolve()
    header = (sdk / 'include/rex/graphics/command_processor.h').read_text()
    source = (sdk / 'src/graphics/command_processor.cpp').read_text()
    pipeline = (sdk / 'src/graphics/vulkan/pipeline_cache.cpp').read_text()
    enum = re.search(r'enum class GuestMarkerKind[^}]+};', header).group()
    start = source.index('void CommandProcessor::OnGuestMarker(')
    start = source.index('  switch (GuestMarkerKind(kind)) {', start)
    end = source.index('  // For the resolve rules', start)
    track = source[start:end]
    assert 'guest_opaque_scene_ = false;\n  hdr_frame_ = HdrFrame();' in source
    assert 'bool IsOpaqueMainScene() const { return guest_opaque_scene_; }' in header
    assert 'command_processor_.IsOpaqueMainScene()' in pipeline
    assert pipeline.index('if (CullOpaqueBackfaces(') < pipeline.index('description_out.cull_back = cull_back;')
    assert 'cull_back = true;' in pipeline[pipeline.index('if (CullOpaqueBackfaces('):]
    includes = [sdk / 'include', *args.include]
    # Dependency locations in the pinned SDK checkout used by GitHub Actions.
    for dep in ['thirdparty/fmt/include', 'thirdparty/spdlog/include', 'thirdparty/simde']:
        if (sdk / dep).is_dir(): includes.append(sdk / dep)
    with tempfile.TemporaryDirectory(prefix='mcla-opaque-test-') as temp:
        temp = Path(temp)
        cpp = temp / 'test.cpp'
        cpp.write_text(HARNESS.replace('ENUM', enum).replace('TRACK', track))
        command = [*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++23', '-O2',
                   '-DSPDLOG_FMT_EXTERNAL', '-DFMT_HEADER_ONLY',
                   *shlex.split(os.environ.get('CXXFLAGS', ''))]
        for include in includes: command.extend(['-I', str(include)])
        command.extend([str(cpp), '-o', str(temp / 'test')])
        subprocess.run(command, check=True)
        subprocess.run([str(temp / 'test')], check=True)


if __name__ == '__main__':
    main()
