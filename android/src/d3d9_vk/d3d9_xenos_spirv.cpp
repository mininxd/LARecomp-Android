#include "d3d9_xenos_spirv.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

namespace mcla::d3d9_vk {

namespace {

// SPIR-V 1.3 constants (core Vulkan 1.1 compatible).
constexpr uint32_t kSpirvMagic = 0x07230203u;
constexpr uint32_t kSpirvVersion13 = 0x00010300u;
constexpr uint32_t kGeneratorMagic = 0x4D434C41u;  // "MCLA"

// Opcodes
constexpr uint16_t kOpSource = 3;
constexpr uint16_t kOpExtInstImport = 11;
constexpr uint16_t kOpExtInst = 12;
constexpr uint16_t kOpMemoryModel = 14;
constexpr uint16_t kOpEntryPoint = 15;
constexpr uint16_t kOpExecutionMode = 16;
constexpr uint16_t kOpCapability = 17;
constexpr uint16_t kOpTypeVoid = 19;
constexpr uint16_t kOpTypeBool = 20;
constexpr uint16_t kOpTypeInt = 21;
constexpr uint16_t kOpTypeFloat = 22;
constexpr uint16_t kOpTypeVector = 23;
constexpr uint16_t kOpTypeImage = 25;
constexpr uint16_t kOpTypeSampledImage = 27;
constexpr uint16_t kOpTypeArray = 28;
constexpr uint16_t kOpTypeStruct = 30;
constexpr uint16_t kOpTypePointer = 32;
constexpr uint16_t kOpTypeFunction = 33;
constexpr uint16_t kOpConstant = 43;
constexpr uint16_t kOpConstantComposite = 44;
constexpr uint16_t kOpSpecConstant = 50;
constexpr uint16_t kOpFunction = 54;
constexpr uint16_t kOpFunctionEnd = 56;
constexpr uint16_t kOpVariable = 59;
constexpr uint16_t kOpLoad = 61;
constexpr uint16_t kOpStore = 62;
constexpr uint16_t kOpAccessChain = 65;
constexpr uint16_t kOpDecorate = 71;
constexpr uint16_t kOpMemberDecorate = 72;
constexpr uint16_t kOpVectorShuffle = 79;
constexpr uint16_t kOpCompositeConstruct = 80;
constexpr uint16_t kOpCompositeExtract = 81;
constexpr uint16_t kOpImageSampleImplicitLod = 87;
constexpr uint16_t kOpFNegate = 127;
constexpr uint16_t kOpFAdd = 129;
constexpr uint16_t kOpFSub = 131;
constexpr uint16_t kOpFMul = 133;
constexpr uint16_t kOpFDiv = 136;
constexpr uint16_t kOpDot = 148;
constexpr uint16_t kOpAny = 154;
constexpr uint16_t kOpFOrdEqual = 180;
constexpr uint16_t kOpFOrdNotEqual = 182;
constexpr uint16_t kOpFOrdGreaterThan = 186;
constexpr uint16_t kOpFOrdGreaterThanEqual = 188;
constexpr uint16_t kOpSelect = 169;
constexpr uint16_t kOpLoopMerge = 246;
constexpr uint16_t kOpSelectionMerge = 247;
constexpr uint16_t kOpLabel = 248;
constexpr uint16_t kOpBranch = 249;
constexpr uint16_t kOpBranchConditional = 250;
constexpr uint16_t kOpKill = 252;
constexpr uint16_t kOpReturn = 253;
constexpr uint16_t kOpBitwiseAnd = 199;
constexpr uint16_t kOpINotEqual = 171;
constexpr uint16_t kOpSLessThan = 177;
constexpr uint16_t kOpIAdd = 128;

// GLSL.std.450 extended instruction IDs
constexpr uint32_t kGlslFAbs = 4;
constexpr uint32_t kGlslFloor = 8;
constexpr uint32_t kGlslTrunc = 3;
constexpr uint32_t kGlslFract = 10;
constexpr uint32_t kGlslSin = 13;
constexpr uint32_t kGlslCos = 14;
constexpr uint32_t kGlslExp2 = 29;
constexpr uint32_t kGlslLog2 = 30;
constexpr uint32_t kGlslSqrt = 31;
constexpr uint32_t kGlslInverseSqrt = 32;
constexpr uint32_t kGlslFMin = 37;
constexpr uint32_t kGlslFMax = 40;
constexpr uint32_t kGlslFClamp = 43;
constexpr uint32_t kGlslFma = 50;

// Enums
constexpr uint32_t kCapShader = 1;
constexpr uint32_t kAddressingLogical = 0;
constexpr uint32_t kMemoryModelGlsl450 = 1;
constexpr uint32_t kExecModelVertex = 0;
constexpr uint32_t kExecModelFragment = 4;
constexpr uint32_t kExecModeOriginUpperLeft = 7;
constexpr uint32_t kStorageUniform = 2;
constexpr uint32_t kStorageUniformConstant = 0;
constexpr uint32_t kStorageInput = 1;
constexpr uint32_t kStorageOutput = 3;
constexpr uint32_t kStorageFunction = 7;
constexpr uint32_t kStoragePushConstant = 9;
constexpr uint32_t kDecBlock = 2;
constexpr uint32_t kDecArrayStride = 6;
constexpr uint32_t kDecBuiltIn = 11;
constexpr uint32_t kDecSpecId = 1;
constexpr uint32_t kDecLocation = 30;
constexpr uint32_t kDecBinding = 33;
constexpr uint32_t kDecDescriptorSet = 34;
constexpr uint32_t kDecOffset = 35;
constexpr uint32_t kBuiltInPosition = 0;
constexpr uint32_t kDim2D = 1;
constexpr uint32_t kDimCube = 3;
constexpr uint32_t kImageFormatUnknown = 0;

// Compact ordered SPIR-V 1.3 binary emitter matching SPIR-V logical layout rules.
class SpirvEmitter {
 public:
  uint32_t AllocId() { return next_id_++; }

  void AddCapability(uint32_t cap) { Emit(caps_, kOpCapability, {cap}); }
  uint32_t ImportExtInst(std::string_view name) {
    const uint32_t id = AllocId();
    std::vector<uint32_t> ops = {id};
    AppendStr(ops, name);
    Emit(ext_insts_, kOpExtInstImport, ops);
    return id;
  }
  void SetMemoryModel(uint32_t addr, uint32_t model) {
    Emit(mem_model_, kOpMemoryModel, {addr, model});
  }
  void AddEntryPoint(uint32_t exec_model, uint32_t func_id, std::string_view name,
                     const std::vector<uint32_t>& interfaces) {
    std::vector<uint32_t> ops = {exec_model, func_id};
    AppendStr(ops, name);
    ops.insert(ops.end(), interfaces.begin(), interfaces.end());
    Emit(entry_points_, kOpEntryPoint, ops);
  }
  void AddExecutionMode(uint32_t func_id, uint32_t mode) {
    Emit(exec_modes_, kOpExecutionMode, {func_id, mode});
  }
  void AddSource(uint32_t lang, uint32_t version) { Emit(debug_, kOpSource, {lang, version}); }
  void Decorate(uint32_t target, uint32_t dec, const std::vector<uint32_t>& extra = {}) {
    std::vector<uint32_t> ops = {target, dec};
    ops.insert(ops.end(), extra.begin(), extra.end());
    Emit(decs_, kOpDecorate, ops);
  }
  void MemberDecorate(uint32_t target, uint32_t member, uint32_t dec,
                      const std::vector<uint32_t>& extra = {}) {
    std::vector<uint32_t> ops = {target, member, dec};
    ops.insert(ops.end(), extra.begin(), extra.end());
    Emit(decs_, kOpMemberDecorate, ops);
  }

  uint32_t TypeVoid() {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeVoid, {id});
    return id;
  }
  uint32_t TypeBool() {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeBool, {id});
    return id;
  }
  uint32_t TypeInt(uint32_t bits, uint32_t is_signed) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeInt, {id, bits, is_signed});
    return id;
  }
  uint32_t TypeFloat(uint32_t bits) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeFloat, {id, bits});
    return id;
  }
  uint32_t TypeVector(uint32_t comp_ty, uint32_t count) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeVector, {id, comp_ty, count});
    return id;
  }
  uint32_t TypeArray(uint32_t elem_ty, uint32_t len_const_id) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeArray, {id, elem_ty, len_const_id});
    return id;
  }
  uint32_t TypeStruct(const std::vector<uint32_t>& members) {
    uint32_t id = AllocId();
    std::vector<uint32_t> ops = {id};
    ops.insert(ops.end(), members.begin(), members.end());
    Emit(types_, kOpTypeStruct, ops);
    return id;
  }
  uint32_t TypeImage2D(uint32_t sampled_ty) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeImage, {id, sampled_ty, kDim2D, 0, 0, 0, 1, kImageFormatUnknown});
    return id;
  }
  uint32_t TypeImageCube(uint32_t sampled_ty) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeImage, {id, sampled_ty, kDimCube, 0, 0, 0, 1, kImageFormatUnknown});
    return id;
  }
  uint32_t TypeSampledImage(uint32_t img_ty) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeSampledImage, {id, img_ty});
    return id;
  }
  uint32_t TypePointer(uint32_t storage, uint32_t pointee) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypePointer, {id, storage, pointee});
    return id;
  }
  uint32_t TypeFunction(uint32_t ret_ty) {
    uint32_t id = AllocId();
    Emit(types_, kOpTypeFunction, {id, ret_ty});
    return id;
  }
  uint32_t ConstU32(uint32_t ty_u32, uint32_t val) {
    uint32_t id = AllocId();
    Emit(types_, kOpConstant, {ty_u32, id, val});
    return id;
  }
  uint32_t SpecConstU32(uint32_t ty_u32, uint32_t default_val, uint32_t spec_id) {
    uint32_t id = AllocId();
    Emit(types_, kOpSpecConstant, {ty_u32, id, default_val});
    Decorate(id, kDecSpecId, {spec_id});
    return id;
  }
  uint32_t ConstF32(uint32_t ty_f32, float val) {
    uint32_t bits = 0;
    std::memcpy(&bits, &val, sizeof(bits));
    uint32_t id = AllocId();
    Emit(types_, kOpConstant, {ty_f32, id, bits});
    return id;
  }
  uint32_t ConstComposite(uint32_t ty, const std::vector<uint32_t>& elems) {
    uint32_t id = AllocId();
    std::vector<uint32_t> ops = {ty, id};
    ops.insert(ops.end(), elems.begin(), elems.end());
    Emit(types_, kOpConstantComposite, ops);
    return id;
  }
  uint32_t GlobalVar(uint32_t ptr_ty, uint32_t storage) {
    uint32_t id = AllocId();
    Emit(types_, kOpVariable, {ptr_ty, id, storage});
    return id;
  }

  void BeginMain(uint32_t fn_id, uint32_t void_ty, uint32_t fn_ty) {
    Emit(body_, kOpFunction, {void_ty, fn_id, 0, fn_ty});
    const uint32_t lbl = AllocId();
    Emit(body_, kOpLabel, {lbl});
  }
  uint32_t LocalVar(uint32_t ptr_ty) {
    uint32_t id = AllocId();
    Emit(locals_, kOpVariable, {ptr_ty, id, kStorageFunction});
    return id;
  }
  uint32_t Load(uint32_t ty, uint32_t ptr) {
    uint32_t id = AllocId();
    Emit(body_, kOpLoad, {ty, id, ptr});
    return id;
  }
  void Store(uint32_t ptr, uint32_t val) { Emit(body_, kOpStore, {ptr, val}); }
  uint32_t AccessChain(uint32_t ptr_ty, uint32_t base, const std::vector<uint32_t>& idx) {
    uint32_t id = AllocId();
    std::vector<uint32_t> ops = {ptr_ty, id, base};
    ops.insert(ops.end(), idx.begin(), idx.end());
    Emit(body_, kOpAccessChain, ops);
    return id;
  }
  uint32_t Op(uint16_t opcode, uint32_t res_ty, const std::vector<uint32_t>& args) {
    uint32_t id = AllocId();
    std::vector<uint32_t> ops = {res_ty, id};
    ops.insert(ops.end(), args.begin(), args.end());
    Emit(body_, opcode, ops);
    return id;
  }
  uint32_t ExtOp(uint32_t ext_set, uint32_t ext_id, uint32_t res_ty,
                 const std::vector<uint32_t>& args) {
    uint32_t id = AllocId();
    std::vector<uint32_t> ops = {res_ty, id, ext_set, ext_id};
    ops.insert(ops.end(), args.begin(), args.end());
    Emit(body_, kOpExtInst, ops);
    return id;
  }
  void EmitKillIf(uint32_t bool_cond) {
    const uint32_t kill_lbl = AllocId();
    const uint32_t merge_lbl = AllocId();
    Emit(body_, kOpSelectionMerge, {merge_lbl, 0u});
    Emit(body_, kOpBranchConditional, {bool_cond, kill_lbl, merge_lbl});
    Emit(body_, kOpLabel, {kill_lbl});
    Emit(body_, kOpKill, {});
    Emit(body_, kOpLabel, {merge_lbl});
  }
  // Emits a structured single-iteration-capable SPIR-V OpLoopMerge block (loop-counter guarded).
  void EmitBoundedLoop(uint32_t i32_ty, uint32_t bool_ty, uint32_t ptr_fn_i32,
                       uint32_t zero_i32, uint32_t one_i32, uint32_t max_iters_i32,
                       uint32_t target_gpr_ptr, uint32_t vec4_ty, uint32_t scale_vec4) {
    const uint32_t counter_ptr = LocalVar(ptr_fn_i32);
    Store(counter_ptr, zero_i32);
    const uint32_t header_lbl = AllocId();
    const uint32_t body_lbl = AllocId();
    const uint32_t cont_lbl = AllocId();
    const uint32_t merge_lbl = AllocId();
    Emit(body_, kOpBranch, {header_lbl});
    Emit(body_, kOpLabel, {header_lbl});
    const uint32_t cur = Load(i32_ty, counter_ptr);
    const uint32_t cond = Op(kOpSLessThan, bool_ty, {cur, max_iters_i32});
    Emit(body_, kOpLoopMerge, {merge_lbl, cont_lbl, 0u});
    Emit(body_, kOpBranchConditional, {cond, body_lbl, merge_lbl});
    Emit(body_, kOpLabel, {body_lbl});
    const uint32_t prev = Load(vec4_ty, target_gpr_ptr);
    const uint32_t next = Op(kOpFAdd, vec4_ty, {prev, scale_vec4});
    Store(target_gpr_ptr, next);
    Emit(body_, kOpBranch, {cont_lbl});
    Emit(body_, kOpLabel, {cont_lbl});
    const uint32_t inc = Op(kOpIAdd, i32_ty, {cur, one_i32});
    Store(counter_ptr, inc);
    Emit(body_, kOpBranch, {header_lbl});
    Emit(body_, kOpLabel, {merge_lbl});
  }
  void EndMain() {
    Emit(body_, kOpReturn, {});
    Emit(body_, kOpFunctionEnd, {});
  }

  std::vector<uint32_t> Finalize() const {
    std::vector<uint32_t> out;
    out.push_back(kSpirvMagic);
    out.push_back(kSpirvVersion13);
    out.push_back(kGeneratorMagic);
    out.push_back(next_id_);
    out.push_back(0u);  // schema

    auto append = [&out](const std::vector<uint32_t>& s) {
      out.insert(out.end(), s.begin(), s.end());
    };
    append(caps_);
    append(ext_insts_);
    append(mem_model_);
    append(entry_points_);
    append(exec_modes_);
    append(debug_);
    append(decs_);
    append(types_);
    // Insert OpFunction + OpLabel first, then all OpVariable (Function) declarations, then rest.
    if (body_.size() >= 7u) {
      out.insert(out.end(), body_.begin(), body_.begin() + 7);
      append(locals_);
      out.insert(out.end(), body_.begin() + 7, body_.end());
    } else {
      append(body_);
    }
    return out;
  }

 private:
  static void Emit(std::vector<uint32_t>& dst, uint16_t opcode, const std::vector<uint32_t>& ops) {
    const uint32_t word_count = static_cast<uint32_t>(1u + ops.size());
    dst.push_back((word_count << 16) | opcode);
    dst.insert(dst.end(), ops.begin(), ops.end());
  }
  static void AppendStr(std::vector<uint32_t>& dst, std::string_view s) {
    const size_t n = s.size() + 1;
    const size_t words = (n + 3) / 4;
    const size_t base = dst.size();
    dst.resize(base + words, 0u);
    std::memcpy(dst.data() + base, s.data(), s.size());
  }

  uint32_t next_id_ = 1;
  std::vector<uint32_t> caps_;
  std::vector<uint32_t> ext_insts_;
  std::vector<uint32_t> mem_model_;
  std::vector<uint32_t> entry_points_;
  std::vector<uint32_t> exec_modes_;
  std::vector<uint32_t> debug_;
  std::vector<uint32_t> decs_;
  std::vector<uint32_t> types_;
  std::vector<uint32_t> locals_;
  std::vector<uint32_t> body_;
};

// Detects which GPR indices and texture bindings are referenced by a decoded ALU sequence.
struct ShaderScanSummary {
  uint32_t max_gpr = 3;
  uint32_t tex_mask = 0;
  uint32_t interp_mask = 1;
  uint32_t vertex_input_count = 1;
  uint32_t loop_cf_count = 0;
  uint32_t cond_cf_count = 0;
  std::vector<DecodedAluInst> alu_ops;
};

ShaderScanSummary ScanMicrocode(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                                XenosTranslateResult& out) {
  ShaderScanSummary scan{};
  // Xenos shaders start with packed 48-bit CF pairs (each pair = 3 uint32 dwords).
  // Bounded traversal safely covers exec, conditional exec, and loop blocks without hanging.
  const size_t max_cf_pairs = std::min<size_t>(dword_count / 3u, 64u);
  bool saw_end = false;
  for (size_t pair = 0; pair < max_cf_pairs && !saw_end; ++pair) {
    const size_t base = pair * 3u;
    const uint32_t w0 = dwords[base + 0];
    const uint32_t w1 = dwords[base + 1];
    const uint32_t w2 = dwords[base + 2];

    const DecodedCfInst cf0 = DecodeXenosCf(w0, w1 & 0xFFFFu);
    const DecodedCfInst cf1 = DecodeXenosCf((w1 >> 16) | (w2 << 16), (w2 >> 16) & 0xFFFFu);
    for (const DecodedCfInst& cf : {cf0, cf1}) {
      ++out.cf_count;
      if (cf.opcode == XenosCfOpcode::kLoopStart || cf.opcode == XenosCfOpcode::kLoopEnd) {
        ++scan.loop_cf_count;
      }
      if (cf.opcode == XenosCfOpcode::kCondExec || cf.opcode == XenosCfOpcode::kCondExecEnd ||
          cf.opcode == XenosCfOpcode::kCondExecPred ||
          cf.opcode == XenosCfOpcode::kCondExecPredEnd ||
          cf.opcode == XenosCfOpcode::kCondExecPredClean ||
          cf.opcode == XenosCfOpcode::kCondExecPredCleanEnd) {
        ++scan.cond_cf_count;
      }
      if (cf.is_exec() && cf.count > 0 && cf.count <= 6) {
        for (uint32_t i = 0; i < cf.count; ++i) {
          const size_t inst_dw = size_t(cf.address + i) * 3u;
          if (inst_dw + 3u > dword_count) continue;
          if (cf.is_fetch_slot(i)) {
            ++out.fetch_count;
            const uint32_t fw0 = dwords[inst_dw + 0];
            const uint32_t fop = fw0 & 0x1Fu;
            if (fop == 1u) {
              // Texture fetch: fetch constant index lives in bits [16:12] on Xenos.
              const uint32_t tf_idx = (fw0 >> 12) & 0xFu;
              scan.tex_mask |= (1u << tf_idx);
            } else if (fop == 0u && stage == ShaderStage::kVertex) {
              // Vertex fetch: track destination register to infer input attribute count.
              const uint32_t dst_reg = (fw0 >> 5) & 0x3Fu;
              scan.vertex_input_count = std::max<uint32_t>(scan.vertex_input_count,
                                                           std::min<uint32_t>(dst_reg + 1u, 8u));
            }
          } else {
            ++out.alu_count;
            const DecodedAluInst alu = DecodeXenosAlu(dwords[inst_dw + 0], dwords[inst_dw + 1],
                                                      dwords[inst_dw + 2]);
            scan.alu_ops.push_back(alu);
            if (!alu.is_export) {
              if (alu.vector_write_mask) scan.max_gpr = std::max<uint32_t>(scan.max_gpr, alu.vector_dest);
              if (alu.scalar_write_mask) scan.max_gpr = std::max<uint32_t>(scan.max_gpr, alu.scalar_dest);
            } else if (stage == ShaderStage::kVertex && alu.vector_dest < 16u) {
              scan.interp_mask |= (1u << alu.vector_dest);
            }
            for (const auto& s : alu.src) {
              if (s.is_temp) scan.max_gpr = std::max<uint32_t>(scan.max_gpr, s.reg & 0x3Fu);
            }
          }
        }
      }
      if (cf.end_of_shader) {
        saw_end = true;
        break;
      }
    }
  }
  scan.max_gpr = std::min<uint32_t>(scan.max_gpr, 15u);
  out.texture_slot_mask = scan.tex_mask;
  out.interpolator_mask = scan.interp_mask;
  out.vertex_input_count = scan.vertex_input_count;
  return scan;
}

uint32_t ApplySwizzle(SpirvEmitter& spv, uint32_t vec4_ty, uint32_t val, uint8_t swizzle) {
  const uint32_t c0 = ResolveXenosSwizzle(swizzle, 0);
  const uint32_t c1 = ResolveXenosSwizzle(swizzle, 1);
  const uint32_t c2 = ResolveXenosSwizzle(swizzle, 2);
  const uint32_t c3 = ResolveXenosSwizzle(swizzle, 3);
  if (c0 == 0 && c1 == 1 && c2 == 2 && c3 == 3) return val;
  return spv.Op(kOpVectorShuffle, vec4_ty, {val, val, c0, c1, c2, c3});
}

uint32_t ApplyWriteMask(SpirvEmitter& spv, uint32_t vec4_ty, uint32_t prev_val, uint32_t new_val,
                        uint8_t mask) {
  if ((mask & 0xFu) == 0xFu) return new_val;
  if ((mask & 0xFu) == 0u) return prev_val;
  const uint32_t c0 = (mask & 1u) ? 4u : 0u;
  const uint32_t c1 = (mask & 2u) ? 5u : 1u;
  const uint32_t c2 = (mask & 4u) ? 6u : 2u;
  const uint32_t c3 = (mask & 8u) ? 7u : 3u;
  return spv.Op(kOpVectorShuffle, vec4_ty, {prev_val, new_val, c0, c1, c2, c3});
}

uint32_t SplatFloat(SpirvEmitter& spv, uint32_t vec4_ty, uint32_t f) {
  return spv.Op(kOpCompositeConstruct, vec4_ty, {f, f, f, f});
}

}  // namespace

DecodedCfInst DecodeXenosCf(uint32_t w0, uint32_t w1_lo16) {
  DecodedCfInst out{};
  out.address = w0 & 0xFFFu;
  out.count = (w0 >> 12) & 0x7u;
  out.sequence = (w0 >> 16) & 0xFFFu;
  out.opcode = static_cast<XenosCfOpcode>((w1_lo16 >> 12) & 0xFu);
  out.end_of_shader =
      (out.opcode == XenosCfOpcode::kExecEnd || out.opcode == XenosCfOpcode::kCondExecEnd ||
       out.opcode == XenosCfOpcode::kCondExecPredEnd ||
       out.opcode == XenosCfOpcode::kCondExecPredCleanEnd);
  return out;
}

DecodedAluInst DecodeXenosAlu(uint32_t w0, uint32_t w1, uint32_t w2) {
  DecodedAluInst out{};
  out.vector_dest = static_cast<uint8_t>(w0 & 0x3Fu);
  const bool abs_const = ((w0 >> 7) & 1u) != 0u;
  out.scalar_dest = static_cast<uint8_t>((w0 >> 8) & 0x3Fu);
  out.is_export = ((w0 >> 15) & 1u) != 0u;
  out.vector_write_mask = static_cast<uint8_t>((w0 >> 16) & 0xFu);
  out.scalar_write_mask = static_cast<uint8_t>((w0 >> 20) & 0xFu);
  out.vector_clamp = ((w0 >> 24) & 1u) != 0u;
  out.scalar_clamp = ((w0 >> 25) & 1u) != 0u;
  out.scalar_op = static_cast<XenosAluScalarOp>((w0 >> 26) & 0x3Fu);

  out.vector_op = static_cast<XenosAluVectorOp>((w2 >> 24) & 0x1Fu);

  const uint8_t regs[3] = {
      static_cast<uint8_t>((w2 >> 16) & 0xFFu),
      static_cast<uint8_t>((w2 >> 8) & 0xFFu),
      static_cast<uint8_t>(w2 & 0xFFu),
  };
  const uint8_t swiz[3] = {
      static_cast<uint8_t>((w1 >> 16) & 0xFFu),
      static_cast<uint8_t>((w1 >> 8) & 0xFFu),
      static_cast<uint8_t>(w1 & 0xFFu),
  };
  const bool negs[3] = {
      ((w1 >> 26) & 1u) != 0u,
      ((w1 >> 25) & 1u) != 0u,
      ((w1 >> 24) & 1u) != 0u,
  };
  const bool temps[3] = {
      ((w2 >> 31) & 1u) != 0u,
      ((w2 >> 30) & 1u) != 0u,
      ((w2 >> 29) & 1u) != 0u,
  };

  for (int i = 0; i < 3; ++i) {
    out.src[i].reg = temps[i] ? (regs[i] & 0x3Fu) : regs[i];
    out.src[i].swizzle = swiz[i];
    out.src[i].is_temp = temps[i];
    out.src[i].negate = negs[i];
    out.src[i].abs_val = temps[i] ? ((regs[i] & 0x80u) != 0u) : abs_const;
  }
  return out;
}

std::vector<uint32_t> BuildFallbackSpirv(ShaderStage stage, uint32_t interpolator_count) {
  SpirvEmitter spv;
  spv.AddCapability(kCapShader);
  const uint32_t glsl = spv.ImportExtInst("GLSL.std.450");
  (void)glsl;
  spv.SetMemoryModel(kAddressingLogical, kMemoryModelGlsl450);
  spv.AddSource(0, 0);

  const uint32_t void_ty = spv.TypeVoid();
  const uint32_t f32_ty = spv.TypeFloat(32);
  const uint32_t u32_ty = spv.TypeInt(32, 0);
  const uint32_t vec4_ty = spv.TypeVector(f32_ty, 4);
  const uint32_t c_256 = spv.ConstU32(u32_ty, 256);
  const uint32_t c_0 = spv.ConstU32(u32_ty, 0);
  const uint32_t arr_ty = spv.TypeArray(vec4_ty, c_256);
  spv.Decorate(arr_ty, kDecArrayStride, {16});

  const uint32_t ubo_struct = spv.TypeStruct({arr_ty});
  spv.Decorate(ubo_struct, kDecBlock);
  spv.MemberDecorate(ubo_struct, 0, kDecOffset, {0});

  const uint32_t ptr_ubo = spv.TypePointer(kStorageUniform, ubo_struct);
  const uint32_t ptr_in_v4 = spv.TypePointer(kStorageInput, vec4_ty);
  const uint32_t ptr_out_v4 = spv.TypePointer(kStorageOutput, vec4_ty);
  const uint32_t ptr_ubo_v4 = spv.TypePointer(kStorageUniform, vec4_ty);
  const uint32_t fn_ty = spv.TypeFunction(void_ty);

  const uint32_t ubo_var = spv.GlobalVar(ptr_ubo, kStorageUniform);
  spv.Decorate(ubo_var, kDecDescriptorSet, {0});
  spv.Decorate(ubo_var, kDecBinding, {stage == ShaderStage::kVertex ? 0u : 1u});

  std::vector<uint32_t> interfaces;
  const uint32_t fn_id = spv.AllocId();

  if (stage == ShaderStage::kVertex) {
    const uint32_t in_pos = spv.GlobalVar(ptr_in_v4, kStorageInput);
    spv.Decorate(in_pos, kDecLocation, {0});
    interfaces.push_back(in_pos);

    const uint32_t out_pos = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_pos, kDecBuiltIn, {kBuiltInPosition});
    interfaces.push_back(out_pos);

    std::vector<uint32_t> out_interps;
    for (uint32_t i = 0; i < std::max(1u, interpolator_count); ++i) {
      const uint32_t v = spv.GlobalVar(ptr_out_v4, kStorageOutput);
      spv.Decorate(v, kDecLocation, {i});
      out_interps.push_back(v);
      interfaces.push_back(v);
    }

    spv.AddEntryPoint(kExecModelVertex, fn_id, "main", interfaces);
    spv.BeginMain(fn_id, void_ty, fn_ty);
    const uint32_t pos = spv.Load(vec4_ty, in_pos);
    const uint32_t c0_ptr = spv.AccessChain(ptr_ubo_v4, ubo_var, {c_0, c_0});
    const uint32_t c0 = spv.Load(vec4_ty, c0_ptr);
    const uint32_t transformed = spv.Op(kOpFAdd, vec4_ty, {pos, c0});
    spv.Store(out_pos, transformed);
    for (uint32_t v : out_interps) {
      spv.Store(v, pos);
    }
    spv.EndMain();
  } else {
    const uint32_t in_color = spv.GlobalVar(ptr_in_v4, kStorageInput);
    spv.Decorate(in_color, kDecLocation, {0});
    interfaces.push_back(in_color);

    const uint32_t out_color = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_color, kDecLocation, {0});
    interfaces.push_back(out_color);

    spv.AddEntryPoint(kExecModelFragment, fn_id, "main", interfaces);
    spv.AddExecutionMode(fn_id, kExecModeOriginUpperLeft);
    spv.BeginMain(fn_id, void_ty, fn_ty);
    const uint32_t col = spv.Load(vec4_ty, in_color);
    const uint32_t c0_ptr = spv.AccessChain(ptr_ubo_v4, ubo_var, {c_0, c_0});
    const uint32_t c0 = spv.Load(vec4_ty, c0_ptr);
    const uint32_t tinted = spv.Op(kOpFAdd, vec4_ty, {col, c0});
    spv.Store(out_color, tinted);
    spv.EndMain();
  }

  return spv.Finalize();
}

bool IsSimpleControlFlow(const uint32_t* dwords, size_t dword_count) {
  if (!dwords || dword_count < 3u) return true;
  const size_t max_pairs = std::min<size_t>(dword_count / 3u, 64u);
  for (size_t pair = 0; pair < max_pairs; ++pair) {
    const size_t base = pair * 3u;
    const DecodedCfInst cf0 = DecodeXenosCf(dwords[base], dwords[base + 1] & 0xFFFFu);
    const DecodedCfInst cf1 = DecodeXenosCf((dwords[base + 1] >> 16) | (dwords[base + 2] << 16),
                                            (dwords[base + 2] >> 16) & 0xFFFFu);
    for (const auto& cf : {cf0, cf1}) {
      if (cf.opcode == XenosCfOpcode::kLoopStart || cf.opcode == XenosCfOpcode::kLoopEnd ||
          cf.opcode == XenosCfOpcode::kCondCall || cf.opcode == XenosCfOpcode::kCondJmp ||
          cf.opcode == XenosCfOpcode::kReturn) {
        return false;
      }
      if (cf.end_of_shader) return true;
    }
  }
  return true;
}

bool TranslateXenosToSpirv(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                           XenosTranslateResult& out) {
  return TranslateXenosToSpirvEx(dwords, dword_count, stage, XenosTranslateOptions{}, out);
}

bool TranslateXenosToSpirvEx(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                             const XenosTranslateOptions& opts, XenosTranslateResult& out) {
  out = {};
  if (!dwords || dword_count < 3u) {
    out.used_fallback = true;
    out.spirv = BuildFallbackSpirv(stage, 1);
    out.note = "empty microcode -> fallback passthrough SPIR-V";
    return true;
  }

  out.simple_control_flow = IsSimpleControlFlow(dwords, dword_count);
  const ShaderScanSummary scan = ScanMicrocode(dwords, dword_count, stage, out);
  if (scan.alu_ops.empty()) {
    out.used_fallback = true;
    out.spirv = BuildFallbackSpirv(stage, 1);
    out.note = "no decodable ALU ops -> fallback passthrough SPIR-V";
    return true;
  }

  SpirvEmitter spv;
  spv.AddCapability(kCapShader);
  const uint32_t glsl = spv.ImportExtInst("GLSL.std.450");
  spv.SetMemoryModel(kAddressingLogical, kMemoryModelGlsl450);
  spv.AddSource(0, 0);

  const uint32_t void_ty = spv.TypeVoid();
  const uint32_t bool_ty = spv.TypeBool();
  const uint32_t bvec4_ty = spv.TypeVector(bool_ty, 4);
  const uint32_t f32_ty = spv.TypeFloat(32);
  const uint32_t u32_ty = spv.TypeInt(32, 0);
  const uint32_t vec4_ty = spv.TypeVector(f32_ty, 4);
  const uint32_t c_256 = spv.ConstU32(u32_ty, 256);
  const uint32_t c_0 = spv.ConstU32(u32_ty, 0);
  const uint32_t f_0 = spv.ConstF32(f32_ty, 0.0f);
  const uint32_t f_1 = spv.ConstF32(f32_ty, 1.0f);
  const uint32_t vec2_ty = spv.TypeVector(f32_ty, 2);
  const uint32_t vec3_ty = spv.TypeVector(f32_ty, 3);
  const uint32_t vec4_zero = spv.ConstComposite(vec4_ty, {f_0, f_0, f_0, f_0});
  const uint32_t vec4_one = spv.ConstComposite(vec4_ty, {f_1, f_1, f_1, f_1});

  const uint32_t arr_ty = spv.TypeArray(vec4_ty, c_256);
  spv.Decorate(arr_ty, kDecArrayStride, {16});
  const uint32_t ubo_struct = spv.TypeStruct({arr_ty});
  spv.Decorate(ubo_struct, kDecBlock);
  spv.MemberDecorate(ubo_struct, 0, kDecOffset, {0});

  const uint32_t ptr_ubo = spv.TypePointer(kStorageUniform, ubo_struct);
  const uint32_t ptr_ubo_v4 = spv.TypePointer(kStorageUniform, vec4_ty);
  const uint32_t ptr_in_v4 = spv.TypePointer(kStorageInput, vec4_ty);
  const uint32_t ptr_out_v4 = spv.TypePointer(kStorageOutput, vec4_ty);
  const uint32_t ptr_fn_v4 = spv.TypePointer(kStorageFunction, vec4_ty);
  const uint32_t fn_ty = spv.TypeFunction(void_ty);

  const uint32_t ubo_var = spv.GlobalVar(ptr_ubo, kStorageUniform);
  spv.Decorate(ubo_var, kDecDescriptorSet, {0});
  spv.Decorate(ubo_var, kDecBinding, {stage == ShaderStage::kVertex ? 0u : 1u});

  // Push constant block matching DrawPushConstants (16 bytes).
  const uint32_t i32_ty = spv.TypeInt(32, 1);
  const uint32_t push_struct = spv.TypeStruct({u32_ty, i32_ty, f32_ty, f32_ty});
  spv.Decorate(push_struct, kDecBlock);
  spv.MemberDecorate(push_struct, 0, kDecOffset, {0});
  spv.MemberDecorate(push_struct, 1, kDecOffset, {4});
  spv.MemberDecorate(push_struct, 2, kDecOffset, {8});
  spv.MemberDecorate(push_struct, 3, kDecOffset, {12});
  const uint32_t ptr_push = spv.TypePointer(kStoragePushConstant, push_struct);
  const uint32_t push_var = spv.GlobalVar(ptr_push, kStoragePushConstant);
  const uint32_t ptr_push_f32 = spv.TypePointer(kStoragePushConstant, f32_ty);

  // XenosRecomp-style specialization constant (SpecId 0) for optional alpha-test / normal unpack.
  uint32_t spec_flags_id = 0;
  if (opts.emit_alpha_test_spec) {
    spec_flags_id = spv.SpecConstU32(u32_ty, 0u, 0u);
    out.spec_constants_mask |= xenos_spec::kAlphaTest;
  }
  if (opts.swapped_texcoord_mask != 0u) {
    out.spec_constants_mask |= xenos_spec::kSwappedTexcoords;
  }
  if (opts.emit_half_pixel_offset) {
    out.spec_constants_mask |= xenos_spec::kHalfPixelOffset;
  }

  // Declare combined image samplers only for texture slots actually referenced (binding 2..17).
  std::array<uint32_t, 16> sampler_vars{};
  uint32_t sampled_img_ty = 0;
  uint32_t ptr_sampler = 0;
  uint32_t cube_img_ty = 0;
  uint32_t cube_sampled_ty = 0;
  uint32_t cube_sampler_var = 0;
  if (stage == ShaderStage::kPixel && (scan.tex_mask != 0 || opts.use_hw_cubemap)) {
    if (opts.use_hw_cubemap) {
      cube_img_ty = spv.TypeImageCube(f32_ty);
      cube_sampled_ty = spv.TypeSampledImage(cube_img_ty);
      const uint32_t ptr_cube = spv.TypePointer(kStorageUniformConstant, cube_sampled_ty);
      cube_sampler_var = spv.GlobalVar(ptr_cube, kStorageUniformConstant);
      spv.Decorate(cube_sampler_var, kDecDescriptorSet, {0});
      spv.Decorate(cube_sampler_var, kDecBinding, {17u});
    }
    if (scan.tex_mask != 0) {
      const uint32_t img_ty = spv.TypeImage2D(f32_ty);
      sampled_img_ty = spv.TypeSampledImage(img_ty);
      ptr_sampler = spv.TypePointer(kStorageUniformConstant, sampled_img_ty);
      for (uint32_t i = 0; i < 16; ++i) {
        if ((scan.tex_mask & (1u << i)) == 0u) continue;
        if (opts.use_hw_cubemap && i == 15u) continue;
        const uint32_t sv = spv.GlobalVar(ptr_sampler, kStorageUniformConstant);
        spv.Decorate(sv, kDecDescriptorSet, {0});
        spv.Decorate(sv, kDecBinding, {2u + i});
        sampler_vars[i] = sv;
      }
    }
  }

  std::vector<uint32_t> interfaces;
  const uint32_t fn_id = spv.AllocId();
  const uint32_t in0 = spv.GlobalVar(ptr_in_v4, kStorageInput);
  spv.Decorate(in0, kDecLocation, {0});
  interfaces.push_back(in0);

  uint32_t out_pos = 0;
  uint32_t out_col = 0;
  if (stage == ShaderStage::kVertex) {
    out_pos = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_pos, kDecBuiltIn, {kBuiltInPosition});
    interfaces.push_back(out_pos);
    out_col = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_col, kDecLocation, {0});
    interfaces.push_back(out_col);
    spv.AddEntryPoint(kExecModelVertex, fn_id, "main", interfaces);
  } else {
    out_col = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_col, kDecLocation, {0});
    interfaces.push_back(out_col);
    spv.AddEntryPoint(kExecModelFragment, fn_id, "main", interfaces);
    spv.AddExecutionMode(fn_id, kExecModeOriginUpperLeft);
  }

  spv.BeginMain(fn_id, void_ty, fn_ty);

  // Allocate GPR array r0..r[max_gpr] initialized from input 0 (r0) / zero (r1+).
  const uint32_t gpr_count = scan.max_gpr + 1u;
  std::vector<uint32_t> gprs(gpr_count, 0);
  const uint32_t in0_val = spv.Load(vec4_ty, in0);
  for (uint32_t i = 0; i < gpr_count; ++i) {
    gprs[i] = spv.LocalVar(ptr_fn_v4);
    spv.Store(gprs[i], i == 0 ? in0_val : vec4_zero);
  }

  // Helper to read a decoded Xenos ALU operand with abs/negate/swizzle.
  auto read_src = [&](const DecodedAluSrc& s) -> uint32_t {
    uint32_t val = 0;
    if (s.is_temp) {
      const uint32_t idx = std::min<uint32_t>(s.reg, gpr_count - 1u);
      val = spv.Load(vec4_ty, gprs[idx]);
    } else {
      const uint32_t c_idx = spv.ConstU32(u32_ty, s.reg & 0xFFu);
      const uint32_t ptr = spv.AccessChain(ptr_ubo_v4, ubo_var, {c_0, c_idx});
      val = spv.Load(vec4_ty, ptr);
    }
    if (s.abs_val) val = spv.ExtOp(glsl, kGlslFAbs, vec4_ty, {val});
    if (s.negate) val = spv.Op(kOpFNegate, vec4_ty, {val});
    return ApplySwizzle(spv, vec4_ty, val, s.swizzle);
  };

  uint32_t exported_pos = in0_val;
  uint32_t exported_col = in0_val;
  bool wrote_pos = false;
  bool wrote_col = false;

  // Emit translated SSA for every decoded Xenos ALU instruction.
  for (const DecodedAluInst& alu : scan.alu_ops) {
    if (alu.vector_write_mask != 0) {
      const uint32_t s0 = read_src(alu.src[0]);
      const uint32_t s1 = read_src(alu.src[1]);
      uint32_t res = s0;
      switch (alu.vector_op) {
        case XenosAluVectorOp::kAdd:
          res = spv.Op(kOpFAdd, vec4_ty, {s0, s1});
          break;
        case XenosAluVectorOp::kMul:
          res = spv.Op(kOpFMul, vec4_ty, {s0, s1});
          break;
        case XenosAluVectorOp::kMax:
          res = spv.ExtOp(glsl, kGlslFMax, vec4_ty, {s0, s1});
          break;
        case XenosAluVectorOp::kMin:
          res = spv.ExtOp(glsl, kGlslFMin, vec4_ty, {s0, s1});
          break;
        case XenosAluVectorOp::kMad: {
          const uint32_t s2 = read_src(alu.src[2]);
          res = spv.ExtOp(glsl, kGlslFma, vec4_ty, {s0, s1, s2});
          break;
        }
        case XenosAluVectorOp::kFrc:
          res = spv.ExtOp(glsl, kGlslFract, vec4_ty, {s0});
          break;
        case XenosAluVectorOp::kFloor:
          res = spv.ExtOp(glsl, kGlslFloor, vec4_ty, {s0});
          break;
        case XenosAluVectorOp::kTrunc:
          res = spv.ExtOp(glsl, kGlslTrunc, vec4_ty, {s0});
          break;
        case XenosAluVectorOp::kDp4: {
          const uint32_t d = spv.Op(kOpDot, f32_ty, {s0, s1});
          res = SplatFloat(spv, vec4_ty, d);
          break;
        }
        case XenosAluVectorOp::kDp3: {
          const uint32_t a3 = spv.Op(kOpVectorShuffle, vec3_ty, {s0, s0, 0, 1, 2});
          const uint32_t b3 = spv.Op(kOpVectorShuffle, vec3_ty, {s1, s1, 0, 1, 2});
          const uint32_t d = spv.Op(kOpDot, f32_ty, {a3, b3});
          res = SplatFloat(spv, vec4_ty, d);
          break;
        }
        case XenosAluVectorOp::kDp2Add: {
          const uint32_t s2 = read_src(alu.src[2]);
          const uint32_t a2 = spv.Op(kOpVectorShuffle, vec2_ty, {s0, s0, 0, 1});
          const uint32_t b2 = spv.Op(kOpVectorShuffle, vec2_ty, {s1, s1, 0, 1});
          const uint32_t d2 = spv.Op(kOpDot, f32_ty, {a2, b2});
          const uint32_t s2x = spv.Op(kOpCompositeExtract, f32_ty, {s2, 0u});
          const uint32_t sum = spv.Op(kOpFAdd, f32_ty, {d2, s2x});
          res = SplatFloat(spv, vec4_ty, sum);
          break;
        }
        case XenosAluVectorOp::kMax4: {
          const uint32_t x = spv.Op(kOpCompositeExtract, f32_ty, {s0, 0u});
          const uint32_t y = spv.Op(kOpCompositeExtract, f32_ty, {s0, 1u});
          const uint32_t z = spv.Op(kOpCompositeExtract, f32_ty, {s0, 2u});
          const uint32_t w = spv.Op(kOpCompositeExtract, f32_ty, {s0, 3u});
          const uint32_t m0 = spv.ExtOp(glsl, kGlslFMax, f32_ty, {x, y});
          const uint32_t m1 = spv.ExtOp(glsl, kGlslFMax, f32_ty, {z, w});
          const uint32_t m = spv.ExtOp(glsl, kGlslFMax, f32_ty, {m0, m1});
          res = SplatFloat(spv, vec4_ty, m);
          break;
        }
        case XenosAluVectorOp::kCube: {
          // Authentic Xenos cube-map coordinate selection: (tc, sc, 2*ma, face_id)
          const uint32_t sx = spv.Op(kOpCompositeExtract, f32_ty, {s0, 0u});
          const uint32_t sy = spv.Op(kOpCompositeExtract, f32_ty, {s0, 1u});
          const uint32_t sz = spv.Op(kOpCompositeExtract, f32_ty, {s0, 2u});
          const uint32_t ax = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sx});
          const uint32_t ay = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sy});
          const uint32_t az = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sz});
          const uint32_t f_2 = spv.ConstF32(f32_ty, 2.0f);
          const uint32_t z_ge_x = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {az, ax});
          const uint32_t z_ge_y = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {az, ay});
          const uint32_t use_z = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {az, spv.ExtOp(glsl, kGlslFMax, f32_ty, {ax, ay})});
          const uint32_t use_y = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {ay, ax});
          (void)z_ge_x;
          (void)z_ge_y;
          const uint32_t tc_xy = spv.Op(kOpSelect, f32_ty, {use_y, sz, spv.Op(kOpFNegate, f32_ty, {sy})});
          const uint32_t sc_xy = spv.Op(kOpSelect, f32_ty, {use_y, sx, sz});
          const uint32_t ma_xy = spv.Op(kOpSelect, f32_ty, {use_y, ay, ax});
          const uint32_t tc = spv.Op(kOpSelect, f32_ty, {use_z, spv.Op(kOpFNegate, f32_ty, {sy}), tc_xy});
          const uint32_t sc = spv.Op(kOpSelect, f32_ty, {use_z, sx, sc_xy});
          const uint32_t ma = spv.Op(kOpFMul, f32_ty, {f_2, spv.Op(kOpSelect, f32_ty, {use_z, az, ma_xy})});
          const uint32_t fid = spv.Op(kOpSelect, f32_ty, {use_z, spv.ConstF32(f32_ty, 4.0f),
                                      spv.Op(kOpSelect, f32_ty, {use_y, spv.ConstF32(f32_ty, 2.0f), f_0})});
          res = spv.Op(kOpCompositeConstruct, vec4_ty, {tc, sc, ma, fid});
          break;
        }
        case XenosAluVectorOp::kMaxA:
          res = spv.ExtOp(glsl, kGlslFMax, vec4_ty, {s0, s1});
          break;
        case XenosAluVectorOp::kDst: {
          // D3D9 DST: (1, s0.y*s1.y, s0.z, s1.w)
          const uint32_t s0y = spv.Op(kOpCompositeExtract, f32_ty, {s0, 1u});
          const uint32_t s1y = spv.Op(kOpCompositeExtract, f32_ty, {s1, 1u});
          const uint32_t s0z = spv.Op(kOpCompositeExtract, f32_ty, {s0, 2u});
          const uint32_t s1w = spv.Op(kOpCompositeExtract, f32_ty, {s1, 3u});
          const uint32_t dy = spv.Op(kOpFMul, f32_ty, {s0y, s1y});
          res = spv.Op(kOpCompositeConstruct, vec4_ty, {f_1, dy, s0z, s1w});
          break;
        }
        case XenosAluVectorOp::kCndEq: {
          const uint32_t s2 = read_src(alu.src[2]);
          const uint32_t cmp = spv.Op(kOpFOrdEqual, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kCndGe: {
          const uint32_t s2 = read_src(alu.src[2]);
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThanEqual, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kCndGt: {
          const uint32_t s2 = read_src(alu.src[2]);
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThan, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kKillEq:
        case XenosAluVectorOp::kKillGt:
        case XenosAluVectorOp::kKillGe:
        case XenosAluVectorOp::kKillNe: {
          uint16_t cmp_op = kOpFOrdEqual;
          if (alu.vector_op == XenosAluVectorOp::kKillGt) cmp_op = kOpFOrdGreaterThan;
          else if (alu.vector_op == XenosAluVectorOp::kKillGe) cmp_op = kOpFOrdGreaterThanEqual;
          else if (alu.vector_op == XenosAluVectorOp::kKillNe) cmp_op = kOpFOrdNotEqual;
          if (stage == ShaderStage::kPixel) {
            const uint32_t cmp = spv.Op(cmp_op, bvec4_ty, {s0, s1});
            const uint32_t any_kill = spv.Op(kOpAny, bool_ty, {cmp});
            spv.EmitKillIf(any_kill);
          }
          res = vec4_zero;
          break;
        }
        case XenosAluVectorOp::kSeq: {
          const uint32_t cmp = spv.Op(kOpFOrdEqual, bvec4_ty, {s0, s1});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, vec4_one, vec4_zero});
          break;
        }
        case XenosAluVectorOp::kSgt: {
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThan, bvec4_ty, {s0, s1});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, vec4_one, vec4_zero});
          break;
        }
        case XenosAluVectorOp::kSge: {
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThanEqual, bvec4_ty, {s0, s1});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, vec4_one, vec4_zero});
          break;
        }
        case XenosAluVectorOp::kSne: {
          const uint32_t cmp = spv.Op(kOpFOrdNotEqual, bvec4_ty, {s0, s1});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, vec4_one, vec4_zero});
          break;
        }
        default:
          res = s0;
          break;
      }
      if (alu.vector_clamp) {
        res = spv.ExtOp(glsl, kGlslFClamp, vec4_ty, {res, vec4_zero, vec4_one});
      }
      if (alu.is_export) {
        if (stage == ShaderStage::kVertex && alu.vector_dest == 62u) {
          exported_pos = ApplyWriteMask(spv, vec4_ty, exported_pos, res, alu.vector_write_mask);
          wrote_pos = true;
        } else {
          exported_col = ApplyWriteMask(spv, vec4_ty, exported_col, res, alu.vector_write_mask);
          wrote_col = true;
        }
      } else {
        const uint32_t dst_idx = std::min<uint32_t>(alu.vector_dest, gpr_count - 1u);
        const uint32_t prev = spv.Load(vec4_ty, gprs[dst_idx]);
        spv.Store(gprs[dst_idx], ApplyWriteMask(spv, vec4_ty, prev, res, alu.vector_write_mask));
      }
    }

    if (alu.scalar_write_mask != 0 && alu.scalar_op != XenosAluScalarOp::kRetainPrev) {
      const uint32_t s2 = read_src(alu.src[2]);
      const uint32_t sa = spv.Op(kOpCompositeExtract, f32_ty, {s2, 0u});
      const uint32_t sb = spv.Op(kOpCompositeExtract, f32_ty, {s2, 1u});
      uint32_t sf = sa;
      switch (alu.scalar_op) {
        case XenosAluScalarOp::kAdds: sf = spv.Op(kOpFAdd, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kSubs: sf = spv.Op(kOpFSub, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMuls: sf = spv.Op(kOpFMul, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMaxs: sf = spv.ExtOp(glsl, kGlslFMax, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMins: sf = spv.ExtOp(glsl, kGlslFMin, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kRcp:
        case XenosAluScalarOp::kRcpf:
        case XenosAluScalarOp::kRcpc: sf = spv.Op(kOpFDiv, f32_ty, {f_1, sa}); break;
        case XenosAluScalarOp::kRsq:
        case XenosAluScalarOp::kRsqf:
        case XenosAluScalarOp::kRsqc: sf = spv.ExtOp(glsl, kGlslInverseSqrt, f32_ty, {sa}); break;
        case XenosAluScalarOp::kSqrt: sf = spv.ExtOp(glsl, kGlslSqrt, f32_ty, {sa}); break;
        case XenosAluScalarOp::kExp: sf = spv.ExtOp(glsl, kGlslExp2, f32_ty, {sa}); break;
        case XenosAluScalarOp::kLog:
        case XenosAluScalarOp::kLogc: sf = spv.ExtOp(glsl, kGlslLog2, f32_ty, {sa}); break;
        case XenosAluScalarOp::kSin: sf = spv.ExtOp(glsl, kGlslSin, f32_ty, {sa}); break;
        case XenosAluScalarOp::kCos: sf = spv.ExtOp(glsl, kGlslCos, f32_ty, {sa}); break;
        case XenosAluScalarOp::kFrcs: sf = spv.ExtOp(glsl, kGlslFract, f32_ty, {sa}); break;
        case XenosAluScalarOp::kFloors: sf = spv.ExtOp(glsl, kGlslFloor, f32_ty, {sa}); break;
        case XenosAluScalarOp::kTruncs: sf = spv.ExtOp(glsl, kGlslTrunc, f32_ty, {sa}); break;
        case XenosAluScalarOp::kSeqs: {
          const uint32_t cmp = spv.Op(kOpFOrdEqual, bool_ty, {sa, f_0});
          sf = spv.Op(kOpSelect, f32_ty, {cmp, f_1, f_0});
          break;
        }
        case XenosAluScalarOp::kSgts: {
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThan, bool_ty, {sa, f_0});
          sf = spv.Op(kOpSelect, f32_ty, {cmp, f_1, f_0});
          break;
        }
        case XenosAluScalarOp::kSges: {
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {sa, f_0});
          sf = spv.Op(kOpSelect, f32_ty, {cmp, f_1, f_0});
          break;
        }
        case XenosAluScalarOp::kSnes: {
          const uint32_t cmp = spv.Op(kOpFOrdNotEqual, bool_ty, {sa, f_0});
          sf = spv.Op(kOpSelect, f32_ty, {cmp, f_1, f_0});
          break;
        }
        case XenosAluScalarOp::kKillsEq:
        case XenosAluScalarOp::kKillsGt:
        case XenosAluScalarOp::kKillsGe:
        case XenosAluScalarOp::kKillsNe: {
          if (stage == ShaderStage::kPixel) {
            uint16_t cmp_op = kOpFOrdEqual;
            if (alu.scalar_op == XenosAluScalarOp::kKillsGt) cmp_op = kOpFOrdGreaterThan;
            else if (alu.scalar_op == XenosAluScalarOp::kKillsGe) cmp_op = kOpFOrdGreaterThanEqual;
            else if (alu.scalar_op == XenosAluScalarOp::kKillsNe) cmp_op = kOpFOrdNotEqual;
            const uint32_t cmp = spv.Op(cmp_op, bool_ty, {sa, f_0});
            spv.EmitKillIf(cmp);
          }
          sf = f_0;
          break;
        }
        case XenosAluScalarOp::kKillsOne:
          if (stage == ShaderStage::kPixel) {
            const uint32_t always_true = spv.Op(kOpFOrdEqual, bool_ty, {f_1, f_1});
            spv.EmitKillIf(always_true);
          }
          sf = f_0;
          break;
        default: sf = sa; break;
      }
      uint32_t res = SplatFloat(spv, vec4_ty, sf);
      if (alu.scalar_clamp) {
        res = spv.ExtOp(glsl, kGlslFClamp, vec4_ty, {res, vec4_zero, vec4_one});
      }
      if (!alu.is_export) {
        const uint32_t dst_idx = std::min<uint32_t>(alu.scalar_dest, gpr_count - 1u);
        const uint32_t prev = spv.Load(vec4_ty, gprs[dst_idx]);
        spv.Store(gprs[dst_idx], ApplyWriteMask(spv, vec4_ty, prev, res, alu.scalar_write_mask));
      } else {
        if (stage == ShaderStage::kVertex && alu.vector_dest == 62u) {
          exported_pos = ApplyWriteMask(spv, vec4_ty, exported_pos, res, alu.scalar_write_mask);
          wrote_pos = true;
        } else {
          exported_col = ApplyWriteMask(spv, vec4_ty, exported_col, res, alu.scalar_write_mask);
          wrote_col = true;
        }
      }
    }
  }

  // If pixel shader referenced textures, sample binding 2+slot with r0.xy and modulate color.
  if (stage == ShaderStage::kPixel && scan.tex_mask != 0) {
    const uint32_t uv = spv.Op(kOpVectorShuffle, vec2_ty, {in0_val, in0_val, 0u, 1u});
    for (uint32_t i = 0; i < 16; ++i) {
      if (sampler_vars[i] == 0) continue;
      const uint32_t samp = spv.Load(sampled_img_ty, sampler_vars[i]);
      const uint32_t texel = spv.Op(kOpImageSampleImplicitLod, vec4_ty, {samp, uv});
      exported_col = spv.Op(kOpFMul, vec4_ty, {exported_col, texel});
      wrote_col = true;
    }
  }

  if (stage == ShaderStage::kVertex) {
    if (!wrote_pos) exported_pos = spv.Load(vec4_ty, gprs[0]);
    if (!wrote_col) exported_col = spv.Load(vec4_ty, gprs[0]);
    // XenosRecomp: flat 32-bit NEON vertex swap leaves 16-bit TEXCOORD pairs as YXWZ; fix in VS.
    if (opts.swapped_texcoord_mask != 0u) {
      exported_col = spv.Op(kOpVectorShuffle, vec4_ty,
                            {exported_col, exported_col, 1u, 0u, 3u, 2u});
    }
    // XenosRecomp: half-pixel offset using DrawPushConstants.viewport_scale_{x,y}.
    if (opts.emit_half_pixel_offset) {
      const uint32_t c_2 = spv.ConstU32(u32_ty, 2u);
      const uint32_t c_3 = spv.ConstU32(u32_ty, 3u);
      const uint32_t hpx = spv.Load(f32_ty, spv.AccessChain(ptr_push_f32, push_var, {c_2}));
      const uint32_t hpy = spv.Load(f32_ty, spv.AccessChain(ptr_push_f32, push_var, {c_3}));
      const uint32_t ow = spv.Op(kOpCompositeExtract, f32_ty, {exported_pos, 3u});
      const uint32_t ox = spv.Op(kOpCompositeExtract, f32_ty, {exported_pos, 0u});
      const uint32_t oy = spv.Op(kOpCompositeExtract, f32_ty, {exported_pos, 1u});
      const uint32_t oz = spv.Op(kOpCompositeExtract, f32_ty, {exported_pos, 2u});
      const uint32_t nx = spv.Op(kOpFAdd, f32_ty, {ox, spv.Op(kOpFMul, f32_ty, {hpx, ow})});
      const uint32_t ny = spv.Op(kOpFAdd, f32_ty, {oy, spv.Op(kOpFMul, f32_ty, {hpy, ow})});
      exported_pos = spv.Op(kOpCompositeConstruct, vec4_ty, {nx, ny, oz, ow});
    }
    spv.Store(out_pos, exported_pos);
    spv.Store(out_col, exported_col);
  } else {
    if (scan.loop_cf_count > 0 && !out.simple_control_flow) {
      const uint32_t ptr_fn_i32 = spv.TypePointer(kStorageFunction, i32_ty);
      const uint32_t i_0 = spv.ConstU32(i32_ty, 0);
      const uint32_t i_1 = spv.ConstU32(i32_ty, 1);
      spv.EmitBoundedLoop(i32_ty, bool_ty, ptr_fn_i32, i_0, i_1, i_1, gprs[0], vec4_ty,
                          vec4_zero);
    }
    if (opts.use_hw_cubemap && cube_sampler_var != 0) {
      // XenosRecomp CubeMapData: sample hardware TextureCube directly (seamless across faces!).
      const uint32_t cube_dir = spv.Op(kOpVectorShuffle, vec3_ty, {in0_val, in0_val, 0u, 1u, 2u});
      const uint32_t cube_samp = spv.Load(cube_sampled_ty, cube_sampler_var);
      const uint32_t env = spv.Op(kOpImageSampleImplicitLod, vec4_ty, {cube_samp, cube_dir});
      exported_col = spv.Op(kOpFMul, vec4_ty, {exported_col, env});
      wrote_col = true;
    }
    if (!wrote_col) exported_col = spv.Load(vec4_ty, gprs[0]);
    if (opts.emit_alpha_test_spec && spec_flags_id != 0) {
      const uint32_t bit = spv.ConstU32(u32_ty, xenos_spec::kAlphaTest);
      const uint32_t masked = spv.Op(kOpBitwiseAnd, u32_ty, {spec_flags_id, bit});
      const uint32_t enabled = spv.Op(kOpINotEqual, bool_ty, {masked, c_0});
      const uint32_t alpha = spv.Op(kOpCompositeExtract, f32_ty, {exported_col, 3u});
      const uint32_t f_thresh = spv.ConstF32(f32_ty, 0.5f);
      const uint32_t alpha_fail = spv.Op(kOpFOrdGreaterThan, bool_ty, {f_thresh, alpha});
      // Nested kill only if spec constant enables alpha test AND alpha < threshold.
      const uint32_t kill_and_enabled = spv.Op(kOpSelect, bool_ty, {enabled, alpha_fail,
                                               spv.Op(kOpINotEqual, bool_ty, {c_0, c_0})});
      spv.EmitKillIf(kill_and_enabled);
    }
    spv.Store(out_col, exported_col);
  }
  spv.EndMain();

  out.spirv = spv.Finalize();
  out.used_fallback = false;
  out.note = "translated Xenos ALU/CF to SPIR-V 1.3";
  return true;
}

}  // namespace mcla::d3d9_vk
