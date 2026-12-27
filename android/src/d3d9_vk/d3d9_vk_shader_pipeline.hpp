#pragma once
// End-to-end D3D9 ShaderContainer -> Xenos Microcode -> SPIR-V 1.3 -> C++ / Vulkan 1.1 bridge.
// Mirrors hedge-dev/XenosRecomp's pipeline:
//   1. Parses big-endian Xbox 360 ShaderContainer (0x102A1100), ConstantTable, DefinitionTable.
//   2. Translates microcode -> validated SPIR-V 1.3 with SpecId 0 specialization bits.
//   3. Applies hardcoded Float4Definition defaults into D3D9State constant banks.
//   4. Exports standalone pre-compiled C++ shader bundles OR creates live Vulkan VkPipelines.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "d3d9_constant_table.hpp"
#include "d3d9_shader_cache.hpp"
#include "d3d9_shader_container.hpp"
#include "d3d9_state.hpp"
#include "d3d9_vdecl.hpp"
#include "d3d9_vk_resources.hpp"
#include "d3d9_xenos_spirv.hpp"

#ifdef D3D9_VK_HAS_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace mcla::d3d9_vk {

struct CompiledXenosShader {
  bool valid = false;
  ShaderStage stage = ShaderStage::kVertex;
  uint64_t hash64 = 0;
  ParsedShaderContainer container{};
  ParsedConstantTable constant_table{};
  ParsedDefinitionTable definition_table{};
  XenosTranslateResult spirv_result{};
  uint32_t spec_flags_value = 0;
};

struct CompressedShaderBundleEntry {
  uint64_t hash64 = 0;
  uint8_t stage = 0;
  uint32_t spec_mask = 0;
  uint32_t ps_output_mask = 1;
  uint32_t tex_slot_mask = 0;
  uint32_t constant_bank_limit = 256;
  const uint8_t* mspv_bytes = nullptr;
  size_t mspv_size = 0;
};

// Translates a big-endian Xbox 360 ShaderContainer into SPIR-V 1.3 + reflection metadata.
bool CompileShaderContainerToSpirv(const uint8_t* container_be, size_t container_size,
                                   const XenosTranslateOptions& opts,
                                   CompiledXenosShader& out);

// Applies embedded Float4Definition constants from a compiled container into D3D9State.
void ApplyShaderDefaultsToState(const CompiledXenosShader& compiled, D3D9State& state);

// Generates a self-contained C++20 header/bundle embedding SPIR-V words & reflection metadata.
std::string ExportSpirvCppBundle(const std::vector<CompiledXenosShader>& shaders,
                                 const std::string& namespace_name = "mcla::precompiled_shaders");

// Generates a compact "MSPV"-compressed C++20 header bundle for libmain.so embedding.
std::string ExportCompressedSpirvCppBundle(
    const std::vector<CompiledXenosShader>& shaders,
    const std::string& namespace_name = "mcla::precompiled_shaders");

// Decompresses & registers an embedded compressed bundle directly into ShaderDiskCache.
size_t RegisterCompressedShaderBundle(const CompressedShaderBundleEntry* entries, size_t count,
                                      ShaderDiskCache& disk_cache);

#ifdef D3D9_VK_HAS_VULKAN
// Compiles VS/PS ShaderContainers -> SPIR-V -> VkShaderModuleCache -> Vulkan VkPipeline
// with SpecId 0 specialization constants & DecodedVertexDecl vertex bindings.
VkPipeline CreateGraphicsPipelineFromContainers(
    VkPipelinePool& pool, VkShaderModuleCache& shader_cache, ShaderDiskCache& disk_cache,
    const D3D9State& state, const DecodedVertexDecl* vdecl,
    const uint8_t* vs_container_be, size_t vs_size,
    const uint8_t* ps_container_be, size_t ps_size,
    VkRenderPass render_pass, VkPipelineLayout layout, D3D9PrimitiveType primitive,
    const XenosTranslateOptions& opts,
    CompiledXenosShader* out_vs = nullptr, CompiledXenosShader* out_ps = nullptr);
#endif

}  // namespace mcla::d3d9_vk
