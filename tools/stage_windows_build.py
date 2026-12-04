#!/usr/bin/env python3
"""Copy tracked and nonignored source to an existing ASCII-only local clone.

The original checkout remains authoritative. No removals, commits or resets.
Run the normal tools/validate.sh in the staged clone, then copy verified outputs
back. This avoids native Windows toolchain Unicode-path failures.
"""
import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
def main():
    parser=argparse.ArgumentParser(); parser.add_argument('destination',type=Path); args=parser.parse_args()
    dest=args.destination.resolve()
    if not str(dest).isascii() or dest==ROOT or not (dest/'.git').is_dir():
        raise SystemExit('Use a separate existing ASCII-path Git clone')
    def git(path,*arguments):
        return subprocess.check_output(['git','-C',str(path),*arguments],encoding='utf-8')
    if git(ROOT,'rev-parse','HEAD')!=git(dest,'rev-parse','HEAD'):
        raise SystemExit('Source and staged baseline HEAD differ')
    tracked=set(git(ROOT,'ls-files','-z').split('\0'))
    paths=git(ROOT,'ls-files','-z','--cached','--others','--exclude-standard').split('\0')
    hashes={}
    for name in paths:
        if not name: continue
        source=ROOT/name; target=dest/name
        if not target.resolve().is_relative_to(dest): raise SystemExit(f'Unsafe destination: {name}')
        if not source.is_file():
            if name in tracked and not source.exists():
                if target.is_file(): target.unlink()
                continue
            raise SystemExit(f'Expected source file is missing: {name}')
        target.parent.mkdir(parents=True,exist_ok=True); shutil.copy2(source,target)
        hashes[name]=hashlib.sha256(source.read_bytes()).hexdigest()
        if hashlib.sha256(target.read_bytes()).hexdigest()!=hashes[name]: raise SystemExit(f'Copy mismatch: {name}')
    components=ROOT/'managed_components'
    if components.is_dir():
        shutil.copytree(components,dest/'managed_components',dirs_exist_ok=True)
    manifest={'baseline':git(ROOT,'rev-parse','HEAD').strip(),'files':hashes}
    out=ROOT/'build/source-snapshot.json'; out.parent.mkdir(exist_ok=True)
    out.write_text(json.dumps(manifest,sort_keys=True,indent=2)+'\n',encoding='utf-8')
    print(f'Staged and hash-verified {len(hashes)} source files at {dest}')
if __name__=='__main__': main()
