#include "d3d9_spirv_codec.hpp"

#include <cstring>

#include "d3d9_shader_cache.hpp"

namespace mcla::d3d9_vk {

namespace {

constexpr uint32_t kMspvMagic = 0x5650534Du;  // "MSPV"
constexpr uint32_t kMspvVersion = 1u;

void AppendU32Le(std::vector<uint8_t>& dst, uint32_t v) {
  dst.push_back(static_cast<uint8_t>(v & 0xFFu));
  dst.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
  dst.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
  dst.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

bool ReadU32Le(const uint8_t* src, size_t total, size_t& cur, uint32_t& out) {
  if (cur + 4u > total) return false;
  out = static_cast<uint32_t>(src[cur]) | (static_cast<uint32_t>(src[cur + 1]) << 8) |
        (static_cast<uint32_t>(src[cur + 2]) << 16) |
        (static_cast<uint32_t>(src[cur + 3]) << 24);
  cur += 4u;
  return true;
}

void WriteVarU32(std::vector<uint8_t>& dst, uint32_t v) {
  while (v >= 0x80u) {
    dst.push_back(static_cast<uint8_t>((v & 0x7Fu) | 0x80u));
    v >>= 7u;
  }
  dst.push_back(static_cast<uint8_t>(v));
}

bool ReadVarU32(const uint8_t* src, size_t total, size_t& cur, uint32_t& out) {
  out = 0u;
  uint32_t shift = 0u;
  for (int i = 0; i < 5; ++i) {
    if (cur >= total) return false;
    const uint8_t b = src[cur++];
    out |= static_cast<uint32_t>(b & 0x7Fu) << shift;
    if ((b & 0x80u) == 0u) return true;
    shift += 7u;
  }
  return false;
}

inline uint32_t ZigZagEncode(int32_t v) {
  return (static_cast<uint32_t>(v) << 1u) ^ static_cast<uint32_t>(v >> 31);
}

inline int32_t ZigZagDecode(uint32_t u) {
  return static_cast<int32_t>((u >> 1u) ^ (~(u & 1u) + 1u));
}

}  // namespace

bool CompressSpirvWords(const uint32_t* words, size_t word_count,
                        std::vector<uint8_t>& out_bytes,
                        SpirvCodecStats* out_stats) {
  out_bytes.clear();
  if (!ValidateSpirvBinary(words, word_count).valid) return false;

  // Header: MSPV magic (4) | version (4) | word_count (4) | spv_ver (4) | spv_gen (4) | spv_bound (4)
  AppendU32Le(out_bytes, kMspvMagic);
  AppendU32Le(out_bytes, kMspvVersion);
  AppendU32Le(out_bytes, static_cast<uint32_t>(word_count));
  AppendU32Le(out_bytes, words[1]);
  AppendU32Le(out_bytes, words[2]);
  AppendU32Le(out_bytes, words[3]);
  AppendU32Le(out_bytes, words[4]);

  // Instruction-aware delta-varint encoding of words[5..word_count).
  size_t i = 5u;
  uint32_t prev_id_delta_base = 0u;
  while (i < word_count) {
    const uint32_t inst = words[i];
    const uint32_t wc = inst >> 16u;
    const uint32_t op = inst & 0xFFFFu;
    if (wc == 0u || i + wc > word_count) {
      out_bytes.clear();
      return false;
    }
    WriteVarU32(out_bytes, op);
    WriteVarU32(out_bytes, wc);
    for (uint32_t k = 1u; k < wc; ++k) {
      const uint32_t w = words[i + k];
      const int32_t delta = static_cast<int32_t>(w - prev_id_delta_base);
      const uint32_t zz = ZigZagEncode(delta);
      const uint32_t raw = w;
      if (zz < raw && w != 0u) {
        // Tagged bit 0 = 1 => delta encoded; shift << 1 | 1.
        WriteVarU32(out_bytes, (zz << 1u) | 1u);
      } else {
        WriteVarU32(out_bytes, (raw << 1u));
      }
      if (w > 0u && w < words[3]) {
        prev_id_delta_base = w;
      }
    }
    i += wc;
  }

  if (out_stats) {
    out_stats->raw_bytes = word_count * sizeof(uint32_t);
    out_stats->compressed_bytes = out_bytes.size();
    out_stats->valid = true;
  }
  return true;
}

bool DecompressSpirvWords(const uint8_t* bytes, size_t byte_size,
                          std::vector<uint32_t>& out_words) {
  out_words.clear();
  if (!bytes || byte_size < 28u) return false;
  size_t cur = 0u;
  uint32_t magic = 0, ver = 0, wc_total = 0, spv_ver = 0, spv_gen = 0, spv_bound = 0, spv_schema = 0;
  if (!ReadU32Le(bytes, byte_size, cur, magic) || magic != kMspvMagic ||
      !ReadU32Le(bytes, byte_size, cur, ver) || ver != kMspvVersion ||
      !ReadU32Le(bytes, byte_size, cur, wc_total) || wc_total < 5u || wc_total > 1048576u ||
      !ReadU32Le(bytes, byte_size, cur, spv_ver) ||
      !ReadU32Le(bytes, byte_size, cur, spv_gen) ||
      !ReadU32Le(bytes, byte_size, cur, spv_bound) ||
      !ReadU32Le(bytes, byte_size, cur, spv_schema)) {
    return false;
  }

  out_words.reserve(wc_total);
  out_words.push_back(0x07230203u);
  out_words.push_back(spv_ver);
  out_words.push_back(spv_gen);
  out_words.push_back(spv_bound);
  out_words.push_back(spv_schema);

  uint32_t prev_id_delta_base = 0u;
  while (out_words.size() < wc_total && cur < byte_size) {
    uint32_t op = 0, wc = 0;
    if (!ReadVarU32(bytes, byte_size, cur, op) ||
        !ReadVarU32(bytes, byte_size, cur, wc) ||
        wc == 0u || out_words.size() + wc > wc_total) {
      out_words.clear();
      return false;
    }
    out_words.push_back((wc << 16u) | (op & 0xFFFFu));
    for (uint32_t k = 1u; k < wc; ++k) {
      uint32_t tagged = 0;
      if (!ReadVarU32(bytes, byte_size, cur, tagged)) {
        out_words.clear();
        return false;
      }
      uint32_t w = 0u;
      if ((tagged & 1u) != 0u) {
        w = prev_id_delta_base + static_cast<uint32_t>(ZigZagDecode(tagged >> 1u));
      } else {
        w = tagged >> 1u;
      }
      out_words.push_back(w);
      if (w > 0u && w < spv_bound) {
        prev_id_delta_base = w;
      }
    }
  }
  if (out_words.size() != wc_total || cur != byte_size) {
    out_words.clear();
    return false;
  }
  return true;
}

}  // namespace mcla::d3d9_vk
