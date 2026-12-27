#pragma once
// Portable pure-C++ BC1 (DXT1), BC2 (DXT3), BC3 (DXT5), and BC5 (DXN) -> RGBA8 decoder.
// Enables universal Android support on GPUs lacking hardware textureCompressionBC
// (common on midrange/entry ARM Mali and Imagination PowerVR GPUs).

#include <cstdint>

namespace mcla::d3d9_vk {

// Decodes a tightly packed BC1 (DXT1, 8 bytes/4x4 block) image to RGBA8 (width*height*4 bytes).
void DecodeBc1ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba);

// Decodes a tightly packed BC2 (DXT3, 16 bytes/4x4 block) image to RGBA8.
void DecodeBc2ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba);

// Decodes a tightly packed BC3 (DXT5, 16 bytes/4x4 block) image to RGBA8.
void DecodeBc3ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba);

// Decodes a tightly packed BC5 (DXN, 16 bytes/4x4 block, 2-channel normal) image to RGBA8
// (R = ch0, G = ch1, B = 255, A = 255).
void DecodeBc5ToRgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst_rgba);

}  // namespace mcla::d3d9_vk
