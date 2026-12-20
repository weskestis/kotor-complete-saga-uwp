# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise generated worker creation and teardown against fake Windows calls."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'pc'))
from integrate import patch_workers


def generate(upstream, work):
    files = ('platform/windows/platformThreads.cpp',
             'source/emulation/cpu/binaryTranslation/btCpu.cpp',
             'source/kernel/ksystem.cpp', 'source/kernel/kprocess.cpp')
    for name in files:
        (work / name).parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(upstream / name, work / name)
    patch_workers(work)
    win, cpu, system, _ = [(work / name).read_text() for name in files]
    body = win[win.index('std::atomic<int> platformThreadCount'):win.index(
        '#ifdef BOXEDWINE_MULTI_THREADED\nvoid ATOMIC_WRITE64')]
    body += cpu[cpu.index('void BtCPU::startThread()'):cpu.index('// called from another thread')]
    body += system[system.index('void KSystem::destroy()'):system.index('    KSystem::procNode = nullptr;')]
    (work / 'workers.inc').write_text(body + '}\n')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='k1-workers-') as temp:
        work = Path(temp)
        generate(Path(sys.argv[1]), work)
        test = work / 'workers'
        subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++20', '-pthread', '-O2',
                        '-I', work, ROOT / 'tests/k1_workers_test.cpp', '-o', test], check=True)
        subprocess.run([test], timeout=12, check=True)
