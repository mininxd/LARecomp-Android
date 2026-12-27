// Offline Xbox 360 ShaderContainer (0x102A1100) -> SPIR-V 1.3 -> C++ Bundle & Disk Cache CLI.
// Builds standalone on Linux/macOS host against la/android/src/d3d9_vk without ReXGlue or DXC.
// Usage: mcla_shader_extractor <file_or_dir> [--cpp out.hpp] [--cache out.shdr] [--raw]

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

#include "d3d9_shader_cache.hpp"
#include "d3d9_shader_container.hpp"
#include "d3d9_vk_shader_pipeline.hpp"

namespace fs = std::filesystem;
using namespace mcla::d3d9_vk;

namespace {

bool ReadBinaryFile(const fs::path& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const std::streamsize sz = f.tellg();
  if (sz <= 0 || sz > 256 * 1024 * 1024) return false;
  out.resize(static_cast<size_t>(sz));
  f.seekg(0);
  return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "Usage: mcla_shader_extractor <file_or_dir> [--cpp out.hpp] [--cache out.shdr] [--raw]\n";
    return 2;
  }

  const fs::path input_path = argv[1];
  std::string cpp_out_path;
  std::string cache_out_path;
  bool use_raw = false;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--cpp" && i + 1 < argc) cpp_out_path = argv[++i];
    else if (arg == "--cache" && i + 1 < argc) cache_out_path = argv[++i];
    else if (arg == "--raw") use_raw = true;
  }

  std::vector<fs::path> files;
  std::error_code ec;
  if (fs::is_regular_file(input_path, ec)) {
    files.push_back(input_path);
  } else if (fs::is_directory(input_path, ec)) {
    for (const auto& entry : fs::recursive_directory_iterator(input_path, ec)) {
      if (entry.is_regular_file(ec)) files.push_back(entry.path());
    }
  } else {
    std::cerr << "Input path not found: " << input_path << "\n";
    return 1;
  }

  std::unordered_set<uint64_t> seen_hashes;
  std::vector<CompiledXenosShader> compiled;
  ShaderDiskCache disk_cache;
  uint64_t containers_found = 0;

  for (const fs::path& file : files) {
    std::vector<uint8_t> buf;
    if (!ReadBinaryFile(file, buf)) continue;
    const std::vector<size_t> offsets = ScanBufferForShaderContainers(buf.data(), buf.size());
    for (size_t off : offsets) {
      ++containers_found;
      const size_t avail = buf.size() - off;
      XenosTranslateOptions opts{};
      opts.emit_invert_clip_y = true;
      opts.emit_half_pixel_offset = true;
      opts.emit_alpha_test_spec = true;
      opts.emit_alpha_to_coverage_spec = true;
      opts.enforce_ps_224_constants = true;
      opts.clamp_nan_inf = true;

      CompiledXenosShader sh{};
      if (!CompileShaderContainerToSpirv(buf.data() + off, avail, opts, sh)) continue;
      if (!seen_hashes.insert(sh.hash64).second) continue;

      disk_cache.Insert(ShaderKey{sh.hash64, sh.stage}, sh.spirv_result.spirv);
      compiled.push_back(std::move(sh));
    }
  }

  std::cout << "Scanned " << files.size() << " file(s), found " << containers_found
            << " container(s), compiled " << compiled.size() << " unique SPIR-V shader(s).\n";

  if (!cpp_out_path.empty()) {
    const std::string header_text =
        use_raw ? ExportSpirvCppBundle(compiled) : ExportCompressedSpirvCppBundle(compiled);
    std::ofstream out(cpp_out_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      std::cerr << "Failed to write C++ bundle: " << cpp_out_path << "\n";
      return 1;
    }
    out.write(header_text.data(), static_cast<std::streamsize>(header_text.size()));
    std::cout << "Wrote C++ bundle (" << header_text.size() << " bytes) to " << cpp_out_path << "\n";
  }

  if (!cache_out_path.empty()) {
    if (!disk_cache.SaveToFile(cache_out_path)) {
      std::cerr << "Failed to write MCLA_SHDR cache: " << cache_out_path << "\n";
      return 1;
    }
    std::cout << "Wrote MCLA_SHDR disk cache (" << disk_cache.size() << " entries) to "
              << cache_out_path << "\n";
  }

  return 0;
}
