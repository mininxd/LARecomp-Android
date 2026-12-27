#include "d3d9_bcn_decode.hpp"

#include <algorithm>
#include <array>

namespace mcla::d3d9_vk {

namespace {

inline uint16_t ReadLe16(const uint8_t* p) {
  return static_cast<uint16_t>(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}

inline uint32_t ReadLe32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline void Unpack565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
  const uint32_t r5 = (c >> 11) & 0x1Fu;
  const uint32_t g6 = (c >> 5) & 0x3Fu;
  const uint32_t b5 = c & 0x1Fu;
  r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
  g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
  b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

void DecodeColorBlock(const uint8_t* block, bool allow_punchthrough_alpha,
                      std::array<std::array<uint8_t, 4>, 16>& out_px) {
  const uint16_t c0 = ReadLe16(block + 0);
  const uint16_t c1 = ReadLe16(block + 2);
  const uint32_t indices = ReadLe32(block + 4);

  uint8_t pal[4][4]{};
  Unpack565(c0, pal[0][0], pal[0][1], pal[0][2]);
  pal[0][3] = 255;
  Unpack565(c1, pal[1][0], pal[1][1], pal[1][2]);
  pal[1][3] = 255;

  if (!allow_punchthrough_alpha || c0 > c1) {
    for (int ch = 0; ch < 3; ++ch) {
      pal[2][ch] = static_cast<uint8_t>((2u * pal[0][ch] + pal[1][ch]) / 3u);
      pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2u * pal[1][ch]) / 3u);
    }
    pal[2][3] = 255;
    pal[3][3] = 255;
  } else {
    for (int ch = 0; ch < 3; ++ch) {
      pal[2][ch] = static_cast<uint8_t>((pal[0][ch] + pal[1][ch]) / 2u);
      pal[3][ch] = 0;
    }
    pal[2][3] = 255;
    pal[3][3] = 0;
  }

  for (uint32_t i = 0; i < 16; ++i) {
    const uint32_t idx = (indices >> (i * 2u)) & 3u;
    out_px[i] = {pal[idx][0], pal[idx][1], pal[idx][2], pal[idx][3]};
  }
}

void DecodeAlphaBlockBc3(const uint8_t* block, std::array<uint8_t, 16>& out_a) {
  const uint8_t a0 = block[0];
  const uint8_t a1 = block[1];
  uint8_t pal[8]{};
  pal[0] = a0;
  pal[1] = a1;
  if (a0 > a1) {
    for (uint32_t i = 1; i <= 6; ++i) {
      pal[i + 1] = static_cast<uint8_t>(((7u - i) * a0 + i * a1) / 7u);
    }
  } else {
    for (uint32_t i = 1; i <= 4; ++i) {
      pal[i + 1] = static_cast<uint8_t>(((5u - i) * a0 + i * a1) / 5u);
    }
    pal[6] = 0;
    pal[7] = 255;
  }
  uint64_t bits = 0;
  for (uint32_t i = 0; i < 6; ++i) {
    bits |= uint64_t(block[2 + i]) << (i * 8u);
  }
  for (uint32_t i = 0; i < 16; ++i) {
    out_a[i] = pal[(bits >> (i * 3u)) & 7u];
  }
}

inline void StoreBlock(uint8_t* dst_rgba, uint32_t width, uint32_t height,
                       uint32_t bx, uint32_t by,
                       const std::array<std::array<uint8_t, 4>, 16>& px) {
  for (uint32_t ly = 0; ly < 4; ++ly) {
    const uint32_t y = by * 4u + ly;
    if (y >= height) break;
    for (uint32_t lx = 0; lx < 4; ++lx) {
      const uint32_t x = bx * 4u + lx;
      if (x >= width) break;
      const uint32_t dst_off = (y * width + x) * 4u;
      const auto& p = px[ly * 4u + lx];
      dst_rgba[dst_off + 0] = p[0];
      dst_rgba[dst_off + 1] = p[1];
      dst_rgba[dst_off + 2] = p[2];
      dst_rgba[dst_off + 3] = p[3];
    }
  }
}

}  // namespace

void DecodeBc1ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba) {
  if (!src || !dst_rgba || width == 0 || height == 0) return;
  const uint32_t bw = (width + 3u) / 4u;
  const uint32_t bh = (height + 3u) / 4u;
  std::array<std::array<uint8_t, 4>, 16> px{};
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      DecodeColorBlock(src + (by * bw + bx) * 8u, true, px);
      StoreBlock(dst_rgba, width, height, bx, by, px);
    }
  }
}

void DecodeBc2ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba) {
  if (!src || !dst_rgba || width == 0 || height == 0) return;
  const uint32_t bw = (width + 3u) / 4u;
  const uint32_t bh = (height + 3u) / 4u;
  std::array<std::array<uint8_t, 4>, 16> px{};
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint8_t* blk = src + (by * bw + bx) * 16u;
      DecodeColorBlock(blk + 8u, false, px);
      for (uint32_t i = 0; i < 16; ++i) {
        const uint8_t nibble = (blk[i / 2u] >> ((i & 1u) * 4u)) & 0xFu;
        px[i][3] = static_cast<uint8_t>(nibble * 17u);
      }
      StoreBlock(dst_rgba, width, height, bx, by, px);
    }
  }
}

void DecodeBc3ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba) {
  if (!src || !dst_rgba || width == 0 || height == 0) return;
  const uint32_t bw = (width + 3u) / 4u;
  const uint32_t bh = (height + 3u) / 4u;
  std::array<std::array<uint8_t, 4>, 16> px{};
  std::array<uint8_t, 16> alpha{};
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint8_t* blk = src + (by * bw + bx) * 16u;
      DecodeAlphaBlockBc3(blk, alpha);
      DecodeColorBlock(blk + 8u, false, px);
      for (uint32_t i = 0; i < 16; ++i) {
        px[i][3] = alpha[i];
      }
      StoreBlock(dst_rgba, width, height, bx, by, px);
    }
  }
}

void DecodeBc5ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba) {
  if (!src || !dst_rgba || width == 0 || height == 0) return;
  const uint32_t bw = (width + 3u) / 4u;
  const uint32_t bh = (height + 3u) / 4u;
  std::array<std::array<uint8_t, 4>, 16> px{};
  std::array<uint8_t, 16> ch0{};
  std::array<uint8_t, 16> ch1{};
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint8_t* blk = src + (by * bw + bx) * 16u;
      DecodeAlphaBlockBc3(blk + 0u, ch0);
      DecodeAlphaBlockBc3(blk + 8u, ch1);
      for (uint32_t i = 0; i < 16; ++i) {
        px[i] = {ch0[i], ch1[i], 255, 255};
      }
      StoreBlock(dst_rgba, width, height, bx, by, px);
    }
  }
}

}  // namespace mcla::d3d9_vk
