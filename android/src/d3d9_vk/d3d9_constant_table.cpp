#include "d3d9_constant_table.hpp"

#include "d3d9_types.hpp"

namespace mcla::d3d9_vk {

namespace {

uint16_t ReadBe16(const uint8_t* p, size_t off) {
  return static_cast<uint16_t>((uint16_t(p[off]) << 8) | uint16_t(p[off + 1]));
}

std::string ReadCStrBounded(const uint8_t* base, size_t avail, uint32_t rel_off) {
  if (rel_off == 0 || rel_off >= avail) return {};
  std::string out;
  for (size_t i = rel_off; i < avail && out.size() < 128u; ++i) {
    const unsigned char ch = base[i];
    if (ch == 0) break;
    if (ch < 0x20 || ch > 0x7E) return {};
    out.push_back(static_cast<char>(ch));
  }
  return out;
}

}  // namespace

const ReflectedConstant* ParsedConstantTable::FindSampler(uint16_t reg_index) const {
  for (const auto& c : constants) {
    if (c.reg_set == ConstantRegisterSet::kSampler && reg_index >= c.reg_index &&
        reg_index < uint32_t(c.reg_index) + c.reg_count) {
      return &c;
    }
  }
  return nullptr;
}

const ReflectedConstant* ParsedConstantTable::FindFloat4(uint16_t reg_index) const {
  for (const auto& c : constants) {
    if (c.reg_set == ConstantRegisterSet::kFloat4 && reg_index >= c.reg_index &&
        reg_index < uint32_t(c.reg_index) + c.reg_count) {
      return &c;
    }
  }
  return nullptr;
}

ParsedConstantTable ParseConstantTableBe(const uint8_t* data, size_t size) {
  ParsedConstantTable out{};
  // ConstantTableContainer: u32 container_size + ConstantTable (28 bytes).
  if (!data || size < 32u) return out;
  const uint32_t ct_bytes = ReadBe32(data, 0x00u);
  const uint8_t* ct = data + 4u;
  const size_t ct_avail = size - 4u;
  if (ct_bytes < 28u || ct_bytes > ct_avail) return out;

  const uint32_t hdr_size = ReadBe32(ct, 0x00u);
  const uint32_t creator_off = ReadBe32(ct, 0x04u);
  const uint32_t version = ReadBe32(ct, 0x08u);
  const uint32_t count = ReadBe32(ct, 0x0Cu);
  const uint32_t info_off = ReadBe32(ct, 0x10u);
  const uint32_t flags = ReadBe32(ct, 0x14u);
  const uint32_t target_off = ReadBe32(ct, 0x18u);

  if (hdr_size < 28u || count > 512u) return out;
  if (uint64_t(info_off) + uint64_t(count) * 20u > ct_avail) return out;

  out.valid = true;
  out.version = version;
  out.flags = flags;
  out.creator = ReadCStrBounded(ct, ct_avail, creator_off);
  out.target = ReadCStrBounded(ct, ct_avail, target_off);
  out.constants.reserve(count);

  for (uint32_t i = 0; i < count; ++i) {
    const size_t e = size_t(info_off) + size_t(i) * 20u;
    const uint32_t name_off = ReadBe32(ct, e + 0x00u);
    const uint16_t reg_set = ReadBe16(ct, e + 0x04u);
    const uint16_t reg_idx = ReadBe16(ct, e + 0x06u);
    const uint16_t reg_cnt = ReadBe16(ct, e + 0x08u);
    if (reg_set > 3u) continue;
    out.constants.push_back(ReflectedConstant{
        ReadCStrBounded(ct, ct_avail, name_off),
        static_cast<ConstantRegisterSet>(reg_set),
        reg_idx,
        reg_cnt,
    });
  }
  return out;
}

}  // namespace mcla::d3d9_vk
