#!/usr/bin/env python3
"""Exercise regenerated XDK surface layout and the actual AA policy on Linux.

Requires Clang 19 and a sparse 4 GiB virtual mapping; no APK or device is used.
"""

import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


def function_source(path: Path, signature: str) -> str:
    text = path.read_text()
    start = text.index(signature)
    end = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


def generated_function(directory: Path, address: str) -> str:
    signature = f"Xex_FUNC(__imp__xex_sub_{address}) {{"
    found = []
    for path in directory.glob("ppc_recomp.*.cpp"):
        text = path.read_text()
        start = text.find(signature)
        if start >= 0:
            begin = text.rindex("\n#define Xex_SPILL", 0, start) + 1
            end = text.index(f"Xex_WEAK_FUNC(xex_sub_{address},", start)
            found.append(text[begin:end])
    if len(found) != 1:
        raise SystemExit(f"expected one generated {address}, found {len(found)}")
    return found[0]


HARNESS = r"""
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include "cpu/ppc_ops.h"

void Check(bool ok, const char* expression, int line) {
  if (!ok) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)
#define REXLOG_INFO(...) ((void)0)
thread_local uint8_t* mcla_xex_memory_base = nullptr;
uint64_t mcla_xex_mmio_load(const uint8_t*, unsigned) { std::abort(); }
void mcla_xex_mmio_store(uint8_t*, uint64_t, unsigned) { std::abort(); }
struct PPCRegister { union { uint64_t u64; uint32_t u32; }; };
struct HostContext { PPCRegister r6; };
namespace mcla::xex {
HostContext& Host(XexContext&) { static HostContext host{}; return host; }
void ToHost(const XexContext& ctx, HostContext& host) { host.r6.u64 = ctx.r[6]; }
void FromHost(const HostContext& host, XexContext& ctx) { ctx.r[6] = host.r6.u64; }
}
static std::atomic<bool> g_tiled_msaa_enabled{false};
@HELPER@
@ADAPTER@
@SIZE@
@INITIALIZER@
@REFERENCE@

struct Guest {
  static constexpr uint64_t kSize = UINT64_C(1) << 32;
  static constexpr uint32_t kStack = 0x200000, kHeader = 0x300040;
  static constexpr uint32_t kTiles = 0x310020, kHiZ = 0x320020, kPlacement = 0x330020;
  uint8_t* base;
  Guest() {
    base = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    CHECK(base != MAP_FAILED);
    mcla_xex_memory_base = base;
    // Static format metadata from the user's image, 0x82061A38 + format*2.
    // Only these ordinary color/depth entries are needed by the initializer.
    for (auto item : {std::array<uint16_t, 2>{6, 0x3020}, {7, 0x3220},
                      {21, 0x1540}, {22, 0x1020}, {23, 0x1120},
                      {32, 0x3740}, {37, 0x3F40}}) {
      ppc_st16(base + 0x82061A38u + item[0] * 2, item[1]);
    }
    ppc_st32(base + kPlacement, 0x123);
    ppc_st32(base + kPlacement + 4, 0x234);
    ppc_st32(base + kPlacement + 8, 5);
    ppc_st32(base + kPlacement + 12, 2);
  }
  ~Guest() { CHECK(munmap(base, kSize) == 0); }
};

struct Result {
  std::array<uint8_t, 48> header;
  uint32_t tiles, hiz;
  bool operator==(const Result&) const = default;
};

XexContext Context(uint32_t width, uint32_t height, uint32_t format, uint64_t mode,
                   bool placement) {
  XexContext ctx{};
  for (unsigned i = 0; i < 32; ++i) {
    ctx.r[i] = UINT64_C(0x1234567800000000) + i;
    ctx.f[i] = double(i) + 0.125;
  }
  for (unsigned i = 0; i < 128; ++i)
    for (unsigned j = 0; j < 16; ++j) ctx.v[i][j] = uint8_t(i + j);
  ctx.r[1] = Guest::kStack;
  ctx.r[3] = width; ctx.r[4] = height; ctx.r[5] = format; ctx.r[6] = mode;
  ctx.r[7] = placement ? Guest::kPlacement : 0;
  ctx.r[8] = Guest::kHeader; ctx.r[9] = Guest::kTiles; ctx.r[10] = Guest::kHiZ;
  ctx.lr = 0x12345678;
  return ctx;
}

Result Run(Guest& g, XexFunc* function, uint32_t width, uint32_t height,
           uint32_t format, uint64_t mode, bool placement) {
  std::memset(g.base + Guest::kHeader - 32, 0xA5, 112);
  std::memset(g.base + Guest::kTiles - 16, 0xC3, 36);
  std::memset(g.base + Guest::kHiZ - 16, 0xD7, 36);
  std::memset(g.base + Guest::kStack - 512, 0x69, 640);
  auto ctx = Context(width, height, format, mode, placement);
  const auto before = ctx;
  function(ctx, g.base);
  CHECK(ctx.r[1] == before.r[1] && ctx.r[2] == before.r[2]);
  CHECK(ctx.r[13] == before.r[13] && ctx.lr == before.lr);
  for (unsigned i = 14; i < 32; ++i) CHECK(ctx.r[i] == before.r[i]);
  CHECK(std::memcmp(ctx.f, before.f, sizeof ctx.f) == 0);
  CHECK(std::memcmp(ctx.v, before.v, sizeof ctx.v) == 0);
  for (unsigned i = 0; i < 32; ++i) {
    CHECK(g.base[Guest::kHeader - 32 + i] == 0xA5);
    CHECK(g.base[Guest::kHeader + 48 + i] == 0xA5);
  }
  for (unsigned i = 0; i < 16; ++i) {
    CHECK(g.base[Guest::kTiles - 16 + i] == 0xC3);
    CHECK(g.base[Guest::kTiles + 4 + i] == 0xC3);
    CHECK(g.base[Guest::kHiZ - 16 + i] == 0xD7);
    CHECK(g.base[Guest::kHiZ + 4 + i] == 0xD7);
  }
  for (unsigned i = 0; i < 32; ++i) {
    CHECK(g.base[Guest::kStack - 512 + i] == 0x69);
    CHECK(g.base[Guest::kStack + 96 + i] == 0x69);
  }
  Result result{};
  std::memcpy(result.header.data(), g.base + Guest::kHeader, result.header.size());
  result.tiles = ppc_ld32(g.base + Guest::kTiles);
  result.hiz = ppc_ld32(g.base + Guest::kHiZ);
  CHECK(ppc_ld32(result.header.data() + 44) == result.tiles * 5120);
  return result;
}

int main() {
  Guest g;
  unsigned cases = 0;
  // Direct policy checks preserve every unrelated context field, including
  // upper input bits for unchanged modes; only recognized 2x/4x are cleared.
  for (bool enabled : {false, true}) {
    g_tiled_msaa_enabled.store(enabled);
    for (uint64_t mode : {0ull, 1ull, 2ull, 3ull, 4ull, 0xFFFFFFFFull,
                         0x1234567800000000ull, 0x1234567800000001ull,
                         0x1234567800000002ull, 0x1234567800000003ull}) {
      auto ctx = Context(1280, 720, 6, mode, false);
      auto expected = ctx;
      if (!enabled && (uint32_t(mode) == 1 || uint32_t(mode) == 2)) expected.r[6] = 0;
      xex_hook_mcla_surface_msaa(ctx, g.base);
      CHECK(std::memcmp(&ctx, &expected, sizeof ctx) == 0);
    }
  }
  for (auto size : {std::array<uint32_t, 2>{1, 1}, {79, 15}, {80, 16},
                    {81, 17}, {127, 63}, {320, 180}, {520, 1024},
                    {1280, 720}, {1920, 1080}}) {
    for (uint32_t format : {6u, 7u, 21u, 22u, 23u, 32u, 37u, 54u}) {
      for (bool placement : {false, true}) {
        for (bool enabled : {false, true}) {
          g_tiled_msaa_enabled.store(enabled);
          for (uint64_t mode : {0ull, 1ull, 2ull, 3ull, 4ull, 0xFFFFFFFFull,
                               0x1234567800000001ull, 0x1234567800000002ull}) {
            const bool clamp = !enabled && (uint32_t(mode) == 1 || uint32_t(mode) == 2);
            const uint64_t expected_mode = clamp ? 0 : mode;
            const auto expected = Run(g, reference_surface, size[0], size[1],
                                      format, expected_mode, placement);
            const auto actual = Run(g, __imp__xex_sub_82410970, size[0], size[1],
                                    format, mode, placement);
            CHECK(actual == expected);
            CHECK((ppc_ld32(actual.header.data() + 24) >> 16 & 3) ==
                  (uint32_t(expected_mode) & 3));
            ++cases;
          }
        }
      }
    }
  }
  // Prevent a vacuous comparison: AA-on still allocates larger color/HiZ
  // surfaces, while AA-off produces exactly the original explicit-1x layout.
  const auto single = Run(g, reference_surface, 1280, 720, 22, 0, false);
  const auto double_sample = Run(g, reference_surface, 1280, 720, 22, 1, false);
  const auto quad = Run(g, reference_surface, 1280, 720, 22, 2, false);
  CHECK(single.tiles < double_sample.tiles && double_sample.tiles < quad.tiles);
  CHECK(single.hiz < double_sample.hiz && double_sample.hiz < quad.hiz);
  std::printf("PASS: %u regenerated surface comparisons; actual AA helper/adapter, "
              "color/depth headers, tile/HiZ sizes, guards, upper bits, unknown modes, "
              "AA-on preservation, and nonvolatile registers\n", cases);
}
"""


def main() -> None:
    root = Path(__file__).resolve().parents[3]
    generated = root / "android/generated/xex"
    initializer = generated_function(generated, "82410970")
    hook = "xex_hook_mcla_surface_msaa(ctx, base); Xex_RELOAD;"
    if initializer.count(hook) != 1 or initializer.index(hook) > initializer.index("// 8241098C"):
        raise SystemExit("regenerate XEX sources: expected surface hook before 8241098C")
    # The reference is the original generated body with only the hook removed.
    reference = initializer.replace("__imp__xex_sub_82410970", "reference_surface")
    reference = reference.replace(hook, "")
    source_text = HARNESS.replace("@HELPER@", function_source(
        root / "android/src/perf_options.cpp", "void mcla_surface_msaa("))
    source_text = source_text.replace("@ADAPTER@", function_source(
        generated / "interop_hooks.cpp", "void xex_hook_mcla_surface_msaa("))
    source_text = source_text.replace("@SIZE@", generated_function(generated, "8240F238"))
    source_text = source_text.replace("@INITIALIZER@", initializer).replace("@REFERENCE@", reference)
    compiler = shlex.split(os.environ.get("CXX", "")) or [
        shutil.which("clang++-19") or shutil.which("clang++") or "clang++"]
    with tempfile.TemporaryDirectory(prefix="mcla-surface-msaa-") as temporary:
        directory = Path(temporary)
        source = directory / "surface_msaa.cpp"
        binary = directory / "surface_msaa"
        source.write_text(source_text)
        subprocess.run(compiler + [
            "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
            "-Wno-unused-variable", "-I", str(root / "android/xex/runtime"),
            str(source), "-o", str(binary),
        ], check=True)
        subprocess.run([str(binary)], check=True, timeout=20)


if __name__ == "__main__":
    main()
