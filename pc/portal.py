#!/usr/bin/env python3
"""Prepare a private local copy for Xbox Device Portal. Never use as a CI job."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from concurrent.futures import ThreadPoolExecutor
import sys

def groups(game):
    # Independent ZIPs can be extracted in any order without replacing saves.
    result=[[] for _ in range(8)]
    sizes=[0]*len(result)
    files=sorted((p for p in game.rglob('*') if p.is_file()), key=lambda f:-f.stat().st_size)
    for f in files:
        rel=f.relative_to(game)
        top=rel.parts[0].lower()
        if top in ('saves','currentgame','gameinprogress','futuregame','temp','swkotor.ini'): continue
        if f.is_symlink() or game.resolve() not in f.resolve().parents:
            raise ValueError('Unexpected path')
        if top=='data':
            slot=1 if f.name.lower()=='models.bif' else 0
        elif top=='texturepacks':
            slot=2 if f.name.lower()=='swpc_tex_tpa.erf' else 3
        elif top=='movies':
            slot=min((6,7),key=lambda x:sizes[x])
        elif top in ('streamwaves','streamsounds','streammusic'):
            slot=min((3,4,5),key=lambda x:sizes[x])
        else:
            slot=0
        result[slot].append(rel)
        sizes[slot]+=f.stat().st_size
    return result

def pack(game,dest):
    if not all((game/p).is_file() for p in ('swkotor.exe','chitin.key','data/models.bif','dialog.tlk')):
        raise ValueError("Pass the directory containing the installed PC game.")
    if game.resolve() in (dest.resolve(),*dest.resolve().parents):
        raise ValueError('Use a different output directory')
    dest.mkdir(parents=True,exist_ok=True)
    sets=groups(game)
    def make(i):
        target=dest/f'KOTOR1_PC_{i+1:02d}.zip'
        with ZipFile(target,'x',ZIP_DEFLATED,compresslevel=5,allowZip64=False) as z:
            for f in sorted(sets[i]):
                z.write(game/f,'KOTOR1_PC/'+f.as_posix())
        with ZipFile(target) as z:
            if len(z.infolist())!=len(sets[i]) or z.testzip() is not None:
                raise ValueError('ZIP verification failed')
        print(target.name,len(sets[i]),target.stat().st_size,flush=True)
    with ThreadPoolExecutor(max_workers=2) as t:
        list(t.map(make,range(len(sets))))
if __name__=='__main__':
    pack(Path(sys.argv[1]),Path(sys.argv[2]))
