#!/usr/bin/env python3
"""Prepare XEXRecomp input from the checked-in MCLA boundaries and hooks.

No game data is read here. Run xex_recomp with the result and your own XEX.
"""
import argparse
import json
import re
try:
    import tomllib
except ImportError:
    import tomli as tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ANDROID = ROOT / 'android'


def inputs():
    manifest = tomllib.loads((ANDROID / 'mcla_manifest.toml').read_text())
    for path in manifest['entrypoint']['includes']:
        yield ANDROID / path


def prepare(out):
    config = (ANDROID / 'xex/game.toml').read_text()
    old = (ANDROID / 'generated/default/mcla_init.cpp').read_text()
    mappings = {int(a,16): n for a,n in re.findall(r'\{\s*0x([0-9A-Fa-f]+),\s*(\w+)\s*\}', old)}
    entries = '\n'.join(f'"0x{a:08X}" = ""' for a,n in sorted(mappings.items()) if not n.startswith('__imp__'))
    config = config.replace('[functions]\n', '[functions]\n'+entries+'\n')
    hooks = []
    for path in inputs():
        data = tomllib.loads(path.read_text())
        for h in data.get('midasm_hook', []):
            hooks.append(h)
            config += f'\n[[hook]]\nat = 0x{h["address"]:08X}\ncall = "xex_hook_{h["name"]}"\n'
            if h.get('after_instruction'): config += 'after = true\n'
            for key, dest in [('jump_address_on_true','on_true'),('jump_address_on_false','on_false')]:
                if key in h: config += f'{dest} = 0x{h[key]:08X}\n'
            if h.get('return_on_true'): config += 'on_true = "ret"\n'
            if h.get('return_on_false'): config += 'on_false = "ret"\n'
    overrides = set()
    for p in (ANDROID / 'src').glob('*.cpp'):
        overrides.update(int(a,16) for a in re.findall(r'REX_FUNC\(sub_([A-Fa-f0-9]{8})\)',p.read_text()))
    native_cpu=set()
    for p in (ANDROID / 'xex').glob('*.cpp'):
        native_cpu.update(int(a,16) for a in re.findall(r'Xex_FUNC\(xex_sub_([A-Fa-f0-9]{8})\)',p.read_text()))
    if overrides & native_cpu:
        raise ValueError('native CPU and service override addresses overlap')
    out.mkdir(parents=True,exist_ok=True)
    (out/'game.toml').write_text(config)
    (out/'game.overrides').write_text(''.join(f'{a:08X}\n' for a in sorted(overrides | native_cpu)))
    (out/'interop.json').write_text(json.dumps({'mappings':mappings,'hooks':hooks,'overrides':sorted(overrides),'native_cpu':sorted(native_cpu)},indent=2)+'\n')
    print(f'{len(mappings)} existing entries, {len(hooks)} hooks, {len(overrides)} native overrides')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output',type=Path)
    prepare(parser.parse_args().output)
