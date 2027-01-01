#!/usr/bin/env python3
"""Extract the image's generated CRT bodies for host-only differential checks."""
import sys
from pathlib import Path
source=Path(sys.argv[1])
functions=[]
for address in ['823DA950','823D9890']:
    found=[]
    for p in source.glob('ppc_recomp.*.cpp'):
        text=p.read_text()
        start=text.find(f'Xex_FUNC(__imp__xex_sub_{address}) {{')
        if start<0: continue
        end=text.index(f'Xex_WEAK_FUNC(xex_sub_{address},',start)
        found.append(text[start:end])
    if len(found)!=1: raise SystemExit(f'{address}: expected one generated body, got {len(found)}')
    functions.extend(found)
Path(sys.argv[2]).write_text('#include "ppc_recomp_shared.h"\n'+''.join(functions))
