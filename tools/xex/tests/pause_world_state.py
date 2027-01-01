#!/usr/bin/env python3
"""Compile and exercise the actual pause-world state reader on sparse guest memory."""

import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


HARNESS = r"""
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include "pause_world_state.h"

void Check(bool condition, const char* expression, int line) {
  if (!condition) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    std::exit(1);
  }
}
#define CHECK(expression) Check(bool(expression), #expression, __LINE__)

struct Guest {
  static constexpr uint64_t kSize = UINT64_C(1) << 32;
  static constexpr uint32_t kManager = 0x20000, kBuckets = 0x30000, kNode = 0x40000;
  static constexpr uint32_t kHolder = 0x50000, kMovie = 0x60000, kContext = 0x70000;
  static constexpr uint32_t kName = 0x80000, kCollision = 0x80020;
  uint8_t* base;

  Guest() {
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
    Word(kNode + 12, 0);
    Word(kHolder, kMovie);
    Word(kMovie + 56, kContext);
    base[kMovie + 68] = 1;
    base[kMovie + 69] = 0;
    base[kMovie + 70] = 1;
    Text(kName, "PAUSEMOVIE");
    Text(kCollision, "HUDMAPMOVIE");
  }
  ~Guest() { CHECK(munmap(base, kSize) == 0); }
  void Word(uint32_t address, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) base[uint64_t(address) + i] = uint8_t(value >> (24 - i * 8));
  }
  void Text(uint32_t address, const char* text) {
    std::memcpy(base + address, text, std::strlen(text) + 1);
  }
  bool Active() const { return mcla::PauseWorldActive(base); }
};

void TestTransitions() {
  CHECK(!mcla::PauseWorldActive(nullptr));
  Guest g;
  CHECK(g.Active());
  for (unsigned enabled : {0u, 1u, 2u, 255u}) {
    for (unsigned suspended : {0u, 1u, 255u}) {
      for (unsigned camera : {0u, 1u}) {
        g.base[Guest::kMovie + 68] = uint8_t(enabled);
        g.base[Guest::kMovie + 69] = uint8_t(suspended);
        g.base[Guest::kMovie + 70] = uint8_t(camera);
        CHECK(g.Active() == (enabled != 0 && suspended == 0));
      }
    }
  }
  g.base[Guest::kMovie + 68] = 1; g.base[Guest::kMovie + 69] = 0;
  CHECK(g.Active());
  g.base[Guest::kMovie + 68] = 0;
  CHECK(!g.Active());
  g.base[Guest::kMovie + 68] = 1;
  CHECK(g.Active());
  g.Word(Guest::kBuckets, 0);
  CHECK(!g.Active());
  g.Word(Guest::kBuckets, Guest::kNode);
  CHECK(g.Active());
  g.Word(0x8286D804, 0);
  CHECK(!g.Active());
  g.Word(0x8286D804, Guest::kManager);
  CHECK(g.Active());
}

void TestNamesAndCollisions() {
  Guest g;
  for (const char* name : {"HUDMAPMOVIE", "PAUSEMOVI", "PAUSEMOVIEX", "pausemovie", ""}) {
    g.Text(Guest::kName, name);
    CHECK(!g.Active());
  }
  g.Text(Guest::kName, "PAUSEMOVIE");
  CHECK(g.Active());
  g.Word(Guest::kNode, Guest::kCollision);
  g.Word(Guest::kNode + 12, Guest::kNode + 16);
  g.Word(Guest::kNode + 16, Guest::kName);
  g.Word(Guest::kNode + 24, Guest::kHolder);
  g.Word(Guest::kNode + 28, 0);
  CHECK(g.Active());
  g.Word(Guest::kManager + 64, (256u << 16) | 0xFFFF);
  g.Word(Guest::kBuckets, 0);
  g.Word(Guest::kBuckets + 255 * 4, Guest::kNode);
  CHECK(g.Active());
}

void TestInvalidPointers() {
  const uint32_t invalid[] = {0, 1, 0xFFFF, 0xDFFFFFFF, 0xE0000000, UINT32_MAX};
  for (uint32_t pointer : invalid) {
    { Guest g; g.Word(0x8286D804, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kManager + 60, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kBuckets, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kNode, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kNode + 8, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kHolder, pointer); CHECK(!g.Active()); }
    { Guest g; g.Word(Guest::kMovie + 56, pointer); CHECK(!g.Active()); }
  }
  { Guest g; g.Word(Guest::kManager + 64, 0xFFFFu); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kManager + 64, 257u << 16); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kManager + 64, UINT32_MAX); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kManager + 64, 256u << 16);
    g.Word(Guest::kManager + 60, 0xDFFFFF00); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kNode, 0xDFFFFFF6); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kHolder, 0xDFFFFFBA); CHECK(!g.Active()); }
  // Exactly fitting names, movies and contexts remain legal at the end of the guest range.
  { Guest g; g.Text(0xDFFFFFF5, "PAUSEMOVIE"); g.Word(Guest::kNode, 0xDFFFFFF5); CHECK(g.Active()); }
  { Guest g; g.Word(0xDFFFFFB9 + 56, Guest::kContext);
    g.base[0xDFFFFFB9 + 68] = 1; g.Word(Guest::kHolder, 0xDFFFFFB9); CHECK(g.Active()); }
  { Guest g; g.Word(Guest::kMovie + 56, 0xDFFFFFFC); CHECK(g.Active()); }
}

void TestCyclesAndLimits() {
  { Guest g; g.Word(Guest::kNode + 12, Guest::kNode); CHECK(!g.Active()); }
  { Guest g; g.Word(Guest::kNode, Guest::kCollision);
    g.Word(Guest::kNode + 12, Guest::kNode + 16);
    g.Word(Guest::kNode + 16, Guest::kCollision);
    g.Word(Guest::kNode + 28, Guest::kNode); CHECK(!g.Active()); }
  Guest g;
  constexpr uint32_t start = 0x90000;
  g.Word(Guest::kBuckets, start);
  for (uint32_t i = 0; i < 257; ++i) {
    g.Word(start + i * 16, Guest::kCollision);
    g.Word(start + i * 16 + 8, 0);
    g.Word(start + i * 16 + 12, i < 255 ? start + (i + 1) * 16 : 0);
  }
  g.Word(start + 255 * 16, Guest::kName);
  g.Word(start + 255 * 16 + 8, Guest::kHolder);
  CHECK(g.Active());
  g.Word(start + 255 * 16 + 12, start + 256 * 16);
  CHECK(!g.Active());
  g.Word(start + 255 * 16 + 12, start + 127 * 16);
  CHECK(!g.Active());
}

int main() {
  TestTransitions();
  TestNamesAndCollisions();
  TestInvalidPointers();
  TestCyclesAndLimits();
  std::puts("PASS: direct pause flags, close/reopen, exact names, hash collisions, "
            "sparse guest bounds, overflow, cycles, and traversal limits");
}
"""


def main() -> None:
    root = Path(__file__).resolve().parents[3]
    header = root / "android/src/pause_world_state.h"
    if not header.is_file():
        raise SystemExit(f"header missing: {header}")
    compiler = shlex.split(os.environ.get("CXX", ""))
    if not compiler:
        compiler = [shutil.which("clang++") or shutil.which("c++") or "c++"]
    with tempfile.TemporaryDirectory(prefix="mcla-pause-world-") as temporary:
        directory = Path(temporary)
        source = directory / "pause_world_state.cpp"
        binary = directory / "pause_world_state"
        source.write_text(HARNESS)
        subprocess.run(compiler + [
            "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
            "-I", str(header.parent), str(source), "-o", str(binary),
        ], check=True)
        subprocess.run([str(binary)], check=True, timeout=15)


if __name__ == "__main__":
    main()
