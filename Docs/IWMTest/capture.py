"""Connect to IWMTest v1.0 at the protected disk prompt. See README.md."""
import sys
import time
from pathlib import Path

from gs2debug import Client, MEM_MAIN

socket, workdir, destination = sys.argv[1:4]
work = Path(workdir).resolve()
out = Path(destination)
out.mkdir(parents=True, exist_ok=True)
c = Client()
c.connect(socket)
c.hello()


def wait_for(text, name):
    deadline = time.monotonic() + 120
    while time.monotonic() < deadline:
        v = c.video_text()
        lines = [''.join(chr(b & 127) for b in v.chars[i:i+v.cols])
                 for i in range(0, len(v.chars), v.cols)]
        if text in '\n'.join(lines):
            print(name, flush=True)
            (out / (name + '.txt')).write_text('\n'.join(line.rstrip() for line in lines) + '\n')
            return
        time.sleep(.15)
    raise TimeoutError('\n'.join(lines))


if (out / 'results.bin').exists():
    raise FileExistsError(out)
program = (work / 'IWMTEST.SYSTEM').read_bytes()
if len(program) != 10821 or program[0x164b:0x1654] != bytes.fromhex('000000808080a08000'):
    raise ValueError('Unexpected IWMTest build')
if '--resume' not in sys.argv:
    wait_for('Ensure there is a write-protected', 'start')
    assert c.read_mem(MEM_MAIN, 0x2000, 24) == program[:24]
    assert c.read_mem(MEM_MAIN, 0x337b, 180) == bytes(180)
    c.paste_text(' ')
    wait_for('Eject the disk', 'eject')
    if c.unmount(5, 0) != 0:
        raise RuntimeError('Eject failed')
    wait_for('Insert a writeable disk', 'insert')
    if c.mount(5, 0, str(work / 'writable.woz')) != 0:
        raise RuntimeError('Insert failed')
    c.paste_text(' ')
wait_for('Test Results:', 'complete')
time.sleep(.5)
wait_for('Test Results:', 'complete')
data = c.read_mem(MEM_MAIN, 0x337b, 180 * 6)
assert data[180:] == program[0x142f:0x142f + 900]
(out / 'results.bin').write_bytes(data[:180])
(out / 'tables.bin').write_bytes(data[540:])
c.quit()
