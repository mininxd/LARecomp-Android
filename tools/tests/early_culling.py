#!/usr/bin/env python3
"""Compile the SDK's draw-cull branches and query normalization without a GPU.

Usage: CXX=clang++-19 python3 tools/tests/early_culling.py /path/to/rexglue-sdk
Requires a C++20 compiler. The actual IssueDraw branches, normalization method,
and helper header are compiled; unrelated renderer types are small fixtures.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile


HARNESS = r"""
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <type_traits>
#include <rex/graphics/util/draw_culling.h>

void Check(bool condition, const char* expression, int line) {
  if (!condition) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)

namespace xenos {
enum class CompareFunction { kNever, kLess, kEqual, kLessEqual, kGreater,
                             kNotEqual, kGreaterEqual, kAlways };
enum class PrimitiveType { kTriangleList, kTriangleStrip, kTriangleFan, kRectangleList,
                           kPointList, kLineList, kLineStrip, kQuadList };
enum class PolygonModeEnable { kDisabled, kDualMode };
}
namespace reg {
struct PA_CL_CLIP_CNTL { bool clip_disable = false; };
struct PA_SU_SC_MODE_CNTL {
  xenos::PolygonModeEnable poly_mode = xenos::PolygonModeEnable::kDisabled;
};
}
namespace rex::graphics::draw_util {
struct Scissor { uint32_t offset[2] = {40, 40}; uint32_t extent[2] = {10, 10}; };
}
namespace draw_util = rex::graphics::draw_util;
struct Registers {
  reg::PA_CL_CLIP_CNTL clip;
  reg::PA_SU_SC_MODE_CNTL polygon;
  draw_util::Scissor scissor;
  template <typename T> const T& Get() const {
    if constexpr (std::is_same_v<T, reg::PA_CL_CLIP_CNTL>) return clip;
    else return polygon;
  }
};
namespace rex::graphics::draw_util {
void GetScissor(const Registers& regs, Scissor& output) { output = regs.scissor; }
}
struct Shader { enum class HostVertexShaderType { kVertex, kDomain }; };
struct TextureCache {
  uint32_t x = 1, y = 1;
  uint32_t draw_resolution_scale_x() const { return x; }
  uint32_t draw_resolution_scale_y() const { return y; }
};
std::atomic<uint64_t> g_culled_draw_counter{0};

class TestProcessor {
 public:
  bool is_rasterization_done = true;
  bool memexport_used_vertex = false, memexport_used_pixel = false;
  struct { bool valid = false; } active_occlusion_query_;
  struct {
    bool z_enable = true;
    xenos::CompareFunction zfunc = xenos::CompareFunction::kNever;
    bool stencil_enable = false;
    bool z_write_enable = true;
  } normalized_depth_control;
  struct { int up_state = 0; } taa_frame_;
  struct {
    Shader::HostVertexShaderType host_vertex_shader_type = Shader::HostVertexShaderType::kVertex;
  } primitive_processing_result;
  struct { uint32_t xy_offset[2] = {10, 10}; uint32_t xy_extent[2] = {10, 10}; } viewport_info;
  xenos::PrimitiveType prim_type = xenos::PrimitiveType::kTriangleList;
  Registers regs;
  uint32_t draw_resolution_scale_x = 1, draw_resolution_scale_y = 1;
  std::array<uint64_t, 7> diag_interval_culls_{};
  TextureCache* texture_cache_ = nullptr;

  bool DepthCull() {
    bool memexport_writes_possible = memexport_used_vertex || memexport_used_pixel;
    @DEPTH_CULL@
    return false;
  }
  bool ViewportCull() {
    bool memexport_writes_possible = memexport_used_vertex || memexport_used_pixel;
    @VIEWPORT_CULL@
    return false;
  }
  uint64_t NormalizeOcclusionSamples(uint64_t samples) const;
};
@NORMALIZE@

bool ComparePasses(xenos::CompareFunction function, unsigned incoming, unsigned stored) {
  switch (function) {
    case xenos::CompareFunction::kNever: return false;
    case xenos::CompareFunction::kLess: return incoming < stored;
    case xenos::CompareFunction::kEqual: return incoming == stored;
    case xenos::CompareFunction::kLessEqual: return incoming <= stored;
    case xenos::CompareFunction::kGreater: return incoming > stored;
    case xenos::CompareFunction::kNotEqual: return incoming != stored;
    case xenos::CompareFunction::kGreaterEqual: return incoming >= stored;
    case xenos::CompareFunction::kAlways: return true;
  }
  std::abort();
}

void CheckCounters(const TestProcessor& processor, uint32_t reason, bool skipped) {
  CHECK(g_culled_draw_counter.load() == uint64_t(skipped));
  for (uint32_t i = 0; i < processor.diag_interval_culls_.size(); ++i) {
    CHECK(processor.diag_interval_culls_[i] == uint64_t(skipped && i == reason));
  }
}

void TestDepthCull() {
  unsigned cases = 0;
  for (unsigned flags = 0; flags < 128; ++flags) {
    for (unsigned compare = 0; compare < 8; ++compare) {
      TestProcessor p;
      p.is_rasterization_done = flags & 1;
      p.memexport_used_vertex = flags & 2;
      p.memexport_used_pixel = flags & 4;
      p.active_occlusion_query_.valid = flags & 8;
      p.normalized_depth_control.z_enable = flags & 16;
      p.normalized_depth_control.stencil_enable = flags & 32;
      p.normalized_depth_control.z_write_enable = flags & 64;
      p.normalized_depth_control.zfunc = xenos::CompareFunction(compare);
      bool any_sample_can_pass = false;
      for (unsigned incoming = 0; incoming < 2; ++incoming) {
        for (unsigned stored = 0; stored < 2; ++stored) {
          any_sample_can_pass |= !p.normalized_depth_control.z_enable ||
              ComparePasses(p.normalized_depth_control.zfunc, incoming, stored);
        }
      }
      bool has_observable_effect = p.memexport_used_vertex || p.memexport_used_pixel ||
          p.active_occlusion_query_.valid || p.normalized_depth_control.stencil_enable;
      bool expected = p.is_rasterization_done && !has_observable_effect && !any_sample_can_pass;
      g_culled_draw_counter = 0;
      CHECK(p.DepthCull() == expected);
      CheckCounters(p, 5, expected);
      ++cases;
    }
  }
  CHECK(cases == 1024);
  TestProcessor overridden;
  overridden.normalized_depth_control.zfunc = xenos::CompareFunction::kAlways;
  CHECK(!overridden.DepthCull());
}

void TestViewportGuards() {
  for (unsigned flags = 0; flags < 256; ++flags) {
    for (unsigned primitive = 0; primitive < 8; ++primitive) {
      for (unsigned squeeze = 0; squeeze < 3; ++squeeze) {
        TestProcessor p;
        p.is_rasterization_done = !(flags & 1);
        p.memexport_used_vertex = flags & 2;
        p.memexport_used_pixel = flags & 4;
        p.active_occlusion_query_.valid = flags & 8;
        p.primitive_processing_result.host_vertex_shader_type = flags & 16
            ? Shader::HostVertexShaderType::kDomain : Shader::HostVertexShaderType::kVertex;
        p.regs.clip.clip_disable = flags & 32;
        p.regs.polygon.poly_mode = flags & 64 ? xenos::PolygonModeEnable::kDualMode
                                            : xenos::PolygonModeEnable::kDisabled;
        if (flags & 128) p.regs.scissor.offset[0] = p.regs.scissor.offset[1] = 10;
        p.prim_type = xenos::PrimitiveType(primitive);
        p.taa_frame_.up_state = int(squeeze);
        bool expected = flags == 0 && primitive < 3 && squeeze != 1;
        g_culled_draw_counter = 0;
        CHECK(p.ViewportCull() == expected);
        CheckCounters(p, 6, expected);
      }
    }
  }
}

void TestViewportBounds() {
  const uint32_t vo[2] = {10, 10}, ve[2] = {10, 10}, se[2] = {10, 10};
  uint32_t so[2] = {10, 10};
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  so[0] = 20;
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  so[0] = 21;
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  so[0] = 22;
  CHECK(draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  so[0] = 0;
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  const uint32_t small[2] = {1, 1};
  CHECK(draw_util::IsViewportScissorDisjoint(vo, ve, so, small, 1, 1));
  so[0] = 10; so[1] = 22;
  CHECK(draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 1));
  so[0] = 10; so[1] = 10;
  CHECK(draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 3, 1));
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 0, 1));
  const uint32_t huge[2] = {UINT32_MAX, UINT32_MAX};
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, huge, huge, UINT32_MAX, UINT32_MAX));
  CHECK(!draw_util::IsViewportScissorDisjoint(huge, huge, so, se, 1, 1));
  so[0] = 100; so[1] = UINT32_MAX;
  CHECK(!draw_util::IsViewportScissorDisjoint(vo, ve, so, se, 1, 2));

  std::mt19937 random(0xC011);
  unsigned rejected = 0;
  for (unsigned test = 0; test < 2500; ++test) {
    uint32_t vp[2], size[2], sc[2], extent[2], scale[2];
    for (unsigned axis = 0; axis < 2; ++axis) {
      vp[axis] = random() % 21; size[axis] = 1 + random() % 8;
      sc[axis] = random() % 21; extent[axis] = 1 + random() % 8;
      scale[axis] = 1 + random() % 3;
    }
    if (!draw_util::IsViewportScissorDisjoint(vp, size, sc, extent, scale[0], scale[1])) continue;
    ++rejected;
    // Enumerate quarter-pixel sample positions, including a full guard pixel around the viewport.
    for (unsigned x = sc[0] * scale[0] * 4; x < (sc[0] + extent[0]) * scale[0] * 4; ++x) {
      for (unsigned y = sc[1] * scale[1] * 4; y < (sc[1] + extent[1]) * scale[1] * 4; ++y) {
        bool inside_x = int64_t(x) >= (int64_t(vp[0]) - 1) * 4 &&
                        uint64_t(x) <= uint64_t(vp[0] + size[0] + 1) * 4;
        bool inside_y = int64_t(y) >= (int64_t(vp[1]) - 1) * 4 &&
                        uint64_t(y) <= uint64_t(vp[1] + size[1] + 1) * 4;
        CHECK(!(inside_x && inside_y));
      }
    }
  }
  CHECK(rejected > 1000);
}

uint64_t QueryOracle(uint64_t samples, uint32_t x, uint32_t y) {
  unsigned __int128 scale = static_cast<unsigned __int128>(x) * y;
  if (!samples || scale <= 1) return samples;
  uint64_t result = uint64_t((static_cast<unsigned __int128>(samples) + scale / 2) / scale);
  return result ? result : 1;
}

void TestQueryNormalization() {
  TextureCache texture;
  TestProcessor p;
  CHECK(p.NormalizeOcclusionSamples(UINT64_MAX) == UINT64_MAX);
  p.texture_cache_ = &texture;
  const uint32_t scales[] = {0, 1, 2, 3, 4, 5, 1024, UINT32_MAX};
  const uint64_t large[] = {UINT64_MAX, UINT64_MAX - 1, UINT64_MAX / 2, UINT64_C(1) << 63};
  for (uint32_t x : scales) {
    for (uint32_t y : scales) {
      texture.x = x; texture.y = y;
      uint64_t previous = 0;
      for (uint64_t samples = 0; samples < 1024; ++samples) {
        uint64_t result = p.NormalizeOcclusionSamples(samples);
        CHECK(result == QueryOracle(samples, x, y));
        CHECK(result >= previous);
        CHECK((result != 0) == (samples != 0));
        previous = result;
      }
      for (uint64_t samples : large) {
        CHECK(p.NormalizeOcclusionSamples(samples) == QueryOracle(samples, x, y));
      }
    }
  }
  texture.x = texture.y = 3;
  CHECK(p.NormalizeOcclusionSamples(1) == 1);
  CHECK(p.NormalizeOcclusionSamples(0) == 0);
  CHECK(p.NormalizeOcclusionSamples(9) == 1);
  CHECK(p.NormalizeOcclusionSamples(14) == 2);
}

int main() {
  TestDepthCull();
  TestViewportGuards();
  TestViewportBounds();
  TestQueryNormalization();
  std::puts("PASS: 1024 depth states, 6144 viewport guard states, viewport sample coverage, "
            "cull counters, and positive/overflow-safe occlusion normalization");
}
"""


def block_at(source: str, start: int) -> str:
    opening = source.index("{", start)
    depth = 1
    for end in range(opening + 1, len(source)):
        depth += (source[end] == "{") - (source[end] == "}")
        if not depth:
            return source[start : end + 1]
    raise ValueError("unterminated SDK source block")


def make_harness(source: str, header: str) -> str:
    draw_start = source.index("bool VulkanCommandProcessor::IssueDraw(")
    depth_start = source.index("if (draw_util::CanSkipDepthNeverDraw(", draw_start)
    depth_cull = block_at(source, depth_start)
    viewport_helper = source.index("draw_util::IsViewportScissorDisjoint(", draw_start)
    viewport_start = source.rindex("\n  if (", depth_start, viewport_helper) + 3
    viewport_cull = block_at(source, viewport_start)
    normalize_start = source.index("uint64_t VulkanCommandProcessor::NormalizeOcclusionSamples(")
    normalize = block_at(source, normalize_start).replace(
        "VulkanCommandProcessor::", "TestProcessor::", 1
    )
    normalized = source.index("draw_util::GetNormalizedDepthControl(regs)", draw_start)
    query_override = source.index("normalized_depth_control.zfunc = xenos::CompareFunction::kAlways", normalized)
    submission = source.index("if (!BeginSubmission(true))", depth_start)
    viewport = source.index("draw_util::GetHostViewportInfo(", submission)
    jitter = source.index("TaaJitterNdcOffset(", viewport)
    draw = source.index("deferred_command_buffer_.CmdVkDraw", jitter)
    if not normalized < query_override < depth_start < submission < viewport < viewport_start < jitter < draw:
        raise ValueError("cull placement no longer precedes submission/vertex work or uses normalized state")
    if "REXCVAR_GET" in depth_cull + viewport_cull:
        raise ValueError("guaranteed empty-draw culls must run automatically")
    if not re.search(r"std::array<uint64_t,\s*7>\s+diag_interval_culls_", header):
        raise ValueError("SDK cull diagnostics do not provide both new reason counters")
    if "depth_never={} vp_scissor={}" not in source:
        raise ValueError("new cull reasons missing from runtime diagnostics")
    return (HARNESS.replace("@DEPTH_CULL@", depth_cull)
            .replace("@VIEWPORT_CULL@", viewport_cull)
            .replace("@NORMALIZE@", normalize))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk_root", type=Path, help="patched SDK checkout with include/ and src/")
    args = parser.parse_args()
    sdk_root = args.sdk_root.resolve()
    source_path = sdk_root / "src/graphics/vulkan/command_processor.cpp"
    header_path = sdk_root / "include/rex/graphics/vulkan/command_processor.h"
    helper_path = sdk_root / "include/rex/graphics/util/draw_culling.h"
    for path in (source_path, header_path, helper_path):
        if not path.is_file():
            parser.error(f"SDK file not found: {path}")
    harness = make_harness(source_path.read_text(), header_path.read_text())
    compiler = shlex.split(os.environ.get("CXX", ""))
    if not compiler:
        compiler = [shutil.which("clang++") or shutil.which("c++") or "c++"]
    with tempfile.TemporaryDirectory(prefix="mcla-early-culling-test-") as temporary:
        directory = Path(temporary)
        test = directory / "early_culling.cpp"
        test.write_text(harness)
        executable = directory / "early_culling"
        command = compiler + [
            "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
            "-I", str(sdk_root / "include"), str(test), "-o", str(executable),
        ]
        print(f"Compiling actual SDK cull branches with {shlex.join(compiler)}", flush=True)
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True, timeout=30)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
