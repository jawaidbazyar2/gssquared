"""Check the $6000 SendInfo probe against the physical IIgs observations."""
from pathlib import Path
import shutil
import subprocess
import tempfile

from poll import Client, ROOT, text, wait_for


def check(data):
    speed, key, mod = data[104:]
    if speed != 0x84 or key & 0x80 or mod != 0x20:
        raise AssertionError(f'unexpected START {speed:02X}/{key:02X}/{mod:02X}')

    # Expected NEXT values. WAIT can catch a modifier or release in flight.
    rows = [
        ('WakeUp', key, 0x20), ('Shift+', key, 0x21), ('Shift-', key, 0x20),
        ('a+', 0x61, 0), ('a-', 0x61, 0x20),
        ('Shift+', 0x61, 0x21), ('A+', 0x41, 1), ('A-', 0x41, 0x21),
        ('Shift-', 0x41, 0x20), ('Shift+', 0x41, 0x21),
        ('?+', 0x3f, 1), ('?-', 0x3f, 0x21), ('Shift-', 0x3f, 0x20),
    ]
    prior = bytes([key, 0x21])  # WakeUp has already sent Shift down.
    for i, (name, char, mods) in enumerate(rows):
        row = data[i * 8:i * 8 + 8]
        settled = bytes([char, mods])
        waits = (bytes([char | 0x80, mods]),) if i in (3, 6, 10) else (prior, settled)
        error = b'\0\0' if i else b'\xff\xff'
        if row not in [prior + wait + settled + error for wait in waits]:
            raise AssertionError(f'row {i + 1} {name} NOW/WAIT/NEXT/ERR {row.hex(" ", 2)}')
        prior = settled


def run(platform):
    with tempfile.TemporaryDirectory(prefix='shift-', dir='/tmp') as tmp:
        disk = Path(tmp) / 'test.hdv'
        shutil.copyfile(Path(__file__).with_name('adbshift800.hdv'), disk)
        sock = str(Path(tmp) / 'debug.sock')
        c = Client()
        proc = subprocess.Popen([ROOT / 'build/GSSquared', '--debug', sock,
                                 '--no-quit-confirm', '-s', '-p', str(platform),
                                 '-ds7d1=' + str(disk)], cwd=ROOT, stdout=subprocess.DEVNULL)
        try:
            wait_for('socket', lambda: Path(sock).exists(), 15)
            c.connect(sock)
            c.hello()
            wait_for('probe complete', lambda: 'RESET TO FINISH' in text(c), 30)
            check(c.read_mem(0, 0x6000, 107))
        finally:
            try:
                c.quit()
                proc.wait(timeout=12)
            finally:
                c.close()
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(timeout=12)


if __name__ == '__main__':
    for platform, rom in [(5, '01'), (6, '03')]:
        run(platform)
        print(f'ROM {rom} passed all 13 rows')
