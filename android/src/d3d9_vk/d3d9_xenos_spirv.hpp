#pragma once
// Clean-room Xbox 360 Xenos microcode decoder and pure-C++ SPIR-V 1.3 binary emitter.
// Targets core Vulkan 1.1 (no external glslang/shaderc dependency) and matches our
// descriptor_bindings layout:
//   set=0, binding=0     : VsConstants { vec4 c[256]; }
//   set=0, binding=1     : PsConstants { vec4 c[256]; }
//   set=0, binding=2..17 : sampler2D slots (declared on demand)
//   push_constant        : DrawPushConstants (16 bytes)

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "d3d9_shader_cache.hpp"

namespace mcla::d3d9_vk {

// Authentic Xenos control-flow opcodes (format/ucode.h).
enum class XenosCfOpcode : uint32_t {
  kNop = 0,
  kExec = 1,
  kExecEnd = 2,
  kCondExec = 3,
  kCondExecEnd = 4,
  kCondExecPred = 5,
  kCondExecPredEnd = 6,
  kLoopStart = 7,
  kLoopEnd = 8,
  kCondCall = 9,
  kReturn = 10,
  kCondJmp = 11,
  kAlloc = 12,
  kCondExecPredClean = 13,
  kCondExecPredCleanEnd = 14,
  kMarkVsFetchDone = 15,
};

// Authentic Xenos ALU vector opcodes (format/ucode.h).
enum class XenosAluVectorOp : uint32_t {
  kAdd = 0,
  kMul = 1,
  kMax = 2,
  kMin = 3,
  kSeq = 4,
  kSgt = 5,
  kSge = 6,
  kSne = 7,
  kFrc = 8,
  kTrunc = 9,
  kFloor = 10,
  kMad = 11,
  kCndEq = 12,
  kCndGe = 13,
  kCndGt = 14,
  kDp4 = 15,
  kDp3 = 16,
  kDp2Add = 17,
  kCube = 18,
  kMax4 = 19,
  kSetpEqPush = 20,
  kSetpNePush = 21,
  kSetpGtPush = 22,
  kSetpGePush = 23,
  kKillEq = 24,
  kKillGt = 25,
  kKillGe = 26,
  kKillNe = 27,
  kDst = 28,
  kMaxA = 29,
};

// Authentic Xenos ALU scalar opcodes (format/ucode.h, key subset).
enum class XenosAluScalarOp : uint32_t {
  kAdds = 0,
  kAddsPrev = 1,
  kMuls = 2,
  kMulsPrev = 3,
  kMulsPrev2 = 4,
  kMaxs = 5,
  kMins = 6,
  kSeqs = 7,
  kSgts = 8,
  kSges = 9,
  kSnes = 10,
  kFrcs = 11,
  kTruncs = 12,
  kFloors = 13,
  kExp = 14,
  kLogc = 15,
  kLog = 16,
  kRcpc = 17,
  kRcpf = 18,
  kRcp = 19,
  kRsqc = 20,
  kRsqf = 21,
  kRsq = 22,
  kMaxAs = 23,
  kMaxAsf = 24,
  kSubs = 25,
  kSubsPrev = 26,
  kSetpEq = 27,
  kSetpNe = 28,
  kSetpGt = 29,
  kSetpGe = 30,
  kSetpInv = 31,
  kSetpPop = 32,
  kSetpClr = 33,
  kSetpRstr = 34,
  kKillsEq = 35,
  kKillsGt = 36,
  kKillsGe = 37,
  kKillsNe = 38,
  kKillsOne = 39,
  kSqrt = 40,
  kRetainPrev = 42,
  kSin = 44,
  kCos = 45,
};

struct DecodedCfInst {
  XenosCfOpcode opcode = XenosCfOpcode::kNop;
  uint32_t address = 0;
  uint32_t count = 0;
  uint32_t sequence = 0;
  bool end_of_shader = false;
  bool is_exec() const {
    return opcode == XenosCfOpcode::kExec || opcode == XenosCfOpcode::kExecEnd ||
           opcode == XenosCfOpcode::kCondExec || opcode == XenosCfOpcode::kCondExecEnd ||
           opcode == XenosCfOpcode::kCondExecPred || opcode == XenosCfOpcode::kCondExecPredEnd ||
           opcode == XenosCfOpcode::kCondExecPredClean ||
           opcode == XenosCfOpcode::kCondExecPredCleanEnd;
  }
  bool is_fetch_slot(uint32_t idx) const { return ((sequence >> (idx * 2u)) & 1u) != 0u; }
};

struct DecodedAluSrc {
  uint8_t reg = 0;
  uint8_t swizzle = 0;  // Component-relative 2-bit-per-channel Xenos swizzle
  bool is_temp = false;
  bool negate = false;
  bool abs_val = false;
};

struct DecodedAluInst {
  uint8_t vector_dest = 0;
  uint8_t scalar_dest = 0;
  uint8_t vector_write_mask = 0;
  uint8_t scalar_write_mask = 0;
  bool is_export = false;
  bool vector_clamp = false;
  bool scalar_clamp = false;
  XenosAluVectorOp vector_op = XenosAluVectorOp::kMax;
  XenosAluScalarOp scalar_op = XenosAluScalarOp::kRetainPrev;
  DecodedAluSrc src[3]{};
};

struct XenosTranslateResult {
  bool used_fallback = false;
  bool simple_control_flow = true;
  uint32_t spec_constants_mask = 0;
  uint32_t cf_count = 0;
  uint32_t alu_count = 0;
  uint32_t fetch_count = 0;
  uint32_t texture_slot_mask = 0;
  uint32_t interpolator_mask = 0;
  uint32_t vertex_input_count = 1;
  std::vector<uint32_t> spirv;
  std::string note;
};

// XenosRecomp-inspired specialization constant bits (SPIR-V SpecId 0).
namespace xenos_spec {
constexpr uint32_t kR11G11B10Normal = 1u << 0;
constexpr uint32_t kAlphaTest = 1u << 1;
constexpr uint32_t kSwappedTexcoords = 1u << 2;
constexpr uint32_t kHalfPixelOffset = 1u << 3;
constexpr uint32_t kReverseZ = 1u << 4;
}  // namespace xenos_spec

struct XenosTranslateOptions {
  bool use_hw_cubemap = false;          // Emits TextureCube (Dim=Cube) instead of face math
  bool emit_alpha_test_spec = false;    // Emits SpecId-0-guarded alpha-test OpKill in PS
  bool emit_half_pixel_offset = false;  // Applies Xenos half-pixel offset via push constants in VS
  uint32_t swapped_texcoord_mask = 0;   // Re-swizzles 16-bit TEXCOORD (.yxwz) after flat-32 swap
};

// Returns true when CF stream contains no loops, calls, or jumps (safe to flatten).
bool IsSimpleControlFlow(const uint32_t* dwords, size_t dword_count);

// Decodes a packed 48-bit (6-byte) Xenos control-flow instruction (pair inside 3 dwords).
DecodedCfInst DecodeXenosCf(uint32_t w0, uint32_t w1_lo16);

// Decodes a 96-bit (3-dword) Xenos ALU instruction (exact format/ucode.h layout).
DecodedAluInst DecodeXenosAlu(uint32_t w0, uint32_t w1, uint32_t w2);

// Resolves Xenos relative component swizzle (0..3) to absolute channel index (0..3).
constexpr uint32_t ResolveXenosSwizzle(uint32_t swizzle, uint32_t comp) {
  return ((swizzle >> (comp * 2u)) + comp) & 3u;
}

// Translates raw Xbox 360 Xenos shader microcode into validated SPIR-V 1.3 words.
// Falls back cleanly to a valid passthrough Vulkan 1.1 shader if microcode is empty or unsupported.
bool TranslateXenosToSpirv(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                           XenosTranslateResult& out);

bool TranslateXenosToSpirvEx(const uint32_t* dwords, size_t dword_count, ShaderStage stage,
                             const XenosTranslateOptions& opts, XenosTranslateResult& out);

// Emits a minimal, spirv-val-clean passthrough shader matching descriptor_bindings layout.
std::vector<uint32_t> BuildFallbackSpirv(ShaderStage stage, uint32_t interpolator_count = 1);

}  // namespace mcla::d3d9_vk
