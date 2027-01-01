#!/usr/bin/env python3
"""Exercise the actual pause-world scope and regenerated city submission loop.

Requires a Linux host and Clang 19 (the generated runtime uses Clang builtins).
Guest memory uses a sparse virtual
mapping; no Android, Vulkan device, game execution, or APK build is required.
"""

import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile


HARNESS = r"""
#include <array>
#include <barrier>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#include <sys/mman.h>
#include "generated/default/mcla_init.h"
#include "android_log.h"
#include "pause_world.h"
#include "cpu/ppc_ops.h"

void Check(bool condition, const char* expression, int line) {
  if (!condition) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)

namespace mcla::logx {
void WriteDriver(const char*, const char*, const char*, ...) {}
}
thread_local uint8_t* mcla_xex_memory_base = nullptr;
uint64_t mcla_xex_mmio_load(const uint8_t*, unsigned) { std::abort(); }
void mcla_xex_mmio_store(uint8_t*, uint64_t, unsigned) { std::abort(); }

struct Guest {
  static constexpr uint64_t kSize = UINT64_C(1) << 32;
  static constexpr uint32_t kManager = 0x20000, kBuckets = 0x30000, kNode = 0x40000;
  static constexpr uint32_t kHolder = 0x50000, kMovie = 0x60000, kContext = 0x70000;
  static constexpr uint32_t kName = 0x80000, kRecord = 0xA0000, kEngine = 0xB0000;
  uint8_t* base;
  Guest(bool paused = true) {
    base = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_NONE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    CHECK(base != MAP_FAILED);
    CHECK(mprotect(base + 0x10000, 0xE0000000u - 0x10000, PROT_READ | PROT_WRITE) == 0);
    Word(0x8286D804, kManager);
    Word(kManager + 60, kBuckets);
    Word(kManager + 64, 1u << 16);
    Word(kBuckets, kNode);
    Word(kNode, kName);
    Word(kNode + 8, kHolder);
    Word(kHolder, kMovie);
    Word(kMovie + 56, kContext);
    std::memcpy(base + kName, "PAUSEMOVIE", 11);
    Pause(paused);
    Distance(kRecord, 40.0f);
  }
  ~Guest() { CHECK(munmap(base, kSize) == 0); }
  void Word(uint32_t address, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) base[uint64_t(address) + i] = uint8_t(value >> (24 - i * 8));
  }
  void Half(uint32_t address, uint16_t value) {
    base[address] = uint8_t(value >> 8); base[address + 1] = uint8_t(value);
  }
  void Distance(uint32_t record, float distance) {
    uint32_t bits; std::memcpy(&bits, &distance, sizeof bits); Word(record + 268, bits);
  }
  void Float(uint32_t address, float value) { Distance(address - 268, value); }
  float Float(uint32_t address) const {
    uint32_t bits = uint32_t(base[address]) << 24 | uint32_t(base[address + 1]) << 16 |
                    uint32_t(base[address + 2]) << 8 | base[address + 3];
    float value; std::memcpy(&value, &bits, sizeof value); return value;
  }
  void Pause(bool value) { base[kMovie + 68] = value; base[kMovie + 69] = 0; }
  std::vector<uint8_t> Bytes(uint32_t address, size_t size) const {
    return {base + address, base + address + size};
  }
};

void TestDistanceAndMemory() {
  Guest g;
  CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
  const std::array<float, 13> distances = {
      0.0f, -0.0f, -1.0f, 9.0f, std::nextafter(10.0f, 0.0f), 10.0f,
      std::nextafter(10.0f, 11.0f), 11.0f, std::numeric_limits<float>::max(),
      std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::quiet_NaN(),
      std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
  const std::array<bool, 13> culled = {false, false, false, false, false, false,
                                     true, true, true, false, false, false, false};
  const auto movie = g.Bytes(Guest::kMovie, 80);
  {
    mcla::PauseWorldRenderScope frame(g.base);
    for (size_t i = 0; i < distances.size(); ++i) {
      g.Distance(Guest::kRecord, distances[i]);
      const auto before = g.Bytes(Guest::kRecord, 304);
      CHECK(mcla::CullPauseWorldChunk(Guest::kRecord) == culled[i]);
      PPCRegister record{}; record.u64 = UINT64_C(0x1234567800000000) | Guest::kRecord;
      const uint64_t saved = record.u64;
      CHECK(mcla_pause_world_chunk(record) == culled[i]);
      CHECK(record.u64 == saved);
      CHECK(g.Bytes(Guest::kRecord, 304) == before);
      CHECK(g.Bytes(Guest::kMovie, 80) == movie);
    }
    for (uint32_t record : {0u, 1u, 0xFFFFu, 0xDFFFFEF1u, 0xDFFFFFFFu,
                            0xE0000000u, UINT32_MAX}) {
      CHECK(!mcla::CullPauseWorldChunk(record));
    }
    g.Distance(0xDFFFFEF0u, 11.0f);
    CHECK(mcla::CullPauseWorldChunk(0xDFFFFEF0u));
    g.Distance(0xDFFFFEF0u, 10.0f);
    CHECK(!mcla::CullPauseWorldChunk(0xDFFFFEF0u));
  }
  CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
}

void TestScopes() {
  Guest pause, gameplay(false);
  {
    mcla::PauseWorldRenderScope outer(pause.base);
    CHECK(mcla::CullPauseWorldChunk(Guest::kRecord));
    { mcla::PauseWorldRenderScope inner(gameplay.base);
      CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord)); }
    CHECK(mcla::CullPauseWorldChunk(Guest::kRecord));
    { mcla::PauseWorldRenderScope inner(nullptr);
      CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord)); }
    CHECK(mcla::CullPauseWorldChunk(Guest::kRecord));
    { mcla::PauseWorldRenderScope inner(pause.base);
      CHECK(mcla::CullPauseWorldChunk(Guest::kRecord)); }
    CHECK(mcla::CullPauseWorldChunk(Guest::kRecord));
  }
  CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
  pause.Pause(false);
  { mcla::PauseWorldRenderScope frame(pause.base);
    CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord)); }
  pause.Pause(true);
  { mcla::PauseWorldRenderScope frame(pause.base);
    CHECK(mcla::CullPauseWorldChunk(Guest::kRecord)); }
  { mcla::PauseWorldRenderScope outer(gameplay.base);
    { mcla::PauseWorldRenderScope inner(pause.base);
      CHECK(mcla::CullPauseWorldChunk(Guest::kRecord)); }
    CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord)); }
  CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
}

void TestThreads() {
  Guest pause, gameplay(false);
  std::barrier sync(3);
  auto thread = [&](const uint8_t* base, bool active) {
    CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
    { mcla::PauseWorldRenderScope frame(base);
      sync.arrive_and_wait();
      for (unsigned i = 0; i < 100; ++i) {
        CHECK(mcla::CullPauseWorldChunk(Guest::kRecord) == active);
      }
      sync.arrive_and_wait(); }
    CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
  };
  std::thread active(thread, pause.base, true), inactive(thread, gameplay.base, false);
  sync.arrive_and_wait();
  CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
  sync.arrive_and_wait();
  active.join(); inactive.join();
}

void TestProjectionClamp() {
  Guest g;
  constexpr uint32_t stack = 0x190000;
  struct Case { float far_clip, near_clip, expected_far, expected_near; };
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();
  const Case cases[] = {
      {3000, 0, 10, 0}, {3000, 0.25f, 10, 0.25f}, {3000, 9.0f, 10, 9.0f},
      {3000, 10, 10, 1},
      {3000, 40, 10, 1}, {10, 1, 10, 1}, {9, 1, 9, 1},
      {std::nextafter(10.0f, 11.0f), 1, 10, 1},
      {std::nextafter(10.0f, 0.0f), 1, std::nextafter(10.0f, 0.0f), 1},
      {3000, std::nextafter(10.0f, 0.0f), 10, std::nextafter(10.0f, 0.0f)},
      {3000, -1, 3000, -1}, {3000, 3000, 3000, 3000},
      {3000, 3001, 3000, 3001}, {0, 0, 0, 0}, {-1, 0, -1, 0},
      {infinity, 1, infinity, 1}, {-infinity, 1, -infinity, 1}, {nan, 1, nan, 1},
      {3000, nan, 3000, nan}, {3000, infinity, 3000, infinity},
      {3000, -infinity, 3000, -infinity}};
  const auto tuning = g.Bytes(0x827E0D00, 0x200);
  const auto movie = g.Bytes(Guest::kMovie, 80);
  for (const Case& sample : cases) {
    std::memset(g.base + stack, 0xA5, 128);
    g.Float(stack + 84, sample.far_clip); g.Float(stack + 88, sample.near_clip);
    g.Float(stack + 84, sample.expected_far); g.Float(stack + 88, sample.expected_near);
    const auto expected = g.Bytes(stack, 128);
    g.Float(stack + 84, sample.far_clip); g.Float(stack + 88, sample.near_clip);
    mcla::ClampPauseWorldView(g.base, stack);
    CHECK(g.Bytes(stack, 128) == expected);
    CHECK(g.Bytes(0x827E0D00, 0x200) == tuning);
    CHECK(g.Bytes(Guest::kMovie, 80) == movie);
  }
  g.Float(stack + 84, 3000); g.Float(stack + 88, 0.25f);
  mcla::ClampPauseWorldView(g.base, stack); CHECK(g.Float(stack + 84) == 10);
  // A resumed frame supplies its original camera values; no saved cap survives it.
  g.Pause(false); g.Float(stack + 84, 3000); g.Float(stack + 88, 0.25f);
  const auto resumed = g.Bytes(stack, 128);
  mcla::ClampPauseWorldView(g.base, stack); CHECK(g.Bytes(stack, 128) == resumed);
  g.Pause(true); mcla::ClampPauseWorldView(g.base, stack); CHECK(g.Float(stack + 84) == 10);
  for (uint32_t invalid : {0u, 1u, 0xFFFFu, 0xDFFFFFA5u, 0xDFFFFFFFu,
                            0xE0000000u, UINT32_MAX}) {
    mcla::ClampPauseWorldView(g.base, invalid);
  }
  mcla::ClampPauseWorldView(nullptr, stack);
  g.Float(0xDFFFFFA4u + 84, 1000); g.Float(0xDFFFFFA4u + 88, 0.5f);
  mcla::ClampPauseWorldView(g.base, 0xDFFFFFA4u);
  CHECK(g.Float(0xDFFFFFA4u + 84) == 10 && g.Float(0xDFFFFFA4u + 88) == 0.5f);
}

struct Draw { char kind; uint32_t record; bool operator==(const Draw&) const = default; };
std::vector<Draw> draws;
uint32_t last_main_record;
unsigned hook_calls;
extern "C" bool xex_hook_mcla_pause_world_chunk(XexContext& ctx, uint8_t*) {
  ++hook_calls;
  const XexContext saved = ctx;
  PPCRegister record{}; record.u64 = ctx.r[31];
  bool result = mcla_pause_world_chunk(record);
  CHECK(std::memcmp(&ctx, &saved, sizeof ctx) == 0);
  return result;
}
extern "C" void xex_sub_8218F8D0(XexContext&, uint8_t*) {}
extern "C" void __imp__xex_sub_822F10D0(XexContext& ctx, uint8_t*) { ctx.f[1] = 0.0; }
static void local_xex_sub_822D66E8(XexContext& ctx, uint8_t*) { ctx.r[3] = 1; }
static void local_xex_sub_82190890(XexContext& ctx, uint8_t*) { ctx.r[3] = 0xBEEF; }
extern "C" void xex_sub_822D87B8(XexContext& ctx, uint8_t*) {
  CHECK(ctx.r[4] == 0x800 && ctx.r[5] == 1);
  last_main_record = uint32_t(ctx.r[3]);
  draws.push_back({'M', last_main_record});
}
extern "C" void xex_sub_822DAAC8(XexContext& ctx, uint8_t*) {
  CHECK(ctx.r[3] == 0xCC000 && ctx.r[4] == 0x800);
  draws.push_back({'A', last_main_record});
}

@GENERATED_LOOP@

void TestGeneratedWalk() {
  Guest g;
  const float distances[] = {40.0f, 3.0f, 11.0f, 10.0f, 5.0f};
  for (uint32_t i = 0; i < 5; ++i) {
    const uint32_t record = Guest::kRecord + i * 304;
    g.Distance(record, distances[i]);
    g.Word(record + 276, i < 4 ? record + 304 : 0);
    g.Half(record + 292, 1);
  }
  g.Word(0x8287E26C, Guest::kEngine);
  g.base[Guest::kEngine + 14546] = 1;
  g.Word(0x8287C7A4, Guest::kRecord);
  g.Word(0x8287C7AC, 0x42);
  g.Word(0x8287C7B8, 0x42);
  g.Word(0x8287C7F8, 0xCAFE);
  g.Word(0x8287C778, 0xCC000);
  g.base[0x827E0E24] = 1;
  g.Float(0x827E0E28, 1000.0f);
  const auto records = g.Bytes(Guest::kRecord, 5 * 304);
  const auto tuning = g.Bytes(0x827E0D00, 0x200);
  const auto render_globals = g.Bytes(0x8287C700, 0x100);
  const auto ui = g.Bytes(Guest::kMovie, 80);
  auto run = [&](bool scoped, bool paused) {
    g.Pause(paused);
    draws.clear(); hook_calls = 0; last_main_record = 0;
    XexContext ctx{}; ctx.r[1] = 0x180000; ctx.r[3] = 0x800;
    ctx.r[26] = 0x2626; ctx.r[27] = 0x2727; ctx.r[28] = 0x2828;
    ctx.r[29] = 0x2929; ctx.r[30] = 0x3030; ctx.r[31] = 0x3131;
    ctx.lr = 0x12345678;
    mcla_xex_memory_base = g.base;
    if (scoped) { mcla::PauseWorldRenderScope frame(g.base); __imp__xex_sub_822D8E50(ctx, g.base); }
    else __imp__xex_sub_822D8E50(ctx, g.base);
    CHECK(hook_calls == 5);
    std::vector<Draw> expected;
    for (uint32_t i = 0; i < 5; ++i) {
      if (scoped && paused && (i == 0 || i == 2)) continue;
      const uint32_t record = Guest::kRecord + i * 304;
      expected.push_back({'M', record}); expected.push_back({'A', record});
    }
    CHECK(draws == expected);
    CHECK(ctx.r[1] == 0x180000 && ctx.lr == 0x12345678);
    CHECK(ctx.r[26] == 0x2626 && ctx.r[27] == 0x2727 && ctx.r[28] == 0x2828);
    CHECK(ctx.r[29] == 0x2929 && ctx.r[30] == 0x3030 && ctx.r[31] == 0x3131);
    CHECK(g.Bytes(Guest::kRecord, 5 * 304) == records);
    CHECK(g.Bytes(0x827E0D00, 0x200) == tuning);
    CHECK(g.Bytes(0x8287C700, 0x100) == render_globals);
    CHECK(!mcla::CullPauseWorldChunk(Guest::kRecord));
  };
  run(true, true);
  CHECK(g.Bytes(Guest::kMovie, 80) == ui);
  run(true, false);
  run(true, true);
  run(false, true);
}

int main() {
  TestDistanceAndMemory();
  TestScopes();
  TestThreads();
  TestProjectionClamp();
  TestGeneratedWalk();
  std::puts("PASS: actual pause scope and hook, exact 10 m boundary, unknown distances, "
            "nested scopes, thread isolation, unchanged guest tuning, and regenerated "
            "city walk main/aux draw rejection plus list advancement and projection clamp/restore");
}
"""


def generated_loop(directory: Path) -> str:
    signature = "Xex_FUNC(__imp__xex_sub_822D8E50) {"
    found = []
    for path in directory.glob("ppc_recomp.*.cpp"):
        text = path.read_text()
        start = text.find(signature)
        if start < 0:
            continue
        begin = text.rindex("\n#define Xex_SPILL", 0, start) + 1
        end = text.index("Xex_WEAK_FUNC(xex_sub_822D8E50,", start)
        body = text[begin:end]
        if "xex_hook_mcla_pause_world_chunk(ctx, base)" not in body:
            raise SystemExit("regenerate XEX sources: city submission loop lacks the pause-world hook")
        if not re.search(r"bool hook = xex_hook_mcla_pause_world_chunk\(ctx, base\);\s*"
                         r"Xex_RELOAD;\s*if \(hook\) \{ goto loc_822D8F60; \}", body):
            raise SystemExit("pause-world hook no longer branches to the next city record")
        found.append(body)
    if len(found) != 1:
        raise SystemExit(f"expected one generated city submission loop, found {len(found)}")
    return found[0]


def main() -> None:
    root = Path(__file__).resolve().parents[3]
    body = generated_loop(root / "android/generated/xex")
    compiler = shlex.split(os.environ.get("CXX", ""))
    if not compiler:
        compiler = [shutil.which("clang++-19") or shutil.which("clang++") or "clang++"]
    with tempfile.TemporaryDirectory(prefix="mcla-pause-draws-") as temporary:
        directory = Path(temporary)
        init = directory / "generated/default/mcla_init.h"
        init.parent.mkdir(parents=True)
        init.write_text("#pragma once\n#include <cstdint>\n"
                        "struct PPCRegister { union { uint64_t u64; uint32_t u32; }; };\n"
                        "bool mcla_pause_world_chunk(PPCRegister&);\n")
        logging = directory / "rex/logging.h"
        logging.parent.mkdir()
        logging.write_text("#pragma once\n#define REXLOG_INFO(...) ((void)0)\n")
        (directory / "rex/runtime.h").write_text(
            "#pragma once\n#include <cstdint>\nnamespace rex { class Runtime { public:\n"
            "static Runtime* instance() { return nullptr; }\n"
            "uint8_t* virtual_membase() { return nullptr; }\n}; }\n"
        )
        source = directory / "pause_world_draws.cpp"
        source.write_text(HARNESS.replace("@GENERATED_LOOP@", body))
        binary = directory / "pause_world_draws"
        subprocess.run(compiler + [
            "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
            "-Wno-unused-variable", "-pthread", "-I", str(directory),
            "-I", str(root / "android/src"), "-I", str(root / "android/xex/runtime"),
            str(root / "android/src/pause_world.cpp"), str(source), "-o", str(binary),
        ], check=True)
        subprocess.run([str(binary)], check=True, timeout=20)


if __name__ == "__main__":
    main()
