"""Build the issue 125 ProDOS 8 probe and its bootable 800K SmartPort volume."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

here = Path(__file__).resolve().parent
src = Path.home() / 'src'
merlin = src / 'Merlin32_v1.2_b2'
cp2 = os.getenv('CP2', src / 'cp2_1.0.5_osx-x64_sc/cp2')
system = os.getenv('SYSTEM', here.parents[1] / 'accuracy/adbtest/adbtest.po')
name = 'SHIFT.SYSTEM'
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)

    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True)

    shutil.copyfile(here / 'shift.s', work / 'shift.s')
    run(os.getenv('MERLIN32', merlin / 'MacOs/Merlin32'),
        os.getenv('MACROS', merlin / 'Library'), 'shift.s')
    data = (work / name).read_bytes()
    disk = work / 'adbshift.po'
    run(cp2, 'create-disk-image', disk, '800k', 'prodos')
    run(cp2, 'copy', Path(system).resolve(), 'PRODOS', disk)
    run(cp2, 'add', disk, name)
    run(cp2, 'set-attr', disk, 'type=SYS,aux=0x2000', name)
    (work / name).unlink()
    run(cp2, 'extract', disk, name)
    if (work / name).read_bytes() != data or disk.stat().st_size != 819200:
        raise SystemExit('Verification failed')
    run(cp2, 'catalog', disk)
    (here / name).write_bytes(data)
    (here / 'adbshift800.hdv').write_bytes(disk.read_bytes())
