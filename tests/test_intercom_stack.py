#!/usr/bin/env python3
"""Check compiled UI configuration call frames against the 4 KiB main stack."""
import re
import subprocess
import sys
elf=sys.argv[1]
objdump=sys.argv[2] if len(sys.argv)>2 else 'riscv32-esp-elf-objdump'
frames={}
for name in ['app_main','ic_ui_key','join_room','ic_app_set_config']:
    text=subprocess.check_output([objdump,'-d','--disassemble='+name,elf],text=True)
    present=('<'+name+'>:') in text
    if not present and name!='join_room':
        raise SystemExit('Missing required application symbol: '+name)
    # join_room may be inlined into ic_ui_key; its frame is then included there.
    sizes=[int(n) for n in re.findall(r'\baddi\s+sp,\s*sp,\s*-(\d+)',text)]
    frames[name]=max(sizes,default=0)
print('Compiled main/UI/config frames:',frames)
# Reserve over half the stack for helper calls, RTOS and library frames.
if sum(frames.values())>2048 or frames['ic_app_set_config']>256:
    raise SystemExit('UI configuration path exceeds main-task frame budget')
print('Compiled UI configuration stack budget: PASS')
