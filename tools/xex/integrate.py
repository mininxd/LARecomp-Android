#!/usr/bin/env python3
"""Isolate XEXRecomp's CPU ABI and emit adapters to MCLA's Android services."""
import argparse
import json
import re
from pathlib import Path
from prepare import ANDROID

# Audited helpers that neither access PPC state nor call back into guest code.
# Keep this explicit: a newly added zero-argument hook may use implicit context.
CONTEXT_FREE_HOOKS = frozenset({
    'mcla_audio_mixer_done', 'mcla_audio_mixer_woke', 'mcla_audio_pump_signal',
    'mcla_fence_spin', 'mcla_hook_skip_intro', 'mcla_script_blocked_button',
    'mcla_script_blocked_highbeams', 'mcla_tsp_movie_adv', 'mcla_tsp_movie_start',
    'mcla_tsp_movie_stop', 'mcla_tsp_native_pass', 'mcla_tsp_ui_update',
    'mcla_use_real_delta',
})

# These helpers only read their explicit input register and never call guest
# code. Avoid copying the entire CPU context for every city chunk.
READ_ONLY_REGISTER_HOOKS = {
    'mcla_pause_world_chunk': ('bool', 'r31', 31),
    'mcla_pause_world_clip': ('void', 'r1', 1),
}


def hook_adapter(name, ret, args, call):
    text=f'extern {ret} {name}({args});\n{ret} xex_hook_{name}(XexContext& ctx,uint8_t* base) {{\n'
    if name in READ_ONLY_REGISTER_HOOKS:
        expected_ret, register, index = READ_ONLY_REGISTER_HOOKS[name]
        if (ret, args.strip(), call.strip()) != (expected_ret, f'PPCRegister& {register}', f'ctx.{register}'):
            raise ValueError(f'read-only register hook {name} changed; review its adapter')
        text+=f' PPCRegister {register}{{}}; {register}.u64=ctx.r[{index}];\n'
        text+=(' return ' if ret=='bool' else ' ')+f'{name}({register});\n'
    elif name in CONTEXT_FREE_HOOKS:
        if args.strip() or call.strip():
            raise ValueError(f'context-free hook {name} gained arguments; review its adapter')
        text+=(' return ' if ret=='bool' else ' ')+f'{name}();\n'
    else:
        argcall=call.replace('ctx.','host.')
        text+=' auto& host=mcla::xex::Host(ctx); mcla::xex::ToHost(ctx,host);\n'
        text+=(' auto result=' if ret=='bool' else ' ')+f'{name}({argcall});\n'
        text+=' mcla::xex::FromHost(host,ctx);\n'
        if ret=='bool': text+=' return result;\n'
    return text+'}\n'


def register_hook(hook):
    """Describe a new register-only hook absent from the retained baseline."""
    registers=hook.get('registers', [])
    types=[]
    for register in registers:
        if re.fullmatch(r'[rf](?:[0-9]|[12][0-9]|3[01])', register):
            types.append('PPCRegister')
        elif re.fullmatch(r'cr[0-7]', register):
            types.append('PPCCRRegister')
        elif re.fullmatch(r'v(?:[0-9]|[1-9][0-9]|1[01][0-9]|12[0-7])', register):
            types.append('PPCVRegister')
        else:
            raise ValueError(f'unsupported hook register: {register}')
    ret='bool' if any(k in hook for k in ('jump_address_on_true','jump_address_on_false',
                                        'return_on_true','return_on_false')) else 'void'
    return ret, ', '.join(f'{t}& {r}' for t,r in zip(types,registers)), ', '.join(f'ctx.{r}' for r in registers)


def write(path,text):
    text=text.rstrip()+"\n"
    if path.exists() and path.read_text()==text:
        return
    temporary=path.with_suffix(path.suffix+'.tmp')
    temporary.write_text(text)
    temporary.replace(path)


def isolated(text):
    return re.sub(r'sub_([0-9A-Fa-f]{8})',r'xex_sub_\1',text.replace('PPC','Xex'))


def integrate(source, config, output):
    meta=json.loads((config/'interop.json').read_text())
    old={int(a):n for a,n in meta['mappings'].items()}
    source_map=(source/'ppc_func_mapping.cpp').read_text()
    addresses=[int(a,16) for a in re.findall(r'\{0x([0-9A-F]+)u, sub_',source_map)]
    if not set(old).issubset(addresses):
        raise ValueError(f'missing existing entries: {sorted(set(old)-set(addresses))}')
    output.mkdir(parents=True,exist_ok=True)
    for path in source.glob('ppc_recomp.*.cpp'):
        write(output/path.name,isolated(path.read_text()))
    for name in ['ppc_recomp_shared.h','ppc_func_mapping.cpp','image_symbols.h','image_sha1.cpp']:
        write(output/name,isolated((source/name).read_text()))
    declarations={}
    calls={}
    hooks={h['name']:h for h in meta['hooks']}
    for path in (ANDROID/'generated/default').glob('mcla_recomp.*.cpp'):
        text=path.read_text()
        for ret,name,args in re.findall(r'extern (void|bool) (\w+)\(([^;]*?)\);',text):
            if name in hooks: declarations[name]=(ret,args)
        for name,args in re.findall(r'\b(mcla_\w+)\(([^;()]*?)\)',text):
            if name in hooks and ('ctx.' in args or args in ('','base')): calls.setdefault(name,args)
    missing=set(hooks)-declarations.keys()
    for name in sorted(missing):
        ret,args,call=register_hook(hooks[name])
        declarations[name]=(ret,args)
        calls[name]=call
    preamble='#include "xex_bridge.h"\n#include "generated/default/mcla_funcs.h"\n#include "ppc_recomp_shared.h"\n\n'
    for part in range(0,len(addresses),512):
        text=preamble
        for address in addresses[part:part+512]:
            name=old.get(address,f'sub_{address:08X}')
            if name.startswith('__imp__'): continue  # kernel imports stay native
            text+=f'DEFINE_REX_FUNC({name}) {{ mcla::xex::Enter(ctx,base,__imp__xex_sub_{address:08X}); }}\n'
        write(output/f'interop.{part//512}.cpp',text)
    text=preamble
    for a in meta['overrides']:
        text+=f'extern "C" void xex_sub_{a:08X}(XexContext& ctx,uint8_t* base) {{ mcla::xex::CallHost(ctx,base,sub_{a:08X}); }}\n'
    for name,(ret,args) in sorted(declarations.items()):
        # Take the actual generated call: it includes implicit base/context arguments.
        if name not in calls: raise ValueError(f'hook call missing: {name}')
        text+=hook_adapter(name,ret,args,calls[name])
    # Imports are indexed in address order by the upstream generator.
    imports={int(a,16):int(slot) for path in source.glob('ppc_recomp.*.cpp')
             for a,slot in re.findall(r'PPC_FUNC\(__imp__sub_([0-9A-F]+)\) \{ ppc_import\(ctx, base, (\d+)\); \}',path.read_text())}
    for a,slot in imports.items():
        if not old.get(a,'').startswith('__imp__'): raise ValueError(f'import {a:08X} has no native binding')
        text+=f'static void import_{slot}(XexContext& ctx,uint8_t* base) {{ mcla::xex::CallHost(ctx,base,{old[a]}); }}\n'
    text+='extern XexFunc* const MclaXexImports[] = {\n'+''.join(f' import_{slot},\n' for slot in range(len(imports)))+' nullptr\n};\n'
    write(output/'interop_hooks.cpp',text)
    # Use the existing SDK image contract, with every entry routed to XEXRecomp bodies.
    old_init=(ANDROID/'generated/default/mcla_init.cpp').read_text()
    text=old_init[:old_init.index('PPCFuncMapping PPCFuncMappings[]')]
    text+='PPCFuncMapping PPCFuncMappings[] = {\n'
    for a in addresses:
        name=old.get(a,f'sub_{a:08X}')
        text+=f' {{0x{a:08X}, {name}}},\n'
    text+=' {0,nullptr}\n};\n'
    new=[a for a in addresses if a not in old]
    text=text.replace('#include "mcla_init.h"',preamble+''.join(f'REX_EXTERN(sub_{a:08X});\n' for a in new))
    write(output/'interop_image.cpp',text)
    summary={'functions':len(addresses),'hooks':len(hooks),'hook_locations':len(meta['hooks']),'native_overrides':len(meta['overrides']),
             'native_imports':len(imports),'native_cpu':meta.get('native_cpu',[]),'image_sha1':re.search(r'"([0-9a-f]{40})"',(source/'image_sha1.cpp').read_text()).group(1),
             'recompiler':'Xbox360XEXRecomp','android_services':'ReXGlue 0.10.0',
             'sdk_commit':'e15b096deae9c13d4ad3388eed8aa1fa9a960d0b',
             'runtime_port_complete':False,'gameplay_verified':False}
    write(output/'migration.json',json.dumps(summary,indent=2)+'\n')
    print(json.dumps(summary,indent=2))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('source',type=Path);p.add_argument('config',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();integrate(a.source,a.config,a.output)
