#pragma once

#include <array>
#include <cstdint>
#include <cstring>

namespace mcla {

inline bool PauseWorldActive(const uint8_t* base) {
  if (!base) return false;
  const auto valid = [](uint32_t address, uint32_t size) {
    return address >= 0x10000 && address < 0xE0000000u &&
           size <= 0xE0000000u - address;
  };
  const auto read = [base](uint32_t address) {
    return (uint32_t(base[address]) << 24) | (uint32_t(base[address + 1]) << 16) |
           (uint32_t(base[address + 2]) << 8) | base[address + 3];
  };
  constexpr char kPauseMovie[] = "PAUSEMOVIE";
  const uint32_t manager = read(0x8286D804);
  if (!valid(manager, 68)) return false;
  const uint32_t buckets = read(manager + 60);
  const uint32_t count = read(manager + 64) >> 16;
  if (!count || count > 256 || !valid(buckets, count * 4)) return false;

  bool active = false;
  for (uint32_t bucket = 0; bucket < count; ++bucket) {
    uint32_t node = read(buckets + bucket * 4);
    std::array<uint32_t, 256> visited;
    uint32_t visited_count = 0;
    while (node) {
      if (!valid(node, 16) || visited_count == visited.size()) return false;
      for (uint32_t i = 0; i < visited_count; ++i) {
        if (visited[i] == node) return false;
      }
      visited[visited_count++] = node;
      const uint32_t name = read(node);
      if (!valid(name, sizeof(kPauseMovie))) return false;
      if (std::memcmp(base + name, kPauseMovie, sizeof(kPauseMovie)) == 0) {
        const uint32_t holder = read(node + 8);
        if (!valid(holder, 4)) return false;
        const uint32_t movie = read(holder);
        if (!valid(movie, 71) || !valid(read(movie + 56), 4)) return false;
        // The UI manager advances only enabled, unsuspended movies (821FC8E0..821FC8F4).
        active |= base[movie + 68] != 0 && base[movie + 69] == 0;
      }
      node = read(node + 12);
    }
  }
  return active;
}

}  // namespace mcla
