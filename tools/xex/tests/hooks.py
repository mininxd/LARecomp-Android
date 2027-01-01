#!/usr/bin/env python3
"""Execute generated adapters and the game's no-MSAA hook on the host."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from integrate import ANDROID, CONTEXT_FREE_HOOKS, hook_adapter, register_hook


def function_source(path, signature):
    text = path.read_text()
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


def main():
    cpp = r'''
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstring>
struct PPCRegister { union { uint64_t u64; uint32_t u32; }; };
struct XexContext { std::array<uint64_t, 400> state; };
struct HostContext { PPCRegister r18; };
static HostContext host;
static int to_host, from_host, called;
static bool result;
namespace mcla::xex {
HostContext& Host(XexContext&) { return host; }
void ToHost(const XexContext& ctx, HostContext& out) { ++to_host; out.r18.u64=ctx.state[18]; }
void FromHost(const HostContext& in, XexContext& ctx) { ++from_host; ctx.state[18]=in.r18.u64; }
}
static std::atomic<bool> g_tiled_msaa_enabled{false};
constexpr uint32_t kMsaaNone=1;
#define REXLOG_INFO(...) ((void)0)
'''
    # Compile the actual implementation without Android, guest memory or Vulkan.
    cpp += function_source(ANDROID/'src/perf_options.cpp', 'void mcla_tiled_msaa(') + '\n'
    ret, args, call = register_hook({'name':'mcla_tiled_msaa', 'registers':['r18']})
    cpp += hook_adapter('mcla_tiled_msaa', ret, args, call)
    for name in sorted(CONTEXT_FREE_HOOKS):
        cpp += f'bool {name}() {{ ++called; return result; }}\n'
        cpp += hook_adapter(name, 'bool', '', '')
        try:
            hook_adapter(name, 'void', 'PPCRegister& r18', 'ctx.r18')
        except ValueError:
            pass
        else:
            raise AssertionError('allowlisted hook accepted a changed signature')
    cpp += 'void observed_hook() { ++called; }\n'
    cpp += hook_adapter('observed_hook', 'void', '', '')
    cpp += 'int main() { XexContext ctx{}; for (unsigned i=0;i<ctx.state.size();++i) ctx.state[i]=0x1234567800000000ull+i; const auto saved=ctx;\n'
    for name in sorted(CONTEXT_FREE_HOOKS):
        cpp += f'for (bool value : {{false,true}}) {{ result=value; const int before=called; assert(xex_hook_{name}(ctx,nullptr)==value); assert(called==before+1); assert(std::memcmp(&ctx,&saved,sizeof(ctx))==0); assert(to_host==0 && from_host==0); }}\n'
    cpp += r'''
// Unreviewed no-argument hooks keep full synchronization.
xex_hook_observed_hook(ctx,nullptr);
assert(to_host==1 && from_host==1);
for (bool enabled : {false,true}) {
  g_tiled_msaa_enabled.store(enabled);
  for (uint64_t samples : {1ull,2ull,4ull,0ull,8ull,0x1234567800000004ull}) {
    ctx=saved; ctx.state[18]=samples; auto expected=ctx;
    if (!enabled && (uint32_t(samples)==2 || uint32_t(samples)==4)) expected.state[18]=1;
    const int before=to_host;
    xex_hook_mcla_tiled_msaa(ctx,nullptr);
    assert(to_host==before+1 && from_host==to_host);
    assert(std::memcmp(&ctx,&expected,sizeof(ctx))==0);
  }
}
}
'''
    # A void direct adapter has a separate namespace to avoid the bool stub.
    cpp += 'namespace void_case { void mcla_audio_mixer_done() {}\n'
    cpp += hook_adapter('mcla_audio_mixer_done', 'void', '', '') + '}\n'
    with tempfile.TemporaryDirectory(prefix='mcla-hook-test-') as directory:
        source = Path(directory)/'hooks.cpp'
        binary = Path(directory)/'hooks'
        source.write_text(cpp)
        subprocess.run([os.environ.get('CXX', 'clang++'), '-std=c++20', '-O2',
                        '-Wall', '-Wextra', '-Wno-unused-parameter', str(source),
                        '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    print(f'hook tests passed: {len(CONTEXT_FREE_HOOKS)} direct hooks, fallback sync, 1x/2x/4x AA policy')


if __name__ == '__main__':
    main()
