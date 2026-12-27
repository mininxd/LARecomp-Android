#include <array>
#include <cstring>

#include "d3d9_shader_container.hpp"

namespace {
inline uint16_t ReadBe16At(const uint8_t* p, size_t off) {
  return static_cast<uint16_t>((uint16_t(p[off]) << 8) | uint16_t(p[off + 1u]));
}
}  // namespace

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

ParsedShaderContainer ParseShaderContainerBe(const uint8_t* data, size_t size) {
  ParsedShaderContainer out{};
  if (!data || size < kXenosShaderContainerHeaderSize) return out;

  const uint32_t flags = ReadBe32(data, 0x00u);
  const uint32_t virt_sz = ReadBe32(data, 0x04u);
  const uint32_t phys_sz = ReadBe32(data, 0x08u);
  const uint32_t ct_off = ReadBe32(data, 0x10u);
  const uint32_t dt_off = ReadBe32(data, 0x14u);
  const uint32_t sh_off = ReadBe32(data, 0x18u);
  const uint32_t f1c = ReadBe32(data, 0x1Cu);
  const uint32_t f20 = ReadBe32(data, 0x20u);

  const uint64_t total = uint64_t(virt_sz) + uint64_t(phys_sz);
  if ((flags & kXenosShaderContainerMagicMask) != kXenosShaderContainerMagic ||
      f1c != 0u || f20 != 0u || total < kXenosShaderContainerHeaderSize || total > size) {
    return out;
  }

  out.valid = true;
  out.flags = flags;
  out.virtual_size = virt_sz;
  out.physical_size = phys_sz;
  out.total_size = static_cast<uint32_t>(total);
  out.constant_table_offset = ct_off;
  out.definition_table_offset = dt_off;
  out.shader_offset = sh_off;
  // Low byte convention in Xenos ShaderContainer: 0x00 = PS, 0x01 = VS (XDK 20xxx).
  out.stage = ((flags & 0xFFu) == 0x01u) ? ShaderStage::kVertex : ShaderStage::kPixel;
  out.hash64 = HashBytes64(data, out.total_size);

  if (uint64_t(sh_off) + 24u <= size) {
    const uint32_t mc_phys_off = ReadBe32(data, sh_off + 0x00u);
    const uint32_t mc_size = ReadBe32(data, sh_off + 0x04u);
    const uint32_t field_c = ReadBe32(data, sh_off + 0x0Cu);
    const uint32_t interp_info = ReadBe32(data, sh_off + 0x14u);
    out.sv_pos_reg = (field_c >> 8) & 0xFFu;
    const uint32_t interp_count = (interp_info >> 5) & 0x1Fu;

    const uint64_t mc_start = uint64_t(virt_sz) + uint64_t(mc_phys_off);
    if (mc_start + mc_size <= total) {
      out.microcode_offset = static_cast<uint32_t>(mc_start);
      out.microcode_bytes = mc_size;
    }

    if (out.stage == ShaderStage::kPixel) {
      if (uint64_t(sh_off) + 32u <= size) {
        out.ps_output_mask = ReadBe32(data, sh_off + 0x1Cu);
        uint32_t base = sh_off + 0x20u;
        for (uint32_t i = 0; i < interp_count && uint64_t(base) + 4u <= total; ++i, base += 4u) {
          const uint32_t word = ReadBe32(data, base);
          out.interpolators.push_back(ParsedInterpolator{
              static_cast<uint8_t>((word >> 4) & 0xFu),
              static_cast<uint8_t>(word & 0xFu),
              static_cast<uint8_t>((word >> 8) & 0xFu),
          });
        }
      }
    } else {
      if (uint64_t(sh_off) + 36u <= size) {
        const uint32_t f18 = ReadBe32(data, sh_off + 0x18u);
        const uint32_t ve_count = ReadBe32(data, sh_off + 0x1Cu);
        out.vertex_element_count = ve_count;
        uint32_t base = sh_off + 0x24u + (f18 + ve_count) * 4u;
        for (uint32_t i = 0; i < interp_count && uint64_t(base) + 4u <= total; ++i, base += 4u) {
          const uint32_t word = ReadBe32(data, base);
          out.interpolators.push_back(ParsedInterpolator{
              static_cast<uint8_t>((word >> 4) & 0xFu),
              static_cast<uint8_t>(word & 0xFu),
              static_cast<uint8_t>((word >> 8) & 0xFu),
          });
        }
      }
    }
  }
  return out;
}

ParsedDefinitionTable ParseDefinitionTableBe(const uint8_t* container_data, size_t container_size,
                                             const ParsedShaderContainer& parsed) {
  ParsedDefinitionTable out{};
  if (!container_data || !parsed.valid || parsed.definition_table_offset == 0u) return out;
  const uint32_t dt_off = parsed.definition_table_offset;
  if (uint64_t(dt_off) + 20u > container_size) return out;

  const uint32_t dt_size = ReadBe32(container_data, dt_off + 0x10u);
  if (dt_size < 20u || uint64_t(dt_off) + dt_size > container_size) return out;

  out.valid = true;
  out.size = dt_size;
  size_t cur = size_t(dt_off) + 0x14u;
  const size_t dt_end = size_t(dt_off) + dt_size;

  // Phase 1: Float4Definition entries until zero dword terminator (XenosRecomp/shader.h).
  while (cur + 4u <= dt_end) {
    const uint32_t word0 = ReadBe32(container_data, cur);
    if (word0 == 0u) {
      cur += 4u;
      break;
    }
    if (cur + 8u > dt_end) break;
    Float4Definition fdef{};
    fdef.reg_index = ReadBe16At(container_data, cur + 0u);
    fdef.count = ReadBe16At(container_data, cur + 2u);
    fdef.physical_offset = ReadBe32(container_data, cur + 4u);
    cur += 8u;
    const uint64_t val_base = uint64_t(parsed.virtual_size) + uint64_t(fdef.physical_offset);
    for (uint32_t i = 0; i < fdef.count; ++i) {
      const uint64_t eoff = val_base + uint64_t(i) * 16u;
      if (eoff + 16u > container_size) break;
      std::array<float, 4> vec{};
      for (int c = 0; c < 4; ++c) {
        const uint32_t bits = ReadBe32(container_data, static_cast<size_t>(eoff + c * 4u));
        std::memcpy(&vec[c], &bits, sizeof(float));
      }
      fdef.values.push_back(vec);
    }
    out.float4_defs.push_back(std::move(fdef));
  }

  // Phase 2: Int4Definition entries until zero dword terminator.
  while (cur + 4u <= dt_end) {
    const uint32_t word0 = ReadBe32(container_data, cur);
    if (word0 == 0u) break;
    Int4Definition idef{};
    idef.reg_index = ReadBe16At(container_data, cur + 0u);
    idef.count = ReadBe16At(container_data, cur + 2u);
    cur += 4u;
    if (cur + uint64_t(idef.count) * 16u > dt_end) break;
    for (uint32_t i = 0; i < idef.count; ++i, cur += 16u) {
      idef.values.push_back({
          static_cast<int32_t>(ReadBe32(container_data, cur + 0u)),
          static_cast<int32_t>(ReadBe32(container_data, cur + 4u)),
          static_cast<int32_t>(ReadBe32(container_data, cur + 8u)),
          static_cast<int32_t>(ReadBe32(container_data, cur + 12u)),
      });
    }
    out.int4_defs.push_back(std::move(idef));
  }
  return out;
}

std::vector<size_t> ScanBufferForShaderContainers(const uint8_t* data, size_t size) {
  std::vector<size_t> offsets;
  if (!data || size < kXenosShaderContainerHeaderSize) return offsets;
  for (size_t i = 0; i + kXenosShaderContainerHeaderSize <= size;) {
    if (data[i] == 0x10 && data[i + 1] == 0x2A && data[i + 2] == 0x11) {
      const ParsedShaderContainer parsed = ParseShaderContainerBe(data + i, size - i);
      if (parsed.valid) {
        offsets.push_back(i);
        i += parsed.total_size;
        continue;
      }
    }
    i += 4u;
  }
  return offsets;
}

}  // namespace mcla::d3d9_vk
