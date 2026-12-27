#pragma once
// Compact lossless SPIR-V 1.3 bytecode compressor/decompressor ("MSPV" v1).
// Inspired by XenosRecomp's smol-v + zstd pipeline so precompiled shader bundles
// embedded in C++ headers stay compact inside Android libmain.so without external deps.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mcla::d3d9_vk {

struct SpirvCodecStats {
  size_t raw_bytes = 0;
  size_t compressed_bytes = 0;
  bool valid = false;
};

// Compresses validated SPIR-V uint32 words into a compact byte stream.
bool CompressSpirvWords(const uint32_t* words, size_t word_count,
                        std::vector<uint8_t>& out_bytes,
                        SpirvCodecStats* out_stats = nullptr);

// Decompresses an "MSPV" byte stream back into exact SPIR-V uint32 words.
bool DecompressSpirvWords(const uint8_t* bytes, size_t byte_size,
                          std::vector<uint32_t>& out_words);

}  // namespace mcla::d3d9_vk
