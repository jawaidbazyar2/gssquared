"""Reproduce GitHub #125 on disposable copies of Bellina's GSHD1."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'clients/python/src'))
from gs2debug import Client, ProtocolError
from gs2debug.types import BP_KIND_EXEC, BP_KIND_IO, BP_ACCESS_RW, MOUSE_SPACE_EM, MEM_MAIN

DEFAULT_DISK = Path.home() / 'src/IIgsDisks/iss125hd/GGSHD1.hdv'
CP2 = Path.home() / 'src/cp2_1.0.5_osx-x64_sc/cp2'
# Keep the standard system components and disk decompressor in place.
KEEP = {'Tool.Setup', 'Resource.Mgr', 'EasyMount', 'EasyAccess', 'SANE.Fix', 'HardPressed'}


def catalog(cp2, disk):
    listing = subprocess.check_output([cp2, 'catalog', disk], text=True)
    groups = {'init': [], 'finder': [], 'cdev': [], 'nda': []}
    for line in listing.splitlines():
        fields = line.split(None, 6)
        if len(fields) != 7 or not re.fullmatch(r'\$[0-7][0-9a-fA-F]{3}', fields[1]):
            continue
        path = fields[-1]
        folder, _, name = path.rpartition(':')
        kind = fields[0].rstrip('+')
        if folder == 'System:System.Setup' and kind in ('PIF', 'TIF') and name not in KEEP:
            groups['init'].append(path)
        elif folder == 'System:FinderExtras' and kind in ('PIF', 'LDF', 'TIF'):
            groups['finder'].append(path)
        elif folder == 'System:CDevs' and kind == 'CDV' and fields[2] != '06-May-93':
            groups['cdev'].append(path)
        elif folder == 'System:Desk.Accs' and kind in ('NDA', 'CDA') and fields[2] != '06-May-93':
            groups['nda'].append(path)
    return groups


def prepare(cp2, disk, disabled):
    """Set the GS/OS inactive bit, preserving all other auxiliary type bits."""
    if not disabled:
        return

    def aux_types():
        listing = subprocess.check_output([cp2, 'catalog', disk], text=True)
        return {f[6]: int(f[1][1:], 16) for line in listing.splitlines()
                if len(f := line.split(None, 6)) == 7 and f[1].startswith('$')}

    original = aux_types()
    for aux in sorted({original[path] for path in disabled}):
        paths = [path for path in disabled if original[path] == aux]
        subprocess.run([cp2, 'sa', disk, f'aux=${aux | 0x8000:04x}', *paths],
                       check=True, stdout=subprocess.DEVNULL)
    updated = aux_types()
    for path in disabled:
        if updated[path] != original[path] | 0x8000:
            raise RuntimeError('Failed to disable ' + path)


def text(c):
    try:
        return bytes(x & 127 for x in c.video_text().chars).decode('ascii').strip()
    except ProtocolError:
        return ''  # graphics mode


def wait_for(label, predicate, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if predicate():
            print(label, flush=True)
            return
        time.sleep(.3)
    raise TimeoutError(label)


def double_click(c, x, y):
    c.mouse_move(x, y, space=MOUSE_SPACE_EM)
    time.sleep(.25)
    for _ in range(2):
        c.mouse_down(x, y, space=MOUSE_SPACE_EM)
        time.sleep(.07)
        c.mouse_up(x, y, space=MOUSE_SPACE_EM)
        time.sleep(.08)


def pixels(c, x, y, size):
    return c.read_mem(MEM_MAIN, 0xe12000 + y * 160 + x // 4, size)


def desktop(c):
    # GSHD1 icon label, 640-column Finder desktop on the supplied image
    row = pixels(c, 552, 45, 9)
    return row in (bytes.fromhex('3c3ffc3c3c3c3c3fc3'), bytes.fromhex('c3c003c3c3c3c3c03c'))


def boot(c):
    c.key_down(73)  # Insert temporarily selects 14.3 MHz
    accepted = False

    def ready():
        nonlocal accepted
        if not accepted and 'Battery RAM has been changed' in text(c):
            c.tap_key(40)
            accepted = True
        return desktop(c)

    wait_for('GSHD1', ready, 145)
    time.sleep(6)
    for _ in range(3):
        double_click(c, 570, 36)
        time.sleep(4)
        if pixels(c, 32, 16, 75) == bytes(75):  # GSHD1 window border
            break
    else:
        raise TimeoutError('GSHD1 window')
    for _ in range(3):
        c.tap_key(5)  # Finder type-select B
        time.sleep(.8)
        # Finder can scroll by different amounts as extensions load.
        window = pixels(c, 0, 36, 160 * 68)
        match = window.find(bytes.fromhex('ffc0f0f03fc00f00f000003f'))
        if match >= 0:
            break
    else:
        raise TimeoutError('BASIC.System selection')
    double_click(c, (match % 160) * 4 + 43, 36 + match // 160)
    wait_for('Startup II', lambda: 'Startup II' in text(c) and 'Basic.System' in text(c), 35)
    time.sleep(.65)
    c.tap_key(27)  # X
    wait_for('confirm', lambda: 'Are you sure' in text(c), 8)
    c.tap_key(28)  # Y
    wait_for('BASIC', lambda: text(c).startswith(']'), 8)


def classify(samples, icon):
    # Ignore short initial bursts. A stationary or dead machine is inconclusive.
    if len(samples) < 14:
        return None
    growth = [b - a for a, b in zip(samples, samples[1:])]
    if sum(x > 10000 for x in growth) >= 8:
        return 'polling'
    if icon and all(0 < x < 1000 for x in growth[-7:]):
        return 'quiet'
    return None


class FinderTrace:
    """Inspect this image's Read Only 1.0.1 and WakeUp after ProDOS 8."""
    def __init__(self, c):
        self.points = {}
        self.pb = None
        # Scan RAM banks only. In particular, never read across $00:C000.
        for bank in range(2, 128):
            buf = c.read_mem(MEM_MAIN, bank << 16, 65536)
            for marker, offset, callbacks in (
                (b'Softdisk~ReadOnly~', 0x17e, {'read_only': 0x107e, 'get_file_info': 0xed1}),
                (b'Synesis Systems~WakeUp~', 0x1e2, {'wake_up': 0x181, 'key_helper': 0x1a7}),
            ):
                index = buf.find(marker)
                if index < 0:
                    continue
                base = (bank << 16) + index - offset
                entry = base + next(iter(callbacks.values()))
                if c.read_mem(MEM_MAIN, entry, 6) != bytes.fromhex('0b8b4bab3b5b'):
                    continue  # e.g. a copy of a name in the requests list
                if 'read_only' in callbacks:
                    call = c.read_mem(MEM_MAIN, base + 0xed1, 10)
                    if call[:6] != bytes.fromhex('22a800e10620'):
                        continue
                    self.pb = int.from_bytes(call[6:10], 'little') & 0xffffff
                for name, off in callbacks.items():
                    self.points[name] = c.bp_set(kind=BP_KIND_EXEC, address=base + off,
                                                 ignore_count=0xffffffff)

    def sample(self, c, counts):
        out = {name: counts[bp] for name, bp in self.points.items()}
        if self.pb and 0x20000 <= self.pb < 0x7ffffa:
            addr = int.from_bytes(c.read_mem(MEM_MAIN, self.pb + 2, 4), 'little') & 0xffffff
            if 0x20000 <= addr < 0x7ffefe:
                path = c.read_mem(MEM_MAIN, addr, 258)
                size = int.from_bytes(path[:2], 'little')
                if 0 < size <= 256:
                    out['pathname'] = path[2:2+size].decode('mac_roman')
        return out


def measure(c, directory, observe, trace):
    probe = None
    # Count IWM data accesses without pausing the guest.
    bp = c.bp_set(kind=BP_KIND_IO, address=0xc0ec, access=BP_ACCESS_RW, ignore_count=0xffffffff)
    c.mouse_move(350, 150, space=MOUSE_SPACE_EM)
    c.paste_text('BYE\n')
    start = time.monotonic()
    seen = None
    samples = []
    with (directory / 'samples.csv').open('w') as log:
        print('seconds,c0ec,pc,finder_icon', file=log)
        while time.monotonic() - start < 115:
            time.sleep(1)
            t = time.monotonic() - start
            counts = {item.id: item.hit_count for item in c.bp_list()}
            hits = counts[bp]
            if probe:
                with (directory / 'trace.jsonl').open('a') as output:
                    print(json.dumps(dict(seconds=round(t, 2), c0ec=hits, **probe.sample(c, counts))), file=output)
            regs = c.get_regs()
            pc = regs[15] << 16 | int.from_bytes(regs[16:18], 'little')
            # The pointer can obscure part of the title after ProDOS 8.
            icon = desktop(c) or pixels(c, 548, 80, 12) == bytes.fromhex('c3ff0f0ff0ffff0f0c3fffc3')
            print(f'{t:.2f},{hits},{pc:06x},{int(icon)}', file=log, flush=True)
            if seen is None and icon:
                seen = t
                if trace:
                    probe = FinderTrace(c)
            if seen is None or t - seen < 4:
                continue
            samples.append(hits)
            verdict = classify(samples, icon)
            if verdict and len(samples) >= observe:
                return verdict
            if len(samples) >= max(35, observe):
                break
    return 'inconclusive'


def trial(args, disabled):
    directory = Path(tempfile.mkdtemp(prefix='run-', dir=args.out))
    print(directory, *disabled, flush=True)
    disk = directory / 'test.hdv'
    result = dict(disabled=disabled, source=str(args.disk), result='inconclusive',
                  emulator=str(args.exe), emulator_sha256=hashlib.sha256(args.exe.read_bytes()).hexdigest())
    metadata = directory / 'run.json'
    try:
        shutil.copyfile(args.disk, disk)
        result['sha256'] = hashlib.sha256(disk.read_bytes()).hexdigest()
        metadata.write_text(json.dumps(result, indent=2))
        prepare(args.cp2, disk, disabled)
        sock = f'/tmp/gs125-{directory.name}.sock'
        with (directory / 'emu.log').open('w') as log:
            proc = subprocess.Popen([args.exe, '--no-quit-confirm', '--debug', sock,
                                     '-s', '-p', '5', '-ds7d1=' + str(disk)], cwd=ROOT,
                                    stdout=log, stderr=subprocess.STDOUT)
        c = Client()
        try:
            wait_for('socket', lambda: Path(sock).exists(), 15)
            c.connect(sock)
            c.hello()
            boot(c)
            result['result'] = measure(c, directory, args.observe, args.trace)
        except TimeoutError:
            if proc.poll() is None and Path(sock).exists():
                (directory / 'screen.txt').write_text(text(c))
                (directory / 'shr.bin').write_bytes(pixels(c, 0, 0, 32000))
            raise
        finally:
            if proc.poll() is None:
                try:
                    c.quit()
                    proc.wait(timeout=12)
                except Exception:
                    if proc.poll() is None:
                        proc.terminate()
                    proc.wait(timeout=12)
            c.close()
    except Exception as e:
        result['error'] = repr(e)
        raise
    finally:
        metadata.write_text(json.dumps(result, indent=2))
        print(result['result'], flush=True)
        disk.unlink(missing_ok=True)
    return result['result']


def select(groups, label):
    """Allow group names, zero-based slices, and exact GS/OS paths."""
    if label == 'baseline':
        return []
    files = []
    for part in label.split('+'):
        if part in groups:
            files.extend(groups[part])
        elif part in sum(groups.values(), []):
            files.append(part)
        else:
            match = re.fullmatch(r'(\w+):(\d+):(\d+)', part)
            if not match or match[1] not in groups:
                raise ValueError('Unknown selection: ' + part)
            group = groups[match[1]]
            start, end = int(match[2]), int(match[3])
            if not 0 <= start < end <= len(group):
                raise ValueError('Invalid range: ' + part)
            files.extend(group[start:end])
    if not files:
        raise ValueError('Empty selection: ' + label)
    return list(dict.fromkeys(files))


def narrow(run, candidates):
    """Minimize a quiet group. Check both halves instead of assuming a single cause."""
    if run([]) != 'polling' or run(candidates) != 'quiet':
        raise RuntimeError('Need a polling baseline and a quiet group to narrow')
    while len(candidates) > 1:
        mid = len(candidates) // 2
        for part in (candidates[:mid], candidates[mid:]):
            outcome = run(part)
            if outcome == 'inconclusive':
                raise RuntimeError('Could not verify Finder return')
            if outcome == 'quiet':
                candidates = part
                break
        else:
            print('Neither half alone stops polling. Check interactions:', *candidates)
            return
    print('Confirming with only', candidates[0], 'disabled')
    if run(candidates) == 'quiet' and run([]) == 'polling':
        print('Confirmed workaround:', candidates[0])
    else:
        raise RuntimeError('Inconsistent confirmation')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--disk', type=Path, default=DEFAULT_DISK)
    parser.add_argument('--cp2', type=Path, default=CP2)
    parser.add_argument('--exe', type=Path, default=ROOT / 'build/GSSquared')
    parser.add_argument('--out', type=Path, default=ROOT / 'build/issue125')
    parser.add_argument('--trace', action='store_true', help='trace Read Only and WakeUp after Finder appears')
    parser.add_argument('--observe', type=int, default=14, help='minimum post-settle samples (14 to 75)')
    parser.add_argument('--list', action='store_true', help='list candidates and exit')
    parser.add_argument('--bisect', action='store_true', help='narrow one quiet group')
    parser.add_argument('groups', nargs='*', help='baseline, init, finder, cdev, nda, group:start:end or exact path')
    args = parser.parse_args()
    if not 14 <= args.observe <= 75:
        parser.error('--observe must be between 14 and 75')
    args.exe = args.exe.resolve()
    groups = catalog(args.cp2, args.disk)
    if args.list:
        for name, paths in groups.items():
            for i, path in enumerate(paths):
                print(name, i, path)
        return
    if args.bisect and len(args.groups) != 1:
        parser.error('--bisect needs one group')
    try:
        sets = [select(groups, label) for label in args.groups or ['baseline']]
    except ValueError as error:
        parser.error(str(error))
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    if args.bisect:
        narrow(lambda files: trial(args, files), sets[0])
    else:
        for files in sets:
            if trial(args, files) == 'inconclusive':
                raise SystemExit('Could not verify Finder return')


if __name__ == '__main__':
    main()
