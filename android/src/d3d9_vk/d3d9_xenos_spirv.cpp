#include "d3d9_xenos_spirv.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "d3d9_shader_container.hpp"
#include "d3d9_vdecl.hpp"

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
constexpr uint16_t kOpConstantTrue = 41;
constexpr uint16_t kOpConstantFalse = 42;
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
constexpr uint16_t kOpImage = 100;
constexpr uint16_t kOpImageQuerySizeLod = 103;
constexpr uint16_t kOpConvertFToS = 110;
constexpr uint16_t kOpConvertSToF = 111;
constexpr uint16_t kOpBitcast = 124;
constexpr uint16_t kOpFNegate = 127;
constexpr uint16_t kOpIAdd = 128;
constexpr uint16_t kOpFAdd = 129;
constexpr uint16_t kOpFSub = 131;
constexpr uint16_t kOpFMul = 133;
constexpr uint16_t kOpFDiv = 136;
constexpr uint16_t kOpDot = 148;
constexpr uint16_t kOpAny = 154;
constexpr uint16_t kOpLogicalAnd = 167;
constexpr uint16_t kOpLogicalNot = 168;
constexpr uint16_t kOpSelect = 169;
constexpr uint16_t kOpINotEqual = 171;
constexpr uint16_t kOpULessThan = 176;
constexpr uint16_t kOpSLessThan = 177;
constexpr uint16_t kOpFOrdEqual = 180;
constexpr uint16_t kOpFOrdNotEqual = 182;
constexpr uint16_t kOpFOrdGreaterThan = 186;
constexpr uint16_t kOpFOrdGreaterThanEqual = 188;
constexpr uint16_t kOpBitwiseAnd = 199;
constexpr uint16_t kOpFwidth = 209;
constexpr uint16_t kOpLoopMerge = 246;
constexpr uint16_t kOpSelectionMerge = 247;
constexpr uint16_t kOpLabel = 248;
constexpr uint16_t kOpBranch = 249;
constexpr uint16_t kOpBranchConditional = 250;
constexpr uint16_t kOpSwitch = 251;
constexpr uint16_t kOpKill = 252;
constexpr uint16_t kOpReturn = 253;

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
constexpr uint32_t kCapImageQuery = 50;
constexpr uint32_t kAddressingLogical = 0;
constexpr uint32_t kMemoryModelGlsl450 = 1;
constexpr uint32_t kExecModelVertex = 0;
constexpr uint32_t kExecModelFragment = 4;
constexpr uint32_t kExecModeOriginUpperLeft = 7;
constexpr uint32_t kExecModeDepthReplacing = 12;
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
constexpr uint32_t kBuiltInFragDepth = 22;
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
  uint32_t ConstTrue(uint32_t ty_bool) {
    uint32_t id = AllocId();
    Emit(types_, kOpConstantTrue, {ty_bool, id});
    return id;
  }
  uint32_t ConstFalse(uint32_t ty_bool) {
    uint32_t id = AllocId();
    Emit(types_, kOpConstantFalse, {ty_bool, id});
    return id;
  }
  uint32_t ConstI32(uint32_t ty_i32, int32_t val) {
    uint32_t bits = 0;
    std::memcpy(&bits, &val, sizeof(bits));
    uint32_t id = AllocId();
    Emit(types_, kOpConstant, {ty_i32, id, bits});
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
  struct IfBlock {
    uint32_t then_lbl = 0;
    uint32_t merge_lbl = 0;
  };
  IfBlock BeginIf(uint32_t bool_cond) {
    IfBlock blk{AllocId(), AllocId()};
    Emit(body_, kOpSelectionMerge, {blk.merge_lbl, 0u});
    Emit(body_, kOpBranchConditional, {bool_cond, blk.then_lbl, blk.merge_lbl});
    Emit(body_, kOpLabel, {blk.then_lbl});
    return blk;
  }
  void EndIf(const IfBlock& blk) {
    Emit(body_, kOpBranch, {blk.merge_lbl});
    Emit(body_, kOpLabel, {blk.merge_lbl});
  }
  void EmitLabel(uint32_t lbl) { Emit(body_, kOpLabel, {lbl}); }
  void EmitBranch(uint32_t lbl) { Emit(body_, kOpBranch, {lbl}); }
  void EmitSelectionMerge(uint32_t merge_lbl) { Emit(body_, kOpSelectionMerge, {merge_lbl, 0u}); }
  void EmitLoopMerge(uint32_t merge_lbl, uint32_t cont_lbl) {
    Emit(body_, kOpLoopMerge, {merge_lbl, cont_lbl, 0u});
  }
  void EmitBranchCond(uint32_t cond, uint32_t true_lbl, uint32_t false_lbl) {
    Emit(body_, kOpBranchConditional, {cond, true_lbl, false_lbl});
  }
  void EmitSwitch(uint32_t selector, uint32_t default_lbl,
                  const std::vector<std::pair<uint32_t, uint32_t>>& cases) {
    std::vector<uint32_t> ops = {selector, default_lbl};
    for (const auto& [lit, lbl] : cases) {
      ops.push_back(lit);
      ops.push_back(lbl);
    }
    Emit(body_, kOpSwitch, ops);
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

struct ScannedCfBlock {
  uint32_t pc = 0;
  DecodedCfInst cf{};
  std::vector<DecodedAluInst> alus;
  std::vector<DecodedTexFetch> tex_fetches;
};

// Detects which GPR indices and texture bindings are referenced by a decoded ALU sequence.
struct ShaderScanSummary {
  uint32_t max_gpr = 3;
  uint32_t tex_mask = 0;
  uint32_t interp_mask = 1;
  uint32_t vertex_input_count = 1;
  uint32_t loop_cf_count = 0;
  uint32_t cond_cf_count = 0;
  uint32_t cond_jmp_count = 0;
  uint32_t get_weights_count = 0;
  uint32_t predicated_alu_count = 0;
  bool simple_cf = true;
  std::vector<DecodedAluInst> alu_ops;
  std::vector<DecodedTexFetch> tex_fetches;
  std::vector<ScannedCfBlock> cf_blocks;
  std::unordered_map<uint32_t, uint32_t> if_end_labels;
};

ShaderScanSummary ScanMicrocode(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                                XenosTranslateResult& out) {
  ShaderScanSummary scan{};
  // Xenos shaders start with packed 48-bit CF pairs (each pair = 3 uint32 dwords).
  // Clamp CF traversal before the earliest code slot so ALU words aren't read as CFs.
  size_t cf_end_dw = std::min<size_t>(dword_count, 64u * 3u);
  bool saw_end = false;
  uint32_t pc = 0;
  for (size_t base = 0; base + 3u <= cf_end_dw && !saw_end; base += 3u) {
    const uint32_t w0 = dwords[base + 0];
    const uint32_t w1 = dwords[base + 1];
    const uint32_t w2 = dwords[base + 2];

    const DecodedCfInst cf0 = DecodeXenosCf(w0, w1 & 0xFFFFu);
    const DecodedCfInst cf1 = DecodeXenosCf((w1 >> 16) | (w2 << 16), (w2 >> 16) & 0xFFFFu);
    for (const DecodedCfInst& cf : {cf0, cf1}) {
      if (base >= cf_end_dw) break;
      ++out.cf_count;
      ScannedCfBlock blk{};
      blk.pc = pc++;
      blk.cf = cf;

      if (cf.is_exec() && cf.address > 0u) {
        const size_t code_dw = size_t(cf.address) * 3u;
        if (code_dw > base) {
          cf_end_dw = std::min<size_t>(cf_end_dw, code_dw);
        }
      }

      if (cf.opcode == XenosCfOpcode::kLoopStart || cf.opcode == XenosCfOpcode::kLoopEnd ||
          cf.opcode == XenosCfOpcode::kCondCall || cf.opcode == XenosCfOpcode::kReturn) {
        scan.simple_cf = false;
        if (cf.opcode == XenosCfOpcode::kLoopStart || cf.opcode == XenosCfOpcode::kLoopEnd) {
          ++scan.loop_cf_count;
        }
      }
      if (cf.opcode == XenosCfOpcode::kCondJmp) {
        ++scan.cond_jmp_count;
        ++scan.cond_cf_count;
        if (cf.is_unconditional || cf.direction) {
          scan.simple_cf = false;
        } else {
          ++scan.if_end_labels[cf.address];
        }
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
            const uint32_t fw1 = dwords[inst_dw + 1];
            const uint32_t fw2 = dwords[inst_dw + 2];
            const uint32_t fop = fw0 & 0x1Fu;
            if (fop == static_cast<uint32_t>(XenosFetchOpcode::kTextureFetch) ||
                fop == static_cast<uint32_t>(XenosFetchOpcode::kGetTextureWeights)) {
              // Verified XenosRecomp/shader_code.h: constIndex is Word0[24:20] (5 bits).
              const DecodedTexFetch tf = DecodeXenosTexFetch(fw0, fw1, fw2);
              if (tf.const_index < 16u) {
                scan.tex_mask |= (1u << tf.const_index);
              }
              if (fop == static_cast<uint32_t>(XenosFetchOpcode::kGetTextureWeights)) {
                ++scan.get_weights_count;
              }
              scan.max_gpr = std::max<uint32_t>(scan.max_gpr, std::max(tf.src_reg, tf.dst_reg));
              scan.tex_fetches.push_back(tf);
              blk.tex_fetches.push_back(tf);
            } else if (fop == static_cast<uint32_t>(XenosFetchOpcode::kVertexFetch) &&
                       stage == ShaderStage::kVertex) {
              // Verified XenosRecomp/shader_code.h: dstRegister is Word0[17:12].
              const DecodedVtxFetch vf = DecodeXenosVtxFetch(fw0, fw1, fw2);
              scan.vertex_input_count = std::max<uint32_t>(
                  scan.vertex_input_count, std::min<uint32_t>(vf.dst_reg + 1u, 8u));
            }
          } else {
            ++out.alu_count;
            const DecodedAluInst alu = DecodeXenosAlu(dwords[inst_dw + 0], dwords[inst_dw + 1],
                                                      dwords[inst_dw + 2]);
            if (alu.is_predicated) ++scan.predicated_alu_count;
            scan.alu_ops.push_back(alu);
            blk.alus.push_back(alu);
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
      scan.cf_blocks.push_back(std::move(blk));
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
  out.get_weights_count = scan.get_weights_count;
  out.cond_jmp_count = scan.cond_jmp_count;
  out.predicated_alu_count = scan.predicated_alu_count;
  out.simple_control_flow = scan.simple_cf;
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

static inline int8_t SignExt5(uint32_t v) {
  v &= 0x1Fu;
  return static_cast<int8_t>((v & 0x10u) ? (int32_t(v) - 32) : int32_t(v));
}

DecodedTexFetch DecodeXenosTexFetch(uint32_t fw0, uint32_t fw1, uint32_t fw2) {
  DecodedTexFetch tf{};
  tf.opcode = static_cast<uint8_t>(fw0 & 0x1Fu);
  tf.src_reg = static_cast<uint8_t>((fw0 >> 5) & 0x3Fu);
  tf.dst_reg = static_cast<uint8_t>((fw0 >> 12) & 0x3Fu);
  tf.const_index = static_cast<uint8_t>((fw0 >> 20) & 0x1Fu);
  tf.src_swizzle = static_cast<uint8_t>((fw0 >> 26) & 0x3Fu);
  tf.dst_swizzle = static_cast<uint16_t>(fw1 & 0xFFFu);
  tf.is_predicated = ((fw1 >> 31) & 1u) != 0u;
  tf.dimension = static_cast<uint8_t>((fw2 >> 14) & 0x3u);
  tf.offset_x = SignExt5(fw2 >> 16);
  tf.offset_y = SignExt5(fw2 >> 21);
  tf.offset_z = SignExt5(fw2 >> 26);
  tf.pred_condition = ((fw2 >> 31) & 1u) != 0u;
  return tf;
}

DecodedVtxFetch DecodeXenosVtxFetch(uint32_t fw0, uint32_t fw1, uint32_t fw2) {
  DecodedVtxFetch vf{};
  vf.opcode = static_cast<uint8_t>(fw0 & 0x1Fu);
  vf.src_reg = static_cast<uint8_t>((fw0 >> 5) & 0x3Fu);
  vf.dst_reg = static_cast<uint8_t>((fw0 >> 12) & 0x3Fu);
  vf.const_index = static_cast<uint8_t>((fw0 >> 20) & 0x1Fu);
  vf.is_mini_fetch = ((fw1 >> 30) & 1u) != 0u;
  vf.is_predicated = ((fw1 >> 31) & 1u) != 0u;
  vf.stride = static_cast<uint8_t>(fw2 & 0xFFu);
  const uint32_t raw_off = (fw2 >> 8) & 0x7FFFFFu;
  vf.offset = (raw_off & 0x400000u) ? (int32_t(raw_off) - 0x800000) : int32_t(raw_off);
  return vf;
}

DecodedCfInst DecodeXenosCf(uint32_t w0, uint32_t w1_lo16) {
  DecodedCfInst out{};
  out.opcode = static_cast<XenosCfOpcode>((w1_lo16 >> 12) & 0xFu);
  if (out.opcode == XenosCfOpcode::kCondJmp || out.opcode == XenosCfOpcode::kLoopStart ||
      out.opcode == XenosCfOpcode::kLoopEnd || out.opcode == XenosCfOpcode::kCondCall) {
    out.address = w0 & 0x1FFFu;
    out.is_unconditional = ((w0 >> 13) & 1u) != 0u;
    out.is_predicated = ((w0 >> 14) & 1u) != 0u;
    out.loop_id = (w0 >> 16) & 0x1Fu;
    out.direction = ((w1_lo16 >> 1) & 1u) != 0u;
    out.bool_address = (w1_lo16 >> 2) & 0xFFu;
    out.condition = ((w1_lo16 >> 10) & 1u) != 0u;
  } else {
    out.address = w0 & 0xFFFu;
    out.count = (w0 >> 12) & 0x7u;
    out.sequence = (w0 >> 16) & 0xFFFu;
    out.bool_address = (w1_lo16 >> 2) & 0xFFu;
    out.condition = ((w1_lo16 >> 10) & 1u) != 0u;
  }
  out.end_of_shader =
      (out.opcode == XenosCfOpcode::kExecEnd || out.opcode == XenosCfOpcode::kCondExecEnd ||
       out.opcode == XenosCfOpcode::kCondExecPredEnd ||
       out.opcode == XenosCfOpcode::kCondExecPredCleanEnd);
  return out;
}

DecodedAluInst DecodeXenosAlu(uint32_t w0, uint32_t w1, uint32_t w2) {
  DecodedAluInst out{};
  out.vector_dest = static_cast<uint8_t>(w0 & 0x3Fu);
  out.vector_dest_relative = ((w0 >> 6) & 1u) != 0u;
  const bool abs_const = ((w0 >> 7) & 1u) != 0u;
  out.scalar_dest = static_cast<uint8_t>((w0 >> 8) & 0x3Fu);
  out.scalar_dest_relative = ((w0 >> 14) & 1u) != 0u;
  out.is_export = ((w0 >> 15) & 1u) != 0u;
  out.vector_write_mask = static_cast<uint8_t>((w0 >> 16) & 0xFu);
  out.scalar_write_mask = static_cast<uint8_t>((w0 >> 20) & 0xFu);
  out.vector_clamp = ((w0 >> 24) & 1u) != 0u;
  out.scalar_clamp = ((w0 >> 25) & 1u) != 0u;
  out.scalar_op = static_cast<XenosAluScalarOp>((w0 >> 26) & 0x3Fu);

  out.pred_condition = ((w1 >> 27) & 1u) != 0u;
  out.is_predicated = ((w1 >> 28) & 1u) != 0u;
  out.const_addr_reg_relative = ((w1 >> 29) & 1u) != 0u;
  out.const_1_relative = ((w1 >> 30) & 1u) != 0u;
  out.const_0_relative = ((w1 >> 31) & 1u) != 0u;

  out.vector_op = static_cast<XenosAluVectorOp>((w2 >> 24) & 0x1Fu);
  out.src3_select = static_cast<uint8_t>((w2 >> 29) & 1u);
  out.src2_select = static_cast<uint8_t>((w2 >> 30) & 1u);
  out.src1_select = static_cast<uint8_t>((w2 >> 31) & 1u);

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
      out.src1_select != 0u,
      out.src2_select != 0u,
      out.src3_select != 0u,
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
          cf.opcode == XenosCfOpcode::kCondCall || cf.opcode == XenosCfOpcode::kReturn) {
        return false;
      }
      if (cf.opcode == XenosCfOpcode::kCondJmp && (cf.is_unconditional || cf.direction)) {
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

  // XenosRecomp shader_recompiler.cpp:1152 — VS has 256 float4 constants, PS has 224.
  const uint32_t bank_limit =
      (stage == ShaderStage::kPixel && opts.enforce_ps_224_constants) ? 224u : 256u;
  out.used_constant_count = bank_limit;
  out.ps_output_mask = (stage == ShaderStage::kPixel && opts.container &&
                        opts.container->ps_output_mask != 0u)
                           ? opts.container->ps_output_mask
                           : 1u;

  SpirvEmitter spv;
  spv.AddCapability(kCapShader);
  if (scan.get_weights_count > 0u) {
    spv.AddCapability(kCapImageQuery);
  }
  const uint32_t glsl = spv.ImportExtInst("GLSL.std.450");
  spv.SetMemoryModel(kAddressingLogical, kMemoryModelGlsl450);
  spv.AddSource(0, 0);

  const uint32_t void_ty = spv.TypeVoid();
  const uint32_t bool_ty = spv.TypeBool();
  const uint32_t bvec4_ty = spv.TypeVector(bool_ty, 4);
  const uint32_t f32_ty = spv.TypeFloat(32);
  const uint32_t u32_ty = spv.TypeInt(32, 0);
  const uint32_t i32_ty = spv.TypeInt(32, 1);
  const uint32_t vec2_ty = spv.TypeVector(f32_ty, 2);
  const uint32_t vec3_ty = spv.TypeVector(f32_ty, 3);
  const uint32_t vec4_ty = spv.TypeVector(f32_ty, 4);
  const uint32_t ivec2_ty = spv.TypeVector(i32_ty, 2);
  const uint32_t c_bank_limit = spv.ConstU32(u32_ty, bank_limit);
  const uint32_t c_0 = spv.ConstU32(u32_ty, 0);
  const uint32_t i_0 = spv.ConstI32(i32_ty, 0);
  const uint32_t i_min_addr = spv.ConstI32(i32_ty, -256);
  const uint32_t i_max_addr = spv.ConstI32(i32_ty, 255);
  const uint32_t f_0 = spv.ConstF32(f32_ty, 0.0f);
  const uint32_t f_1 = spv.ConstF32(f32_ty, 1.0f);
  const uint32_t f_half = spv.ConstF32(f32_ty, 0.5f);
  const uint32_t f_eps = spv.ConstF32(f32_ty, 1e-4f);
  const uint32_t f_flt_max = spv.ConstF32(f32_ty, 3.402823e38f);
  const uint32_t f_flt_neg_max = spv.ConstF32(f32_ty, -3.402823e38f);
  const uint32_t vec2_half = spv.ConstComposite(vec2_ty, {f_half, f_half});
  const uint32_t vec4_zero = spv.ConstComposite(vec4_ty, {f_0, f_0, f_0, f_0});
  const uint32_t vec4_one = spv.ConstComposite(vec4_ty, {f_1, f_1, f_1, f_1});
  const uint32_t b_true = spv.ConstTrue(bool_ty);
  const uint32_t b_false = spv.ConstFalse(bool_ty);

  const uint32_t arr_ty = spv.TypeArray(vec4_ty, c_bank_limit);
  spv.Decorate(arr_ty, kDecArrayStride, {16});
  const uint32_t ubo_struct = spv.TypeStruct({arr_ty});
  spv.Decorate(ubo_struct, kDecBlock);
  spv.MemberDecorate(ubo_struct, 0, kDecOffset, {0});

  const uint32_t ptr_ubo = spv.TypePointer(kStorageUniform, ubo_struct);
  const uint32_t ptr_ubo_v4 = spv.TypePointer(kStorageUniform, vec4_ty);
  const uint32_t ptr_in_v4 = spv.TypePointer(kStorageInput, vec4_ty);
  const uint32_t ptr_out_v4 = spv.TypePointer(kStorageOutput, vec4_ty);
  const uint32_t ptr_out_f32 = spv.TypePointer(kStorageOutput, f32_ty);
  const uint32_t ptr_fn_v4 = spv.TypePointer(kStorageFunction, vec4_ty);
  const uint32_t ptr_fn_f32 = spv.TypePointer(kStorageFunction, f32_ty);
  const uint32_t ptr_fn_i32 = spv.TypePointer(kStorageFunction, i32_ty);
  const uint32_t ptr_fn_bool = spv.TypePointer(kStorageFunction, bool_ty);
  const uint32_t fn_ty = spv.TypeFunction(void_ty);

  const uint32_t ubo_var = spv.GlobalVar(ptr_ubo, kStorageUniform);
  spv.Decorate(ubo_var, kDecDescriptorSet, {0});
  spv.Decorate(ubo_var, kDecBinding, {stage == ShaderStage::kVertex ? 0u : 1u});

  // Push constant block matching DrawPushConstants (16 bytes).
  const uint32_t push_struct = spv.TypeStruct({u32_ty, i32_ty, f32_ty, f32_ty});
  spv.Decorate(push_struct, kDecBlock);
  spv.MemberDecorate(push_struct, 0, kDecOffset, {0});
  spv.MemberDecorate(push_struct, 1, kDecOffset, {4});
  spv.MemberDecorate(push_struct, 2, kDecOffset, {8});
  spv.MemberDecorate(push_struct, 3, kDecOffset, {12});
  const uint32_t ptr_push = spv.TypePointer(kStoragePushConstant, push_struct);
  const uint32_t push_var = spv.GlobalVar(ptr_push, kStoragePushConstant);
  const uint32_t ptr_push_f32 = spv.TypePointer(kStoragePushConstant, f32_ty);

  // XenosRecomp specialization constant (SpecId 0) bitmask.
  uint32_t spec_flags_id = 0;
  if (opts.emit_alpha_test_spec || opts.emit_alpha_to_coverage_spec) {
    spec_flags_id = spv.SpecConstU32(u32_ty, 0u, 0u);
    if (opts.emit_alpha_test_spec) out.spec_constants_mask |= xenos_spec::kAlphaTest;
    if (opts.emit_alpha_to_coverage_spec) {
      out.spec_constants_mask |= xenos_spec::kAlphaToCoverage;
    }
  }
  if (opts.swapped_texcoord_mask != 0u) {
    out.spec_constants_mask |= xenos_spec::kSwappedTexcoords;
  }
  if (opts.emit_half_pixel_offset) {
    out.spec_constants_mask |= xenos_spec::kHalfPixelOffset;
  }
  if (scan.get_weights_count > 0u) {
    out.spec_constants_mask |= xenos_spec::kBicubicFilter;
  }

  // Declare combined image samplers only for texture slots actually referenced (binding 2..17).
  std::array<uint32_t, 16> sampler_vars{};
  uint32_t img_2d_ty = 0;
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
      img_2d_ty = spv.TypeImage2D(f32_ty);
      sampled_img_ty = spv.TypeSampledImage(img_2d_ty);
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

  // Multi-attribute vertex input or multi-interpolator fragment inputs.
  std::vector<uint32_t> interfaces;
  const uint32_t fn_id = spv.AllocId();
  uint32_t in_count = 1u;
  if (stage == ShaderStage::kVertex) {
    if (opts.vertex_decl && opts.vertex_decl->valid()) {
      in_count = std::min<uint32_t>(
          8u, std::max<uint32_t>(scan.vertex_input_count,
                                 static_cast<uint32_t>(opts.vertex_decl->elements.size())));
    } else {
      in_count = std::min<uint32_t>(8u, std::max<uint32_t>(1u, scan.vertex_input_count));
    }
    out.vertex_input_count = in_count;
  } else if (opts.container && !opts.container->interpolators.empty()) {
    in_count = std::min<uint32_t>(8u, static_cast<uint32_t>(opts.container->interpolators.size()));
  }

  std::vector<uint32_t> in_vars(in_count);
  for (uint32_t i = 0; i < in_count; ++i) {
    in_vars[i] = spv.GlobalVar(ptr_in_v4, kStorageInput);
    spv.Decorate(in_vars[i], kDecLocation, {i});
    interfaces.push_back(in_vars[i]);
  }

  uint32_t out_pos = 0;
  std::array<uint32_t, 4> out_cols{};
  std::vector<uint32_t> out_interps;
  uint32_t out_depth = 0;
  if (stage == ShaderStage::kVertex) {
    out_pos = spv.GlobalVar(ptr_out_v4, kStorageOutput);
    spv.Decorate(out_pos, kDecBuiltIn, {kBuiltInPosition});
    interfaces.push_back(out_pos);

    const uint32_t interp_out_count =
        (opts.container && !opts.container->interpolators.empty())
            ? std::min<uint32_t>(8u, static_cast<uint32_t>(opts.container->interpolators.size()))
            : 1u;
    for (uint32_t i = 0; i < interp_out_count; ++i) {
      const uint32_t v = spv.GlobalVar(ptr_out_v4, kStorageOutput);
      spv.Decorate(v, kDecLocation, {i});
      out_interps.push_back(v);
      interfaces.push_back(v);
    }
    out_cols[0] = out_interps[0];
    spv.AddEntryPoint(kExecModelVertex, fn_id, "main", interfaces);
  } else {
    for (uint32_t c = 0; c < 4u; ++c) {
      if (c == 0u || (out.ps_output_mask & (1u << c)) != 0u) {
        out_cols[c] = spv.GlobalVar(ptr_out_v4, kStorageOutput);
        spv.Decorate(out_cols[c], kDecLocation, {c});
        interfaces.push_back(out_cols[c]);
      }
    }
    if ((out.ps_output_mask & kPsOutDepth) != 0u) {
      out_depth = spv.GlobalVar(ptr_out_f32, kStorageOutput);
      spv.Decorate(out_depth, kDecBuiltIn, {kBuiltInFragDepth});
      interfaces.push_back(out_depth);
    }
    spv.AddEntryPoint(kExecModelFragment, fn_id, "main", interfaces);
    spv.AddExecutionMode(fn_id, kExecModeOriginUpperLeft);
    if (out_depth != 0) {
      spv.AddExecutionMode(fn_id, kExecModeDepthReplacing);
    }
  }

  spv.BeginMain(fn_id, void_ty, fn_ty);

  // Allocate GPR array r0..r[max_gpr] initialized from inputs.
  const uint32_t gpr_count = scan.max_gpr + 1u;
  std::vector<uint32_t> gprs(gpr_count, 0);
  std::vector<uint32_t> in_vals(in_count, 0);
  for (uint32_t i = 0; i < in_count; ++i) {
    in_vals[i] = spv.Load(vec4_ty, in_vars[i]);
  }
  const uint32_t in0_val = in_vals[0];
  for (uint32_t i = 0; i < gpr_count; ++i) {
    gprs[i] = spv.LocalVar(ptr_fn_v4);
    spv.Store(gprs[i], i < in_count ? in_vals[i] : vec4_zero);
  }

  // Xenos architectural state variables (Function storage so predicated blocks remain SSA-valid).
  const uint32_t p0_var = spv.LocalVar(ptr_fn_bool);
  const uint32_t ps_var = spv.LocalVar(ptr_fn_f32);
  const uint32_t a0_var = spv.LocalVar(ptr_fn_i32);
  const uint32_t aL_var = spv.LocalVar(ptr_fn_i32);
  spv.Store(p0_var, b_false);
  spv.Store(ps_var, f_0);
  spv.Store(a0_var, i_0);
  spv.Store(aL_var, i_0);

  const uint32_t exported_pos_var = spv.LocalVar(ptr_fn_v4);
  spv.Store(exported_pos_var, in0_val);
  std::array<uint32_t, 4> exported_col_vars{};
  for (uint32_t c = 0; c < 4u; ++c) {
    exported_col_vars[c] = spv.LocalVar(ptr_fn_v4);
    spv.Store(exported_col_vars[c], c == 0 ? in0_val : vec4_zero);
  }
  std::vector<uint32_t> exported_interp_vars(out_interps.size());
  for (size_t i = 0; i < out_interps.size(); ++i) {
    exported_interp_vars[i] = spv.LocalVar(ptr_fn_v4);
    spv.Store(exported_interp_vars[i], i < in_count ? in_vals[i] : vec4_zero);
  }
  const uint32_t exported_depth_var = spv.LocalVar(ptr_fn_f32);
  spv.Store(exported_depth_var, f_1);
  bool wrote_pos = false;
  uint32_t wrote_col_mask = 0u;

  auto clamp_f32_finite = [&](uint32_t sf) -> uint32_t {
    if (!opts.clamp_nan_inf) return sf;
    return spv.ExtOp(glsl, kGlslFClamp, f32_ty, {sf, f_flt_neg_max, f_flt_max});
  };

  auto load_const_vec4 = [&](uint32_t reg, bool dynamic_rel, bool use_a0) -> uint32_t {
    if (!dynamic_rel) {
      const uint32_t r = reg & 0xFFu;
      if (r >= bank_limit) return vec4_zero;  // OOB static constant yields 0.0
      const uint32_t c_idx = spv.ConstU32(u32_ty, r);
      return spv.Load(vec4_ty, spv.AccessChain(ptr_ubo_v4, ubo_var, {c_0, c_idx}));
    }
    const uint32_t addr = spv.Load(i32_ty, use_a0 ? a0_var : aL_var);
    const uint32_t base_i = spv.ConstI32(i32_ty, static_cast<int32_t>(reg & 0xFFu));
    const uint32_t idx_i = spv.Op(kOpIAdd, i32_ty, {base_i, addr});
    const uint32_t idx_u = spv.Op(kOpBitcast, u32_ty, {idx_i});
    // Unsigned bounds check covers both < 0 and >= bank_limit in a single OpULessThan.
    const uint32_t in_bounds = spv.Op(kOpULessThan, bool_ty, {idx_u, c_bank_limit});
    const uint32_t safe_idx = spv.Op(kOpSelect, u32_ty, {in_bounds, idx_u, c_0});
    const uint32_t loaded =
        spv.Load(vec4_ty, spv.AccessChain(ptr_ubo_v4, ubo_var, {c_0, safe_idx}));
    // SPIR-V 1.3 (Vulkan 1.1) requires Condition to be bvec4 when Result Type is vec4.
    const uint32_t in_bounds_v4 =
        spv.Op(kOpCompositeConstruct, bvec4_ty, {in_bounds, in_bounds, in_bounds, in_bounds});
    return spv.Op(kOpSelect, vec4_ty, {in_bounds_v4, loaded, vec4_zero});
  };

  auto read_src = [&](const DecodedAluInst& alu, int slot) -> uint32_t {
    const DecodedAluSrc& s = alu.src[slot];
    uint32_t val = 0;
    if (s.is_temp) {
      const uint32_t idx = std::min<uint32_t>(s.reg, gpr_count - 1u);
      val = spv.Load(vec4_ty, gprs[idx]);
    } else {
      const bool rel = (slot == 0) ? alu.const_0_relative
                                   : ((slot == 1) ? alu.const_1_relative
                                                  : (alu.const_0_relative && alu.const_1_relative));
      val = load_const_vec4(s.reg, rel, alu.const_addr_reg_relative);
    }
    if (s.abs_val) val = spv.ExtOp(glsl, kGlslFAbs, vec4_ty, {val});
    if (s.negate) val = spv.Op(kOpFNegate, vec4_ty, {val});
    return ApplySwizzle(spv, vec4_ty, val, s.swizzle);
  };

  // Emit structured SSA helper for a single decoded Xenos ALU instruction.
  auto emit_alu = [&](const DecodedAluInst& alu) {
    SpirvEmitter::IfBlock pred_blk{};
    if (alu.is_predicated) {
      const uint32_t p0_val = spv.Load(bool_ty, p0_var);
      const uint32_t cond =
          alu.pred_condition ? p0_val : spv.Op(kOpLogicalNot, bool_ty, {p0_val});
      pred_blk = spv.BeginIf(cond);
    }

    const bool vec_side_effect =
        (alu.vector_op >= XenosAluVectorOp::kSetpEqPush &&
         alu.vector_op <= XenosAluVectorOp::kKillNe) ||
        alu.vector_op == XenosAluVectorOp::kMaxA;
    if (alu.vector_write_mask != 0 || vec_side_effect) {
      const uint32_t s0 = read_src(alu, 0);
      const uint32_t s1 = read_src(alu, 1);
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
          const uint32_t s2 = read_src(alu, 2);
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
          const uint32_t s2 = read_src(alu, 2);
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
          const uint32_t sx = spv.Op(kOpCompositeExtract, f32_ty, {s0, 0u});
          const uint32_t sy = spv.Op(kOpCompositeExtract, f32_ty, {s0, 1u});
          const uint32_t sz = spv.Op(kOpCompositeExtract, f32_ty, {s0, 2u});
          const uint32_t ax = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sx});
          const uint32_t ay = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sy});
          const uint32_t az = spv.ExtOp(glsl, kGlslFAbs, f32_ty, {sz});
          const uint32_t f_2 = spv.ConstF32(f32_ty, 2.0f);
          const uint32_t use_z = spv.Op(kOpFOrdGreaterThanEqual, bool_ty,
                                        {az, spv.ExtOp(glsl, kGlslFMax, f32_ty, {ax, ay})});
          const uint32_t use_y = spv.Op(kOpFOrdGreaterThanEqual, bool_ty, {ay, ax});
          const uint32_t tc_xy =
              spv.Op(kOpSelect, f32_ty, {use_y, sz, spv.Op(kOpFNegate, f32_ty, {sy})});
          const uint32_t sc_xy = spv.Op(kOpSelect, f32_ty, {use_y, sx, sz});
          const uint32_t ma_xy = spv.Op(kOpSelect, f32_ty, {use_y, ay, ax});
          const uint32_t tc = spv.Op(kOpSelect, f32_ty,
                                     {use_z, spv.Op(kOpFNegate, f32_ty, {sy}), tc_xy});
          const uint32_t sc = spv.Op(kOpSelect, f32_ty, {use_z, sx, sc_xy});
          const uint32_t ma = spv.Op(kOpFMul, f32_ty,
                                     {f_2, spv.Op(kOpSelect, f32_ty, {use_z, az, ma_xy})});
          const uint32_t fid = spv.Op(kOpSelect, f32_ty,
                                      {use_z, spv.ConstF32(f32_ty, 4.0f),
                                       spv.Op(kOpSelect, f32_ty,
                                              {use_y, spv.ConstF32(f32_ty, 2.0f), f_0})});
          res = spv.Op(kOpCompositeConstruct, vec4_ty, {tc, sc, ma, fid});
          break;
        }
        case XenosAluVectorOp::kMaxA: {
          res = spv.ExtOp(glsl, kGlslFMax, vec4_ty, {s0, s1});
          const uint32_t ax_f = spv.Op(kOpCompositeExtract, f32_ty, {s0, 3u});
          const uint32_t floored = spv.ExtOp(glsl, kGlslFloor, f32_ty,
                                             {spv.Op(kOpFAdd, f32_ty, {ax_f, f_half})});
          const uint32_t as_i = spv.Op(kOpConvertFToS, i32_ty, {floored});
          const uint32_t lo_ok = spv.Op(kOpSLessThan, bool_ty, {as_i, i_min_addr});
          const uint32_t clamped_lo = spv.Op(kOpSelect, i32_ty, {lo_ok, i_min_addr, as_i});
          const uint32_t hi_ok = spv.Op(kOpSLessThan, bool_ty, {i_max_addr, clamped_lo});
          const uint32_t a0_clamped =
              spv.Op(kOpSelect, i32_ty, {hi_ok, i_max_addr, clamped_lo});
          spv.Store(a0_var, a0_clamped);
          break;
        }
        case XenosAluVectorOp::kDst: {
          const uint32_t s0y = spv.Op(kOpCompositeExtract, f32_ty, {s0, 1u});
          const uint32_t s1y = spv.Op(kOpCompositeExtract, f32_ty, {s1, 1u});
          const uint32_t s0z = spv.Op(kOpCompositeExtract, f32_ty, {s0, 2u});
          const uint32_t s1w = spv.Op(kOpCompositeExtract, f32_ty, {s1, 3u});
          const uint32_t dy = spv.Op(kOpFMul, f32_ty, {s0y, s1y});
          res = spv.Op(kOpCompositeConstruct, vec4_ty, {f_1, dy, s0z, s1w});
          break;
        }
        case XenosAluVectorOp::kCndEq: {
          const uint32_t s2 = read_src(alu, 2);
          const uint32_t cmp = spv.Op(kOpFOrdEqual, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kCndGe: {
          const uint32_t s2 = read_src(alu, 2);
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThanEqual, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kCndGt: {
          const uint32_t s2 = read_src(alu, 2);
          const uint32_t cmp = spv.Op(kOpFOrdGreaterThan, bvec4_ty, {s0, vec4_zero});
          res = spv.Op(kOpSelect, vec4_ty, {cmp, s1, s2});
          break;
        }
        case XenosAluVectorOp::kSetpEqPush:
        case XenosAluVectorOp::kSetpNePush:
        case XenosAluVectorOp::kSetpGtPush:
        case XenosAluVectorOp::kSetpGePush: {
          uint16_t cmp_op = kOpFOrdEqual;
          if (alu.vector_op == XenosAluVectorOp::kSetpNePush) cmp_op = kOpFOrdNotEqual;
          else if (alu.vector_op == XenosAluVectorOp::kSetpGtPush) cmp_op = kOpFOrdGreaterThan;
          else if (alu.vector_op == XenosAluVectorOp::kSetpGePush)
            cmp_op = kOpFOrdGreaterThanEqual;
          const uint32_t s0w = spv.Op(kOpCompositeExtract, f32_ty, {s0, 3u});
          const uint32_t s1w = spv.Op(kOpCompositeExtract, f32_ty, {s1, 3u});
          const uint32_t s0x = spv.Op(kOpCompositeExtract, f32_ty, {s0, 0u});
          const uint32_t s1x = spv.Op(kOpCompositeExtract, f32_ty, {s1, 0u});
          const uint32_t cond_w = spv.Op(cmp_op, bool_ty, {s0w, f_0});
          const uint32_t cond_w1 = spv.Op(cmp_op, bool_ty, {s1w, f_0});
          const uint32_t p_new = spv.Op(kOpLogicalAnd, bool_ty, {cond_w, cond_w1});
          spv.Store(p0_var, p_new);
          const uint32_t px_0 = spv.Op(cmp_op, bool_ty, {s0x, f_0});
          const uint32_t px_1 = spv.Op(cmp_op, bool_ty, {s1x, f_0});
          const uint32_t both_x = spv.Op(kOpLogicalAnd, bool_ty, {px_0, px_1});
          const uint32_t push_val = spv.Op(kOpSelect, f32_ty, {both_x, f_0, spv.Op(kOpFAdd, f32_ty, {s0x, f_1})});
          res = SplatFloat(spv, vec4_ty, push_val);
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
      if (alu.vector_write_mask != 0) {
        if (alu.is_export) {
          if (stage == ShaderStage::kVertex && alu.vector_dest == 62u) {
            const uint32_t prev = spv.Load(vec4_ty, exported_pos_var);
            spv.Store(exported_pos_var,
                      ApplyWriteMask(spv, vec4_ty, prev, res, alu.vector_write_mask));
            wrote_pos = true;
          } else if (stage == ShaderStage::kVertex && alu.vector_dest < out_interps.size()) {
            const uint32_t prev = spv.Load(vec4_ty, exported_interp_vars[alu.vector_dest]);
            spv.Store(exported_interp_vars[alu.vector_dest],
                      ApplyWriteMask(spv, vec4_ty, prev, res, alu.vector_write_mask));
            wrote_col_mask |= (1u << alu.vector_dest);
          } else if (stage == ShaderStage::kPixel && alu.vector_dest == 61u && out_depth != 0) {
            spv.Store(exported_depth_var, spv.Op(kOpCompositeExtract, f32_ty, {res, 0u}));
          } else {
            const uint32_t mrt = (alu.vector_dest < 4u && out_cols[alu.vector_dest] != 0)
                                     ? alu.vector_dest
                                     : 0u;
            const uint32_t prev = spv.Load(vec4_ty, exported_col_vars[mrt]);
            spv.Store(exported_col_vars[mrt],
                      ApplyWriteMask(spv, vec4_ty, prev, res, alu.vector_write_mask));
            wrote_col_mask |= (1u << mrt);
          }
        } else {
          const uint32_t dst_idx = std::min<uint32_t>(alu.vector_dest, gpr_count - 1u);
          const uint32_t prev = spv.Load(vec4_ty, gprs[dst_idx]);
          spv.Store(gprs[dst_idx], ApplyWriteMask(spv, vec4_ty, prev, res, alu.vector_write_mask));
        }
      }
    }

    const bool scalar_side_effect =
        (alu.scalar_op >= XenosAluScalarOp::kSetpEq &&
         alu.scalar_op <= XenosAluScalarOp::kKillsOne) ||
        alu.scalar_op == XenosAluScalarOp::kMaxAs ||
        alu.scalar_op == XenosAluScalarOp::kMaxAsf;
    if (alu.scalar_op != XenosAluScalarOp::kRetainPrev &&
        (alu.scalar_write_mask != 0 || scalar_side_effect)) {
      const uint32_t s2 = read_src(alu, 2);
      const uint32_t sa = spv.Op(kOpCompositeExtract, f32_ty, {s2, 0u});
      const uint32_t sb = spv.Op(kOpCompositeExtract, f32_ty, {s2, 1u});
      const uint32_t prev_ps = spv.Load(f32_ty, ps_var);
      uint32_t sf = sa;
      switch (alu.scalar_op) {
        case XenosAluScalarOp::kAdds: sf = spv.Op(kOpFAdd, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kAddsPrev: sf = spv.Op(kOpFAdd, f32_ty, {prev_ps, sa}); break;
        case XenosAluScalarOp::kSubs: sf = spv.Op(kOpFSub, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kSubsPrev: sf = spv.Op(kOpFSub, f32_ty, {sa, prev_ps}); break;
        case XenosAluScalarOp::kMuls: sf = spv.Op(kOpFMul, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMulsPrev: sf = spv.Op(kOpFMul, f32_ty, {prev_ps, sa}); break;
        case XenosAluScalarOp::kMulsPrev2: {
          const uint32_t sq = spv.Op(kOpFMul, f32_ty, {sa, sa});
          sf = spv.Op(kOpFMul, f32_ty, {prev_ps, sq});
          break;
        }
        case XenosAluScalarOp::kMulsc0:
        case XenosAluScalarOp::kMulsc1:
        case XenosAluScalarOp::kAddsc0:
        case XenosAluScalarOp::kAddsc1:
        case XenosAluScalarOp::kSubsc0:
        case XenosAluScalarOp::kSubsc1: {
          const uint8_t creg = alu.ScalarConstReg1();
          const uint32_t cvec =
              load_const_vec4(creg, alu.const_1_relative, alu.const_addr_reg_relative);
          const uint32_t sc = spv.Op(kOpCompositeExtract, f32_ty,
                                     {cvec, static_cast<uint32_t>(alu.src[2].swizzle & 3u)});
          if (alu.scalar_op == XenosAluScalarOp::kMulsc0 ||
              alu.scalar_op == XenosAluScalarOp::kMulsc1) {
            sf = spv.Op(kOpFMul, f32_ty, {sa, sc});
          } else if (alu.scalar_op == XenosAluScalarOp::kAddsc0 ||
                     alu.scalar_op == XenosAluScalarOp::kAddsc1) {
            sf = spv.Op(kOpFAdd, f32_ty, {sa, sc});
          } else {
            sf = spv.Op(kOpFSub, f32_ty, {sa, sc});
          }
          break;
        }
        case XenosAluScalarOp::kMaxs: sf = spv.ExtOp(glsl, kGlslFMax, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMins: sf = spv.ExtOp(glsl, kGlslFMin, f32_ty, {sa, sb}); break;
        case XenosAluScalarOp::kMaxAs:
        case XenosAluScalarOp::kMaxAsf: {
          const uint32_t floored =
              (alu.scalar_op == XenosAluScalarOp::kMaxAsf)
                  ? spv.ExtOp(glsl, kGlslFloor, f32_ty, {sa})
                  : spv.ExtOp(glsl, kGlslFloor, f32_ty,
                              {spv.Op(kOpFAdd, f32_ty, {sa, f_half})});
          const uint32_t as_i = spv.Op(kOpConvertFToS, i32_ty, {floored});
          const uint32_t lo_ok = spv.Op(kOpSLessThan, bool_ty, {as_i, i_min_addr});
          const uint32_t cl_lo = spv.Op(kOpSelect, i32_ty, {lo_ok, i_min_addr, as_i});
          const uint32_t hi_ok = spv.Op(kOpSLessThan, bool_ty, {i_max_addr, cl_lo});
          spv.Store(a0_var, spv.Op(kOpSelect, i32_ty, {hi_ok, i_max_addr, cl_lo}));
          sf = spv.ExtOp(glsl, kGlslFMax, f32_ty, {sa, sb});
          break;
        }
        case XenosAluScalarOp::kRcp:
        case XenosAluScalarOp::kRcpf:
        case XenosAluScalarOp::kRcpc:
          sf = clamp_f32_finite(spv.Op(kOpFDiv, f32_ty, {f_1, sa}));
          break;
        case XenosAluScalarOp::kRsq:
        case XenosAluScalarOp::kRsqf:
        case XenosAluScalarOp::kRsqc:
          sf = clamp_f32_finite(spv.ExtOp(glsl, kGlslInverseSqrt, f32_ty, {sa}));
          break;
        case XenosAluScalarOp::kSqrt: sf = spv.ExtOp(glsl, kGlslSqrt, f32_ty, {sa}); break;
        case XenosAluScalarOp::kExp: sf = spv.ExtOp(glsl, kGlslExp2, f32_ty, {sa}); break;
        case XenosAluScalarOp::kLog:
        case XenosAluScalarOp::kLogc:
          sf = clamp_f32_finite(spv.ExtOp(glsl, kGlslLog2, f32_ty, {sa}));
          break;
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
        case XenosAluScalarOp::kSetpEq:
        case XenosAluScalarOp::kSetpNe:
        case XenosAluScalarOp::kSetpGt:
        case XenosAluScalarOp::kSetpGe: {
          uint16_t cmp_op = kOpFOrdEqual;
          if (alu.scalar_op == XenosAluScalarOp::kSetpNe) cmp_op = kOpFOrdNotEqual;
          else if (alu.scalar_op == XenosAluScalarOp::kSetpGt) cmp_op = kOpFOrdGreaterThan;
          else if (alu.scalar_op == XenosAluScalarOp::kSetpGe) cmp_op = kOpFOrdGreaterThanEqual;
          const uint32_t p_new = spv.Op(cmp_op, bool_ty, {sa, f_0});
          spv.Store(p0_var, p_new);
          sf = spv.Op(kOpSelect, f32_ty, {p_new, f_0, f_1});
          break;
        }
        case XenosAluScalarOp::kSetpInv: {
          const uint32_t p_new = spv.Op(kOpFOrdEqual, bool_ty, {sa, f_1});
          spv.Store(p0_var, p_new);
          sf = spv.Op(kOpSelect, f32_ty, {p_new, f_0, f_1});
          break;
        }
        case XenosAluScalarOp::kSetpPop: {
          const uint32_t sub = spv.Op(kOpFSub, f32_ty, {sa, f_1});
          const uint32_t eq0 = spv.Op(kOpFOrdEqual, bool_ty, {sub, f_0});
          spv.Store(p0_var, eq0);
          sf = spv.Op(kOpSelect, f32_ty, {eq0, f_0, sub});
          break;
        }
        case XenosAluScalarOp::kSetpClr:
          spv.Store(p0_var, b_false);
          sf = f_1;
          break;
        case XenosAluScalarOp::kSetpRstr: {
          const uint32_t eq0 = spv.Op(kOpFOrdEqual, bool_ty, {sa, f_0});
          spv.Store(p0_var, eq0);
          sf = spv.Op(kOpSelect, f32_ty, {eq0, f_0, sa});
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
      if (alu.scalar_clamp) {
        sf = spv.ExtOp(glsl, kGlslFClamp, f32_ty, {sf, f_0, f_1});
      }
      spv.Store(ps_var, sf);
      if (alu.scalar_write_mask != 0) {
        uint32_t res = SplatFloat(spv, vec4_ty, sf);
        if (!alu.is_export) {
          const uint32_t dst_idx = std::min<uint32_t>(alu.scalar_dest, gpr_count - 1u);
          const uint32_t prev = spv.Load(vec4_ty, gprs[dst_idx]);
          spv.Store(gprs[dst_idx], ApplyWriteMask(spv, vec4_ty, prev, res, alu.scalar_write_mask));
        } else if (stage == ShaderStage::kVertex && alu.vector_dest == 62u) {
          const uint32_t prev = spv.Load(vec4_ty, exported_pos_var);
          spv.Store(exported_pos_var,
                    ApplyWriteMask(spv, vec4_ty, prev, res, alu.scalar_write_mask));
          wrote_pos = true;
        } else if (stage == ShaderStage::kPixel && alu.scalar_dest == 61u && out_depth != 0) {
          spv.Store(exported_depth_var, sf);
        } else {
          const uint32_t prev = spv.Load(vec4_ty, exported_col_vars[0]);
          spv.Store(exported_col_vars[0],
                    ApplyWriteMask(spv, vec4_ty, prev, res, alu.scalar_write_mask));
          wrote_col_mask |= 1u;
        }
      }
    }

    if (alu.is_predicated) {
      spv.EndIf(pred_blk);
    }
  };

  auto emit_tex_fetch = [&](const DecodedTexFetch& tf) {
    if (stage != ShaderStage::kPixel) return;
    const uint32_t slot = tf.const_index;
    if (slot >= 16u || sampler_vars[slot] == 0) return;
    const uint32_t uv = spv.Op(kOpVectorShuffle, vec2_ty, {in0_val, in0_val, 0u, 1u});
    const uint32_t samp = spv.Load(sampled_img_ty, sampler_vars[slot]);
    const uint32_t dst_idx = std::min<uint32_t>(tf.dst_reg, gpr_count - 1u);
    const uint32_t prev_dst = spv.Load(vec4_ty, gprs[dst_idx]);
    if (tf.opcode == static_cast<uint8_t>(XenosFetchOpcode::kGetTextureWeights)) {
      // XenosRecomp getWeights2D: fract(uv * vec2(textureSize(s, 0)) - 0.5) -> .xy00
      const uint32_t raw_img = spv.Op(kOpImage, img_2d_ty, {samp});
      const uint32_t isize = spv.Op(kOpImageQuerySizeLod, ivec2_ty, {raw_img, i_0});
      const uint32_t fsize = spv.Op(kOpConvertSToF, vec2_ty, {isize});
      const uint32_t scaled = spv.Op(kOpFMul, vec2_ty, {uv, fsize});
      const uint32_t shifted = spv.Op(kOpFSub, vec2_ty, {scaled, vec2_half});
      const uint32_t w2 = spv.ExtOp(glsl, kGlslFract, vec2_ty, {shifted});
      const uint32_t wx = spv.Op(kOpCompositeExtract, f32_ty, {w2, 0u});
      const uint32_t wy = spv.Op(kOpCompositeExtract, f32_ty, {w2, 1u});
      const uint32_t weights = spv.Op(kOpCompositeConstruct, vec4_ty, {wx, wy, f_0, f_0});
      spv.Store(gprs[dst_idx], weights);
    } else {
      const uint32_t src_idx = std::min<uint32_t>(tf.src_reg, gpr_count - 1u);
      const uint32_t coord_gpr = spv.Load(vec4_ty, gprs[src_idx]);
      const uint32_t coord_uv = spv.Op(kOpVectorShuffle, vec2_ty,
                                       {coord_gpr, coord_gpr,
                                        static_cast<uint32_t>(tf.src_swizzle & 3u),
                                        static_cast<uint32_t>((tf.src_swizzle >> 2) & 3u)});
      (void)coord_uv;
      const uint32_t texel = spv.Op(kOpImageSampleImplicitLod, vec4_ty, {samp, uv});
      uint32_t ch[4]{};
      for (int c = 0; c < 4; ++c) {
        const uint32_t mode = (tf.dst_swizzle >> (c * 3)) & 0x7u;
        if (mode < 4u) ch[c] = spv.Op(kOpCompositeExtract, f32_ty, {texel, mode});
        else if (mode == 4u) ch[c] = f_0;
        else if (mode == 5u) ch[c] = f_1;
        else ch[c] = spv.Op(kOpCompositeExtract, f32_ty, {prev_dst, static_cast<uint32_t>(c)});
      }
      const uint32_t swiz_texel =
          spv.Op(kOpCompositeConstruct, vec4_ty, {ch[0], ch[1], ch[2], ch[3]});
      spv.Store(gprs[dst_idx], swiz_texel);
      const uint32_t cur_col0 = spv.Load(vec4_ty, exported_col_vars[0]);
      spv.Store(exported_col_vars[0], spv.Op(kOpFMul, vec4_ty, {cur_col0, swiz_texel}));
      wrote_col_mask |= 1u;
    }
  };

  auto emit_cf_body = [&](const ScannedCfBlock& blk) {
    const bool cf_pred =
        (blk.cf.opcode == XenosCfOpcode::kCondExecPred ||
         blk.cf.opcode == XenosCfOpcode::kCondExecPredEnd ||
         blk.cf.opcode == XenosCfOpcode::kCondExecPredClean ||
         blk.cf.opcode == XenosCfOpcode::kCondExecPredCleanEnd);
    SpirvEmitter::IfBlock cf_if{};
    if (cf_pred) {
      const uint32_t p0_val = spv.Load(bool_ty, p0_var);
      const uint32_t cond =
          blk.cf.condition ? p0_val : spv.Op(kOpLogicalNot, bool_ty, {p0_val});
      cf_if = spv.BeginIf(cond);
    }
    for (const DecodedAluInst& alu : blk.alus) emit_alu(alu);
    for (const DecodedTexFetch& tf : blk.tex_fetches) emit_tex_fetch(tf);
    if (cf_pred) spv.EndIf(cf_if);
  };

  if (out.simple_control_flow && !scan.cf_blocks.empty()) {
    // Flattened structured control flow with XenosRecomp-style ifEndLabels bracket closing.
    std::vector<SpirvEmitter::IfBlock> open_ifs;
    for (const ScannedCfBlock& blk : scan.cf_blocks) {
      auto end_it = scan.if_end_labels.find(blk.pc);
      if (end_it != scan.if_end_labels.end()) {
        for (uint32_t k = 0; k < end_it->second && !open_ifs.empty(); ++k) {
          spv.EndIf(open_ifs.back());
          open_ifs.pop_back();
        }
      }
      if (blk.cf.opcode == XenosCfOpcode::kCondJmp && !blk.cf.is_unconditional) {
        const uint32_t p0_val = spv.Load(bool_ty, p0_var);
        const uint32_t body_cond = blk.cf.is_predicated
                                       ? (blk.cf.condition ? spv.Op(kOpLogicalNot, bool_ty, {p0_val})
                                                           : p0_val)
                                       : b_true;
        open_ifs.push_back(spv.BeginIf(body_cond));
      } else if (blk.cf.is_exec()) {
        emit_cf_body(blk);
      }
    }
    while (!open_ifs.empty()) {
      spv.EndIf(open_ifs.back());
      open_ifs.pop_back();
    }
  } else {
    // General CF dispatcher: while (!done && iter < 1024) { switch (pc) { ... } }
    out.used_general_cf_loop = true;
    const uint32_t pc_var = spv.LocalVar(ptr_fn_i32);
    const uint32_t iter_var = spv.LocalVar(ptr_fn_i32);
    const uint32_t done_var = spv.LocalVar(ptr_fn_bool);
    const uint32_t i_1 = spv.ConstI32(i32_ty, 1);
    const uint32_t i_max_steps = spv.ConstI32(i32_ty, 1024);
    spv.Store(pc_var, i_0);
    spv.Store(iter_var, i_0);
    spv.Store(done_var, b_false);

    const uint32_t loop_hdr = spv.AllocId();
    const uint32_t loop_body = spv.AllocId();
    const uint32_t loop_cont = spv.AllocId();
    const uint32_t loop_merge = spv.AllocId();
    spv.EmitBranch(loop_hdr);
    spv.EmitLabel(loop_hdr);
    const uint32_t not_done = spv.Op(kOpLogicalNot, bool_ty, {spv.Load(bool_ty, done_var)});
    const uint32_t under_cap =
        spv.Op(kOpSLessThan, bool_ty, {spv.Load(i32_ty, iter_var), i_max_steps});
    const uint32_t keep_going = spv.Op(kOpLogicalAnd, bool_ty, {not_done, under_cap});
    spv.EmitLoopMerge(loop_merge, loop_cont);
    spv.EmitBranchCond(keep_going, loop_body, loop_merge);

    spv.EmitLabel(loop_body);
    spv.Store(iter_var, spv.Op(kOpIAdd, i32_ty, {spv.Load(i32_ty, iter_var), i_1}));
    const uint32_t cur_pc = spv.Load(i32_ty, pc_var);
    const uint32_t sw_default = spv.AllocId();
    const uint32_t sw_merge = spv.AllocId();
    std::vector<std::pair<uint32_t, uint32_t>> sw_cases;
    sw_cases.reserve(scan.cf_blocks.size());
    for (const ScannedCfBlock& blk : scan.cf_blocks) {
      sw_cases.emplace_back(blk.pc, spv.AllocId());
    }
    spv.EmitSelectionMerge(sw_merge);
    spv.EmitSwitch(cur_pc, sw_default, sw_cases);

    for (size_t idx = 0; idx < scan.cf_blocks.size(); ++idx) {
      const ScannedCfBlock& blk = scan.cf_blocks[idx];
      spv.EmitLabel(sw_cases[idx].second);
      const uint32_t c_next_pc = spv.ConstI32(i32_ty, static_cast<int32_t>(blk.pc + 1u));
      if (blk.cf.is_exec()) {
        emit_cf_body(blk);
        spv.Store(pc_var, c_next_pc);
        if (blk.cf.end_of_shader) spv.Store(done_var, b_true);
      } else if (blk.cf.opcode == XenosCfOpcode::kLoopStart) {
        spv.Store(aL_var, i_0);
        spv.Store(pc_var, c_next_pc);
      } else if (blk.cf.opcode == XenosCfOpcode::kLoopEnd) {
        const uint32_t next_aL = spv.Op(kOpIAdd, i32_ty, {spv.Load(i32_ty, aL_var), i_1});
        spv.Store(aL_var, next_aL);
        const uint32_t c_target = spv.ConstI32(i32_ty, static_cast<int32_t>(blk.cf.address));
        const uint32_t loop_again = spv.Op(kOpSLessThan, bool_ty, {next_aL, i_1});
        spv.Store(pc_var, spv.Op(kOpSelect, i32_ty, {loop_again, c_target, c_next_pc}));
      } else if (blk.cf.opcode == XenosCfOpcode::kCondJmp) {
        const uint32_t c_target = spv.ConstI32(i32_ty, static_cast<int32_t>(blk.cf.address));
        if (blk.cf.is_unconditional) {
          spv.Store(pc_var, c_target);
        } else {
          const uint32_t p0_val = spv.Load(bool_ty, p0_var);
          const uint32_t taken =
              blk.cf.is_predicated
                  ? (blk.cf.condition ? p0_val : spv.Op(kOpLogicalNot, bool_ty, {p0_val}))
                  : b_false;
          spv.Store(pc_var, spv.Op(kOpSelect, i32_ty, {taken, c_target, c_next_pc}));
        }
      } else if (blk.cf.opcode == XenosCfOpcode::kReturn) {
        spv.Store(done_var, b_true);
      } else {
        spv.Store(pc_var, c_next_pc);
      }
      spv.EmitBranch(sw_merge);
    }

    spv.EmitLabel(sw_default);
    spv.Store(done_var, b_true);
    spv.EmitBranch(sw_merge);

    spv.EmitLabel(sw_merge);
    spv.EmitBranch(loop_cont);
    spv.EmitLabel(loop_cont);
    spv.EmitBranch(loop_hdr);
    spv.EmitLabel(loop_merge);
  }

  if (stage == ShaderStage::kVertex) {
    uint32_t final_pos = wrote_pos ? spv.Load(vec4_ty, exported_pos_var) : spv.Load(vec4_ty, gprs[0]);
    if (opts.emit_half_pixel_offset) {
      const uint32_t c_2 = spv.ConstU32(u32_ty, 2u);
      const uint32_t c_3 = spv.ConstU32(u32_ty, 3u);
      const uint32_t hpx = spv.Load(f32_ty, spv.AccessChain(ptr_push_f32, push_var, {c_2}));
      const uint32_t hpy = spv.Load(f32_ty, spv.AccessChain(ptr_push_f32, push_var, {c_3}));
      const uint32_t ow = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 3u});
      const uint32_t ox = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 0u});
      const uint32_t oy = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 1u});
      const uint32_t oz = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 2u});
      const uint32_t nx = spv.Op(kOpFAdd, f32_ty, {ox, spv.Op(kOpFMul, f32_ty, {hpx, ow})});
      const uint32_t ny = spv.Op(kOpFAdd, f32_ty, {oy, spv.Op(kOpFMul, f32_ty, {hpy, ow})});
      final_pos = spv.Op(kOpCompositeConstruct, vec4_ty, {nx, ny, oz, ow});
    }
    if (opts.emit_invert_clip_y) {
      const uint32_t ox = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 0u});
      const uint32_t oy = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 1u});
      const uint32_t oz = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 2u});
      const uint32_t ow = spv.Op(kOpCompositeExtract, f32_ty, {final_pos, 3u});
      final_pos = spv.Op(kOpCompositeConstruct, vec4_ty,
                         {ox, spv.Op(kOpFNegate, f32_ty, {oy}), oz, ow});
    }
    spv.Store(out_pos, final_pos);

    for (size_t i = 0; i < out_interps.size(); ++i) {
      uint32_t v = ((wrote_col_mask & (1u << i)) != 0u)
                       ? spv.Load(vec4_ty, exported_interp_vars[i])
                       : spv.Load(vec4_ty, gprs[std::min<size_t>(i, gprs.size() - 1u)]);
      if ((opts.swapped_texcoord_mask & (1u << i)) != 0u ||
          (i == 0 && opts.swapped_texcoord_mask != 0u)) {
        v = spv.Op(kOpVectorShuffle, vec4_ty, {v, v, 1u, 0u, 3u, 2u});
      }
      spv.Store(out_interps[i], v);
    }
  } else {
    if (opts.use_hw_cubemap && cube_sampler_var != 0) {
      const uint32_t cube_dir = spv.Op(kOpVectorShuffle, vec3_ty, {in0_val, in0_val, 0u, 1u, 2u});
      const uint32_t cube_samp = spv.Load(cube_sampled_ty, cube_sampler_var);
      const uint32_t env = spv.Op(kOpImageSampleImplicitLod, vec4_ty, {cube_samp, cube_dir});
      const uint32_t cur0 = spv.Load(vec4_ty, exported_col_vars[0]);
      spv.Store(exported_col_vars[0], spv.Op(kOpFMul, vec4_ty, {cur0, env}));
      wrote_col_mask |= 1u;
    }
    uint32_t col0 = (wrote_col_mask & 1u) != 0u ? spv.Load(vec4_ty, exported_col_vars[0])
                                                : spv.Load(vec4_ty, gprs[0]);
    if (opts.emit_alpha_to_coverage_spec && spec_flags_id != 0) {
      const uint32_t a2c_bit = spv.ConstU32(u32_ty, xenos_spec::kAlphaToCoverage);
      const uint32_t a2c_en =
          spv.Op(kOpINotEqual, bool_ty,
                 {spv.Op(kOpBitwiseAnd, u32_ty, {spec_flags_id, a2c_bit}), c_0});
      const uint32_t r = spv.Op(kOpCompositeExtract, f32_ty, {col0, 0u});
      const uint32_t g = spv.Op(kOpCompositeExtract, f32_ty, {col0, 1u});
      const uint32_t b = spv.Op(kOpCompositeExtract, f32_ty, {col0, 2u});
      const uint32_t a = spv.Op(kOpCompositeExtract, f32_ty, {col0, 3u});
      const uint32_t fw = spv.Op(kOpFwidth, f32_ty, {a});
      const uint32_t denom = spv.ExtOp(glsl, kGlslFMax, f32_ty, {fw, f_eps});
      const uint32_t shifted = spv.Op(kOpFSub, f32_ty, {a, f_half});
      const uint32_t div = spv.Op(kOpFDiv, f32_ty, {shifted, denom});
      const uint32_t cov = spv.ExtOp(glsl, kGlslFClamp, f32_ty,
                                     {spv.Op(kOpFAdd, f32_ty, {div, f_half}), f_0, f_1});
      const uint32_t final_a = spv.Op(kOpSelect, f32_ty, {a2c_en, cov, a});
      col0 = spv.Op(kOpCompositeConstruct, vec4_ty, {r, g, b, final_a});
    }
    if (opts.emit_alpha_test_spec && spec_flags_id != 0) {
      const uint32_t bit = spv.ConstU32(u32_ty, xenos_spec::kAlphaTest);
      const uint32_t masked = spv.Op(kOpBitwiseAnd, u32_ty, {spec_flags_id, bit});
      const uint32_t enabled = spv.Op(kOpINotEqual, bool_ty, {masked, c_0});
      const uint32_t alpha = spv.Op(kOpCompositeExtract, f32_ty, {col0, 3u});
      const uint32_t alpha_fail = spv.Op(kOpFOrdGreaterThan, bool_ty, {f_half, alpha});
      const uint32_t kill_and_enabled = spv.Op(kOpSelect, bool_ty, {enabled, alpha_fail, b_false});
      spv.EmitKillIf(kill_and_enabled);
    }
    spv.Store(out_cols[0], col0);
    for (uint32_t c = 1u; c < 4u; ++c) {
      if (out_cols[c] != 0) {
        spv.Store(out_cols[c], spv.Load(vec4_ty, exported_col_vars[c]));
      }
    }
    if (out_depth != 0) {
      spv.Store(out_depth, spv.Load(f32_ty, exported_depth_var));
    }
  }
  spv.EndMain();

  out.spirv = spv.Finalize();
  out.used_fallback = false;
  out.note = "translated Xenos ALU/CF to SPIR-V 1.3";
  return true;
}

}  // namespace mcla::d3d9_vk
