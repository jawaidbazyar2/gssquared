"""Build a fixed-size diagnostic variant of the known IWMTest v1.0 disk."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

here = Path(__file__).resolve().parent
src = Path.home() / 'src'
merlin = src / 'Merlin32_v1.2_b2'
assembler = os.getenv('MERLIN32', merlin / 'MacOs/Merlin32')
library = os.getenv('MACROS', merlin / 'Library')
cp2 = os.getenv('CP2', src / 'cp2_1.0.5_osx-x64_sc/cp2')
original = Path(os.getenv('IWMTEST', src / 'AppleIIDisks/Tests/iwmtest.po'))
output = here / 'iwmprobe.po'
if original.resolve() == output.resolve() or output.is_symlink():
    raise SystemExit('Choose a separate source disk')

with tempfile.TemporaryDirectory() as temp:
    work = Path(temp)

    def run(*args):
        subprocess.run(args, cwd=work, check=True)

    name = 'IWMTEST.SYSTEM'
    disk = 'probe.po'
    shutil.copyfile(original, work / disk)
    run(cp2, 'extract', disk, name)
    data = bytearray((work / name).read_bytes())
    if hashlib.sha256(data).hexdigest() != '2bab0fced1839db9eb54688c5d5507a06c92714b2aa8a88a26024a44f1ab96bf':
        raise SystemExit('Unsupported IWMTEST.SYSTEM, expected the 10821-byte v1.0 build')
    shutil.copyfile(here / 'probe.s', work / 'probe.s')
    run(assembler, library, 'probe.s')
    code = (work / 'PROBE').read_bytes()
    if len(code) > 0x429c - 0x3960:
        raise SystemExit('Probe would overwrite the startup screen')
    data[0x1960:0x1960 + len(code)] = code  # unused result descriptions
    data[0x3d5:0x3d8] = bytes.fromhex('4c 60 39')  # RunTests -> JMP probe
    for selector in (5, 7, 13, 15):
        i = 0xec3 + 26 * selector
        if data[i:i+3] != bytes.fromhex('29 80 60'):
            raise SystemExit('Unexpected status routine')
        data[i:i+2] = bytes.fromhex('09 00')  # ORA #0 keeps all bits, same cycles
    (work / name).write_bytes(data)
    run(cp2, 'delete', disk, name)
    run(cp2, 'add', disk, name)
    run(cp2, 'set-attr', disk, 'type=SYS,aux=0x2000', name)
    (work / name).unlink()
    run(cp2, 'extract', disk, name)
    if (work / name).read_bytes() != data or (work / disk).stat().st_size != 143360:
        raise SystemExit('Disk verification failed')
    (here / 'PROBE.SYSTEM').write_bytes(data)
    output.write_bytes((work / disk).read_bytes())
    print(output, len(code), 'bytes of diagnostic code and data')
