"""Run a destructive-in-guest-memory test in a disposable emulator instance."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'clients/python/src'))
from gs2debug import Client, MEM_MAIN, REG_PC, REG_SP, REG_P


# Global page version, final $BF03 target, original $BF00 target.
KERNELS = {
    '1.1.1': (0x01,0xfce5,0xbfb7),
    '1.9':   (0x08,0xfcec,0xbf4b),
    '2.0.3': (0x23,0xfcc8,0xbf4b),
    '2.4.2': (0x24,0xfc9e,0xbfb7),
    '2.4.3': (0x24,0xfc9c,0xbfb7),
}


def check_kernel(read, kernel):
    version, loader, _ = KERNELS[kernel]
    assert read(0xbfff,1)[0] == version and read(0xbf04,2) == loader.to_bytes(2,'little'), kernel


def select_basic(c):
    # Bitsy Bye displays the highlighted row in inverse video.
    time.sleep(2.5)
    for _ in range(6):
        if c.read_mem(MEM_MAIN,0x682,1) == b'\x02':
            c.tap_key(40,hold_s=.06)
            return
        c.tap_key(81,hold_s=.04)
        time.sleep(.3)
    raise RuntimeError("BASIC.SYSTEM not found in Bitsy Bye")


def basic(c, share, writable, quota=False, kernel=None):
    def wait_for(predicate):
        for _ in range(350):
            lines = [line.rstrip() for line in c.video_text().as_lines()]
            if any("ERROR" in line or "NOT FOUND" in line for line in lines):
                raise RuntimeError("\n".join(lines))
            if predicate(lines):
                return lines
            time.sleep(.1)
        raise RuntimeError('Timed out at BASIC screen\n' + '\n'.join(lines))

    wait_for(lambda lines: ']' in lines and 'PRODOS BASIC' in ''.join(lines))
    assert c.read_mem(MEM_MAIN, 0xbf00, 3) == bytes.fromhex('4c74c7')
    if kernel:
        check_kernel(caller(c)[1], kernel)
    if quota:
        c.paste_text('CATALOG /HOST\n')
        rows = wait_for(lambda rows: ']' in rows and 'TOTAL BLOCKS:' in ''.join(rows))
        print('\n'.join(row for row in rows if row))
        import re
        counts = re.findall(r'(?:BLOCKS FREE|BLOCKS USED|TOTAL BLOCKS):\s*([0-9]+)', ' '.join(rows))
        assert counts == ['5','3','8'], counts
        return
    if writable:
        def command(line):
            c.paste_text(line+'\n')
            rows = wait_for(lambda rows: ']' in rows and ']'+line in rows)
            print(line, rows[-4:])
            assert not any('LOCKED' in row or 'DISK FULL' in row for row in rows)

        command('CREATE /HOST/NEW,TDIR')
        command('PREFIX /HOST/NEW')
        command('10 PRINT "HELLO FROM PRODOS"')
        command('SAVE HELLO')
        program = share/'NEW'/'HELLO'
        saved = program.read_bytes()
        assert b'HELLO FROM PRODOS' in saved
        assert finder_info(program)[:2] == b'p\xfc'
        c.reset(cold_start=True)
        wait_for(lambda rows: ']' not in rows)
        wait_for(lambda rows: ']' in rows and 'PRODOS BASIC' in ''.join(rows))
        command('LOAD /HOST/NEW/HELLO')
        command('RUN')
        wait_for(lambda rows: 'HELLO FROM PRODOS' in rows)
        assert program.read_bytes() == saved
        return

    c.paste_text('CATALOG /HOST\n')
    lines = wait_for(lambda rows: ']' in rows and 'HELLO.TXT' in ''.join(rows))
    print('\n'.join(line for line in lines if line))
    assert 'TOTAL BLOCKS:' in ''.join(lines) and 'PATH NOT FOUND' not in ''.join(lines)
    c.paste_text('BLOAD /HOST/HELLO.TXT,A$4000,TTXT\n')
    wait_for(lambda rows: ']' in rows and 'BLOAD /HOST' in ''.join(rows))
    assert c.read_mem(MEM_MAIN, 0x4000, 13) == b'BAZFAST TEST\r'
    assert any('WORK' in line and 'DIR' in line for line in lines)
    for command in ('PREFIX /HOST/WORK', 'CATALOG', 'BLOAD SUB/LINES.TXT,A$4100,TTXT'):
        c.paste_text(command + '\n')
        lines = wait_for(lambda rows: ']' in rows and ']' + command in rows)
        print('\n'.join(line for line in lines if line))
        assert not any('ERROR' in line or 'NOT FOUND' in line for line in lines)
    assert c.read_mem(MEM_MAIN, 0x4100, 8) == b'ONE\rTWO\r'


def writable_calls(call, read, write, share, unit, volume):
    def path(name, addr=0x1100):
        write(addr,bytes([len(name)])+name.encode('ascii'))

    def create(name, kind=6, error=0, *, aux=0x1234):
        path(name)
        call(0xc0,[7,0,0x11,0xc3,kind,*aux.to_bytes(2,'little'),13 if kind==15 else 1,0x21,0x34,0,12],error)

    def info(name):
        path(name)
        return call(0xc4,[10,0,0x11]+[0]*15)

    def destroy(name, error=0):
        path(name)
        call(0xc1,[1,0,0x11],error)

    def rename(name, new, error=0):
        path(name)
        path(new,0x1200)
        call(0xc2,[2,0,0x11,0,0x12],error)

    def opened(name, page, error=0):
        path(name)
        return call(0xc8,[3,0,0x11,0,page,0],error)[5]

    def store(ref, data, error=0):
        write(0x2000,data)
        result = call(0xcb,[4,ref,0,0x20,len(data)&255,len(data)>>8,255,255],error)
        assert int.from_bytes(result[6:],'little') == (0 if error else len(data))
        assert read(0x2000,len(data)) == data

    def position(cmd, ref, n=0, error=0):
        result = call(cmd,[2,ref,n&255,n>>8&255,n>>16],error)
        return int.from_bytes(result[2:],'little')

    def prefix(name):
        path(name)
        call(0xc6,[1,0,0x11])

    def close(ref):
        call(0xcc,[1,ref])

    def read_file(ref, size):
        result = call(0xca,[4,ref,0,0x20,size&255,size>>8,0,0])
        assert int.from_bytes(result[6:],'little') == size
        return read(0x2000,size)

    vol = info('/HOST')
    assert int.from_bytes(vol[5:7],'little') > int.from_bytes(vol[8:10],'little')
    create('/HOST/TEST',15)
    prefix('/HOST/TEST')
    destroy('/HOST/TEST',0x50)
    create('BINARY')
    create('binary',error=0x47)
    disk = share/'TEST'/'BINARY'
    original = bytes(range(256))*4
    assert info('BINARY')[4:7] == bytes.fromhex('06 34 12')
    assert info('BINARY')[14:] == bytes.fromhex('21 34 00 0c')
    # macOS keeps resource forks separately. A data edit must preserve them.
    fork = Path(str(disk)+'/..namedfork/rsrc')
    fork.write_bytes(b'resource sentinel')
    ref = opened('BINARY',0x30)
    opened('binary',0x34,0x50)
    destroy('binary',0x50)
    rename('binary','other',0x50)
    store(ref,original)
    position(0xce,ref,509)
    store(ref,b'OVERWRITE')
    position(0xce,ref,1025,0x4d)
    assert position(0xcf,ref)==518 and position(0xd1,ref)==1024
    position(0xd0,ref,515)
    assert position(0xcf,ref)==515
    position(0xd0,ref,1200)
    expected = original[:509]+b'OVERWR'+bytes(685)
    call(0xcd,[1,ref])
    assert disk.read_bytes()==expected
    position(0xce,ref)
    assert read_file(ref,1200)==expected
    close(ref)
    path('BINARY')
    call(0xc3,[7,0,0x11,0xc1,6,0xad,0xde,0,0,0,0x21,0x32,30,11])
    assert info('BINARY')[10:14]==bytes([0x21,0x32,30,11])
    ref = opened('binary',0x30)
    store(ref,b'X',0x4e)
    position(0xd0,ref,0,0x4e)
    close(ref)
    rename('BINARY',volume+'/X',0x4e)
    rename('BINARY','/HOST/X',0x4e)
    rename('BINARY','RENAMED')
    assert (share/'TEST'/'RENAMED').read_bytes()==expected
    assert Path(str(share/'TEST'/'RENAMED')+'/..namedfork/rsrc').read_bytes()==b'resource sentinel'
    assert info('RENAMED')[4:7]==bytes.fromhex('06 ad de')
    create('TEXT',4,aux=0)
    assert finder_info(share/'TEST'/'TEXT')[:8] == b'TEXTpdos'
    assert info('TEXT')[4:7] == bytes.fromhex('04 00 00')
    rename('RENAMED','TEXT',0x47)
    ref = opened('TEXT',0x30)
    store(ref,b'ONE\rTWO\r')
    assert (share/'TEST'/'TEXT').read_bytes()==b'ONE\nTWO\n'
    position(0xce,ref)
    assert read_file(ref,8)==b'ONE\rTWO\r'
    close(ref)
    prefix('/HOST')
    destroy('TEST',0x4e)
    destroy('TEST/TEXT')
    destroy('TEST/RENAMED')
    destroy('TEST')
    assert not disk.parent.exists()
    # Outside references and replacements must never receive guest writes.
    create('OUTSIDE/NEW',error=0x44)
    assert not (share.parent/'NEW').exists()
    destroy('ESCAPE',0x46)
    os.link(share.parent/'SECRET',share/'LINK')
    opened('LINK',0x30,0x46)
    create('LINK',error=0x47)
    assert (share.parent/'SECRET').read_bytes()==b'outside'
    create('STALE')
    stale = opened('STALE',0x30)
    (share/'STALE').rename(share/'OLD')
    (share/'STALE').write_bytes(b'replacement')
    store(stale,b'X',0x50)
    position(0xd0,stale,1,0x50)
    close(stale)
    assert (share/'STALE').read_bytes()==b'replacement'
    assert (share/'OLD').read_bytes()==b''
    create('LIMIT')
    large = opened('LIMIT',0x30)
    position(0xd0,large,0xffffff)
    position(0xce,large,0xfffffe)
    store(large,b'AB',0x4d)
    assert position(0xcf,large)==0xfffffe
    store(large,b'A')
    assert position(0xcf,large)==0xffffff
    close(large)
    destroy('LIMIT')
    # Crossing the legacy 32 MiB display limit must not strand a
    # writable share with zero advertised free space.
    for filename in ('BIG1','BIG2','BIG3'):
        with (share/filename).open('xb') as large_file:
            large_file.truncate(0xffffff)
    vol = info('/HOST')
    assert int.from_bytes(vol[5:7],'little') > int.from_bytes(vol[8:10],'little')
    print('Writable calls OK')

    native = volume+'/PRODOS'
    write(0xbf94,b'\x01')
    before = read(0xbf58,24)
    native_ref = opened(native,0x30)
    assert 1<=native_ref<=8
    opened('HELLO.TXT',0x30,0x56)
    opened('HELLO.TXT',0x04,0x56)
    write(0xbf58+0x50//8,bytes([before[10]|0x80]))
    opened('HELLO.TXT',0x50,0x56)
    write(0xbf58+0x50//8,before[10:11])
    host_ref = opened('HELLO.TXT',0x34)
    call(0xca,[4,host_ref,0,0x30,1,0,0,0],0x56)
    assert position(0xcf,host_ref)==0
    assert host_ref==0x40
    opened(volume+'/BASIC.SYSTEM',0x34,0x56)
    call(0xd2,[2,native_ref,0,0x34],0x56)
    call(0xd2,[2,host_ref,0,0x30],0x56)
    call(0xd2,[2,host_ref,0,0x38])
    assert read(0x3800,13)==b'BAZFAST TEST\r'
    assert call(0xd3,[2,native_ref,0,0])[2:]==b'\0\x30'
    assert call(0xd3,[2,host_ref,0,0])[2:]==b'\0\x38'
    write(0xbf94,b'\x02')
    high_native = opened(volume+'/BASIC.SYSTEM',0x34)
    create('HIGH')
    high = opened('HIGH',0x3c)
    store(high,b'flush me')
    prefix(volume)
    assert read_file(host_ref,13)==b'BAZFAST TEST\r'
    prefix('/HOST')
    assert read_file(native_ref,64)==read(0x3000,64)
    call(0xcd,[1,0])
    assert position(0xcf,high)==8
    assert position(0xcf,high_native)==0
    close(0)
    position(0xcf,high,0,0x43)
    position(0xcf,high_native,0,0x43)
    assert position(0xcf,host_ref)==13 and position(0xcf,native_ref)==64
    assert (share/'HIGH').read_bytes()==b'flush me'
    refs = []
    for i in range(8):
        create('F'+str(i))
        refs.append(opened('F'+str(i),0x40+4*i,0x42 if i==7 else 0))
    assert refs[:7]==list(range(0x41,0x48))
    close(refs[2])
    assert opened('F7',0x48)==refs[2]
    for cmd in (0x80,0x81):
        call(cmd,[3,unit|4,0,0x20,2,0],0x88)
    call(0x80,[3,0x60,0,0x20,2,0])
    assert b'PRODOS' in read(0x2000,32)
    write(0xbf94,b'\0')
    close(0)
    assert read(0xbf58,24)==before
    print('Mixed native and host calls OK')


def finder_info(file):
    return bytes.fromhex(subprocess.check_output(['xattr','-px','com.apple.FinderInfo',file],text=True))


def filer(c, share, users, cp2):
    home = share.parent
    drive = home/'users.dsk'
    shutil.copyfile(users,drive)
    drive.chmod(0o444)
    subprocess.run([cp2,'extract',drive,'RAM5'],cwd=home,check=True)
    expected = (home/'RAM5').read_bytes()
    assert len(expected) == 1024

    def wait_for(text):
        for _ in range(500):
            screen = '\n'.join(c.video_text().as_lines())
            if text in screen:
                return
            if any(s in screen for s in ('FILE TOO LARGE','NOT FOUND','DISK FULL','I/O ERROR')):
                break
            time.sleep(.1)
        raise RuntimeError(f'Waiting for {text}\n{screen}')

    def launch(mount):
        wait_for('RETURN:SELECT')
        select_basic(c)
        wait_for('PRODOS BASIC')
        wait_for(']')
        if mount:
            assert c.mount(6,1,str(drive))==0
        c.paste_text('-/PRODOS/FILER\n')
        wait_for('PLEASE SELECT AN OPTION')
        c.paste_text('FC')
        wait_for('TO PATHNAME')

    def copy(source,dest):
        c.paste_text(source+'\n'+dest+'\n')
        wait_for('INSERT DISKS')
        c.paste_text('\n')
        wait_for('COPY COMPLETE')
        print('COPY COMPLETE', source, dest)

    launch(True)
    copy('/PRODOS/RAM5','/HOST/RAM5')
    assert (share/'RAM5').read_bytes()==expected
    assert finder_info(share/'RAM5')[:8]==b'p\x06\x20\x00pdos'
    c.reset(cold_start=True)
    launch(False)
    copy('/HOST/RAM5','/PRODOS.2.4.3/ROUNDTRIP')
    c.pause()
    call, read, write = caller(c)
    source_info = None
    for name in (b'/PRODOS/RAM5',b'/HOST/RAM5',b'/PRODOS.2.4.3/ROUNDTRIP'):
        write(0x1100,bytes([len(name)])+name)
        info = call(0xc4,[10,0,0x11]+[0]*15)
        print(name,info.hex())
        assert info[4:7]==bytes.fromhex('06 00 20')
        if source_info is None:
            source_info = info
        # CREATE can supply a new creation date for undated originals.
        assert info[3:14]==source_info[3:14]
        ref = call(0xc8,[3,0,0x11,0,0x80,0])[5]
        assert call(0xd1,[2,ref,0,0,0])[2:]==bytes.fromhex('00 04 00')
        assert call(0xca,[4,ref,0,0x60,0,4,0,0])[6:]==b'\0\4'
        assert read(0x6000,1024)==expected
        call(0xcc,[1,ref])
    assert drive.read_bytes()==users.read_bytes()


def caller(c, native_entry=0xbfb7, gs=False):
    def read(addr, size):
        return c.read_mem(MEM_MAIN, addr, size)

    def write(addr, data):
        c.write_mem(MEM_MAIN, addr, data)

    def call(cmd, params, expected=0, *, dcb=0x1000, native=False):
        # Select external slot ROM, set register sentinels, JSR MLI.
        code = bytes.fromhex('8d06c0 a22a a055 20')
        code += bytes([native_entry & 255 if native else 0, 0xbf, cmd, dcb & 255, dcb >> 8])
        # Save A, P, X, Y, SP and a completion flag. Spin until the next call.
        code += bytes.fromhex('8d0009 08 68 8d0109 8e0209 8c0309 ba 8e0409')
        if gs:
            code += bytes.fromhex('eb 8d0609')  # XBA, save hidden B
        code += bytes.fromhex('ee0509 80fe')
        write(0x800, code)
        write(0x900, bytes(7))
        write(dcb, bytes(params))
        if gs:
            from gs2debug import REG_A, REG_PB, REG_DB, REG_E, REG_D
            c.set_regs(REG_A | REG_PB | REG_DB | REG_E | REG_D, e=1, a=0x5a00)
        c.set_regs(REG_PC | REG_SP | REG_P, pc=0x800, sp=0x1ef, p=0x24)
        c.continue_()
        for _ in range(700):
            time.sleep(.02)
            if read(0x905, 1) == b'\x01':
                break
        c.pause()
        a, p, x, y, sp, done = read(0x900, 6)
        print(f'call ${cmd:02x} A={a:02x} P={p:02x} X={x:02x} Y={y:02x} SP={sp:02x}')
        assert done == 1, (c.get_regs().hex(), read(0xc774, 58).hex())
        assert a == expected and bool(p & 1) == bool(expected), (hex(cmd),hex(a),hex(expected))
        assert (x,y,sp) == (0x2a,0x55,0xef)
        if gs and not native and not (cmd in (0xcc,0xcd) and params[1]==0):
            assert read(0x906,1)==b'Z', "hidden accumulator changed"
        return read(dcb, len(params))

    return call, read, write


def host_unit(read):
    table = read(0xbf31,15)
    count = table[0]+1
    assert 1 <= count <= 14, table.hex()
    units = [u & 0xf0 for u in table[1:count]]
    choices = bytes.fromhex('70 f0 60 e0 50 d0 40 c0 30 20 a0 10 90')
    unit = next(u for u in choices if u not in units)
    assert table[count] == unit|4, table.hex()
    print('DEVLST',table.hex(' '),'HOST',hex(unit))
    return unit


def check_units(call, read, write, unit):
    # Compare the merged list with a native enumeration on the same boot.
    table = read(0xbf31,15)
    vectors = read(0xbf10,32)
    n = table[0]
    # Unused DEVLST bytes can be nonzero on 1.9. Remove just our entry.
    native = bytes([n-1])+table[1:n+1]+b'\0'+table[n+2:]
    def online(drive):
        write(0x2000,bytes(256))
        call(0xc5,[2,drive,0,0x20])
        return read(0x2000,256)

    record = bytes([unit|4])+b'HOST'+bytes(11)
    try:
        write(0xbf31,native)
        write(0x2000,bytes(256))
        call(0xc5,[2,0,0,0x20],native=True)
        local = read(0x2000,256)
        write(0xbf31,table)
        for _ in range(2):
            merged = online(0)
            assert merged == record+local[:240], (merged.hex(),local.hex())
            assert read(0xbf31,15)==table
        # Force an error in native ON_LINE after the entry is hidden.
        # Both native and host requests must respect the page bitmap.
        saved = read(0xbf5c,1)
        write(0xbf5c,bytes([saved[0]|0x80]))
        try:
            for drive in (0,unit):
                call(0xc5,[2,drive,0,0x20],0x56)
                assert read(0xbf31,15)==table
                assert read(0x2000,256)==merged
        finally:
            write(0xbf5c,saved)
        for drive in (unit,unit|4,unit|15):
            assert online(drive)[:16]==record
            assert read(0xbf30,1)==bytes([unit])
            for cmd in (0x80,0x81):
                call(cmd,[3,drive,0,0x20,2,0],0x88)
                assert read(0x2000,16)==record

        # Simulate another driver taking the unit. A full table must
        # remain untouched and absolute host paths still work.
        full = bytes([13])+bytes.fromhex('73 f3 63 e3 53 d3 43 c3 33 bf 23 a3 13 93')
        write(0xbf31,full)
        write(0x1100,b'\x05/HOST')
        call(0xc4,[10,0,0x11]+[0]*15)
        assert read(0xbf31,15)==full
        assert b'HOST' not in online(0)
        assert read(0xbf31,15)==full
        # Change the native table, leaving only S7D2 available.
        reduced = bytes([12])+full[1:2]+full[3:]+bytes(1)
        write(0xbf31,reduced)
        assert online(0xf4)[:5]==b'\xf4HOST'
        assert read(0xbf31,15)==bytes([13])+reduced[1:14]+b'\xf4'
        # Empty DEVLST uses DEVCNT=$FF.
        write(0xbf31,bytes([255])+bytes(14))
        assert online(0x70)[:5]==b'\x74HOST'
        assert read(0xbf31,15)==bytes([0,0x74])+bytes(13)
        assert read(0xbf10,32)==vectors
    finally:
        write(0xbf31,native)
    assert online(unit)[:16]==record
    assert read(0xbf31,15)==table
    print('PFI enumeration OK')


def duplicate_name(c, call, read, write, image):
    table = read(0xbf31,15)
    assert c.mount(6,1,str(image))==0
    try:
        write(0x2000,bytes(256))
        call(0xc5,[2,0,0,0x20])
        records = read(0x2000,256)
        assert records.count(b'HOST')==1 and b'\xe4HOST' in records, records.hex()
        assert read(0xbf31,1)[0]==table[0]-1
        write(0x1100,b'\x0f/HOST/HELLO.TXT')
        call(0xc4,[10,0,0x11]+[0]*15,0x46)
    finally:
        c.unmount(6,1)
    write(0x2000,bytes(256))
    call(0xc5,[2,0,0,0x20])
    assert read(0xbf31,15)==table
    assert read(0x2001,4)==b'HOST'
    call(0xc4,[10,0,0x11]+[0]*15)
    print('Native /HOST conflict and recovery OK')


def check_detection(c, read, write, target):
    # Simulate replacement by a new loader. Spin in main RAM while the
    # frame callback examines each page, without executing a damaged MLI.
    page = bytearray(read(0xbf00,256))
    page[1:3] = target.to_bytes(2,'little')
    page[0x32+page[0x31]] = 0
    page[0x31] -= 1
    page[0x9b] = 0x55
    write(0x800,bytes.fromhex('8d06c0 80fe'))
    c.set_regs(REG_PC | REG_P, pc=0x800, p=0x24)
    def probe(data):
        write(0xbf00,data)
        c.continue_()
        time.sleep(.2)
        c.pause()
        return read(0xbf00,256)
    changes = {1:0x10, 4:0, 0xff:0xff, 0xb7:0xea, 0x9b:0xaa, 0x31:14}
    if target == 0xbf4b:
        changes[0x4b] = 0xea
    for offset, value in changes.items():
        invalid = page.copy()
        invalid[offset] = value
        result = probe(bytes(invalid))
        assert result[:6] == invalid[:6] and result[0x31:0x40] == invalid[0x31:0x40], hex(offset)
    assert probe(bytes(page))[:3] == bytes.fromhex('4c74c7')
    print('MLI detection guards OK')


def transition(c, share, checkpoint=None, accelerate=False):
    """Boot a disposable GS/OS volume with transition.s as System:Start."""
    started = time.monotonic()
    next_sample = 30
    def wait_for(predicate, timeout=240):
        nonlocal next_sample
        deadline = time.monotonic()+timeout
        while time.monotonic()<deadline:
            status = c.read_mem(MEM_MAIN,0xe00400,10)
            if checkpoint and time.monotonic() - started >= next_sample:
                checkpoint(next_sample, status)
                next_sample += 30
            if status[:4]==bytes.fromhex('5348adde'):
                raise RuntimeError("QuitGS failed: "+status.hex())
            if predicate(status):
                return
            time.sleep(.2)
        raise RuntimeError(f"Timed out: {status.hex()} {c.video_text().as_lines()}")

    def prompt(_):
        lines = [line.strip() for line in c.video_text().as_lines()]
        if any('Battery RAM has been changed' in line for line in lines):
            # The GS/OS fixture can request confirmation of fresh IIgs BRAM.
            c.tap_key(40)
            time.sleep(1)
            return False
        return ']' in lines and 'PRODOS BASIC' in ''.join(lines)

    if accelerate:
        c.key_down(73)  # Insert selects 14.3 MHz while booting.
    try:
        wait_for(prompt)
    finally:
        if accelerate:
            c.key_up(73)
    # Let the GS/OS launcher finish supplying its startup input.
    c.paste_text('\n')
    wait_for(lambda s: sum(line.strip()==']' for line in c.video_text().as_lines())>=2, 10)
    assert c.read_mem(MEM_MAIN,0xbf00,3)==bytes.fromhex('4c74c7')
    check_kernel(caller(c)[1],'2.0.3')
    c.paste_text('CATALOG /HOST\n')
    wait_for(lambda s: 'HELLO.TXT' in ''.join(c.video_text().as_lines()) and
             'TOTAL BLOCKS:' in ''.join(c.video_text().as_lines()), 15)
    print("P8 catalog", [l.strip() for l in c.video_text().as_lines() if l.strip()])
    c.paste_text('BLOAD /HOST/HELLO.TXT,A$4000,TTXT\n')
    wait_for(lambda s: prompt(s) and c.read_mem(MEM_MAIN,0x4000,13)==b'BAZFAST TEST\r', 15)
    print("P8 loaded HELLO.TXT")
    c.paste_text('10 PRINT "RETURN"\nSAVE /HOST/ROUNDTRIP\n')
    result = share/'ROUNDTRIP'
    wait_for(lambda s: result.exists() and b'RETURN' in result.read_bytes() and prompt(s), 15)
    print("P8 saved ROUNDTRIP, returning to GS/OS")
    c.paste_text('BYE\n')
    wait_for(lambda s: s[:8]==bytes.fromhex('53480d6000000000'))
    assert c.read_mem(MEM_MAIN,0xbf00,3)!=bytes.fromhex('4c74c7')


def gs_stock(c, share):
    """Boot the unmodified 2.4.3 menu with a full native IIgs device table."""
    from gs2debug import MEM_MEGAII_RAW
    for _ in range(400):
        if 'RETURN:SELECT' in ''.join(c.video_text().as_lines()):
            break
        time.sleep(.1)
    select_basic(c)
    basic(c,share,False)
    c.pause()
    call, read, write = caller(c,gs=True)
    check_kernel(read,'2.4.3')
    table = read(0xbf31,15)
    assert table[0]==13 and all(u & 15 != 4 for u in table[1:]), table.hex()
    path = b'/HOST/HELLO.TXT'
    write(0x1100, bytes([len(path)])+path)
    ref = call(0xc8,[3,0,0x11,0,0x60,0])[5]
    # Hires page 1 is shadowed during BASIC. Verify both banks.
    call(0xca,[4,ref,0,0x20,13,0,0,0])
    assert read(0x2000,13)==c.read_mem(MEM_MEGAII_RAW,0x2000,13)==b'BAZFAST TEST\r'
    call(0xcc,[1,ref])
    # CLOSE all invokes the real MLI, which can itself clobber B.
    call(0xcc,[1,0],native=True)
    native_b = read(0x906,1)
    call(0xcc,[1,0])
    assert read(0x906,1)==native_b
    assert read(0xbf31,15)==table


def exercise(c, share, writable, scenario, conflict=None, kernel=None):
    target = KERNELS[kernel or '2.4.3'][2]
    volume = '/PRODOS.TEST' if kernel else '/PRODOS.2.4.3'
    call, read, write = caller(c, target)

    def wait_for_menu(visible):
        for _ in range(300):
            screen = '\n'.join(c.video_text().as_lines())
            ready = 'PRODOS BASIC' in screen and ']' in screen if kernel else 'RETURN:SELECT' in screen
            if ready == visible:
                if not visible or read(0xbf00, 3) == bytes.fromhex('4c74c7'):
                    return
            time.sleep(.1)
        raise RuntimeError(f'Unexpected boot state: {read(0xbf00,256).hex()}\n{screen}')

    wait_for_menu(True)
    check_kernel(read, kernel or '2.4.3')
    before = host_unit(read)
    if scenario:
        from faults import exercise_failures
        c.pause()
        return exercise_failures(c, share, scenario, caller, wait_for_menu, before)
    # BASIC may clear its prefix. Wait for the old screen to disappear
    # before looking for a fresh boot and a second wrapper installation.
    c.reset(cold_start=True)
    wait_for_menu(False)
    wait_for_menu(True)
    c.pause()
    print('Reboot OK, MLI vector', read(0xbf00, 3).hex())

    unit = host_unit(read)
    assert unit==before
    if writable:
        return writable_calls(call, read, write, share, unit, volume)
    if kernel:
        check_detection(c, read, write, target)
        assert host_unit(read) == unit
    check_units(call,read,write,unit)
    if conflict:
        duplicate_name(c,call,read,write,conflict)

    # ProDOS 1.1.1 FILER uses a zero-page list for single-unit ON_LINE
    # and GET_FILE_INFO, then checks available space before creating a file.
    call(0xc5, [2,unit,0,0x20], dcb=0xe9)
    assert read(0x2000,5) == bytes([unit|4])+b'HOST'
    write(0x1100, b'\x05/HOST')
    root_info = call(0xc4, [10,0,0x11] + [0]*15, dcb=0xe9)
    assert root_info[7] == 0x0f and root_info[5:7] == root_info[8:10]
    write(0x1100, b'\x0a/HOST/RAM5')
    call(0xc0, [7,0,0x11,0xc3,6,0,0,1,0,0,0,0], 0x4e, dcb=0xe9)
    assert not (share/'RAM5').exists()
    write(0x1100,b'\x0f/HOST/HELLO.TXT')
    write(0x1200,b'\x0a/HOST/RAM5')
    call(0xc1,[1,0,0x11],0x4e)
    call(0xc2,[2,0,0x11,0,0x12],0x4e)
    call(0xc3,[7,0,0x11,0xc3,6]+[0]*9,0x4e)
    write(0x2000, bytes(256))
    call(0xc5, [2,0,0,0x20])
    units = read(0x2000,256)
    print("ON_LINE", [units[i+1:i+1+(units[i]&15)] for i in range(0,256,16) if units[i]&15])
    assert units.count(bytes([unit|4])+b'HOST') == 1 and b'PRODOS' in units
    call(0x80,[3,unit,0,0x20,2,0],0x88)
    call(0x80,[3,0x60,0,0x20,2,0])
    assert b'PRODOS' in read(0x2000,32)
    for path in [b'/HOST', b'/host/hello.txt']:
        write(0x1100, bytes([len(path)]) + path)
        call(0xc4,[10,0,0x11]+[0]*15)
        write(0x3000, bytes(512))
        ref = call(0xc8,[3,0,0x11,0,0x30,0], dcb=0xe9)[5]
        assert ref == 0x40
        # FILER can copy directly from OPEN's buffer before any READ.
        preload = read(0x3000, 512)
        assert call(0xcf, [2,ref,0,0,0])[2:] == bytes(3)
        args = [4,ref,0,0x20,0,2,0,0]
        size = int.from_bytes(call(0xca,args)[6:8], 'little')
        data = read(0x2000,size)
        assert preload[:size] == data
        if path == b'/HOST':
            assert size == 512 and b'HELLO.TXT' in data
        else:
            assert data == b'BAZFAST TEST\r'
        call(0xca,args,0x4c)
        call(0xcb,args,0x4e)
        call(0xd0,[2,ref,0,0,0],0x4e)
        call(0xcc,[1,ref])
        call(0xca,args,0x43)

    def path(name):
        data = name.encode('ascii')
        write(0x1100, bytes([len(data)]) + data)

    def prefix(name, error=0):
        path(name)
        call(0xc6, [1, 0, 0x11], error)

    def get_prefix():
        call(0xc7, [1, 0, 0x12])
        return read(0x1201, read(0x1200, 1)[0])

    def info(name, error=0):
        path(name)
        return call(0xc4, [10, 0, 0x11] + [0]*15, error)

    def opened(name, index, error=0):
        path(name)
        return call(0xc8, [3, 0, 0x11, 0, 0x30 + 4*index, 0], error)[5]

    def fetch(ref, count):
        result = call(0xca, [4, ref, 0, 0x20, count & 255, count >> 8, 0, 0])
        return read(0x2000, int.from_bytes(result[6:], 'little'))

    prefix('/host/Work/')
    assert get_prefix() == b'/HOST/WORK/'
    prefix('sub')
    assert get_prefix() == b'/HOST/WORK/SUB/'
    prefix('Lines.Txt', 0x4b)
    prefix(volume+'/MISSING', 0x46)
    assert get_prefix() == b'/HOST/WORK/SUB/'
    info('../HELLO.TXT', 0x40)
    info('/HOST//Work', 0x40)
    info('/HOST/ESCAPE', 0x46)
    info('/HOST/OUTSIDE/SECRET', 0x44)
    info('/HOST/NO/SUCH', 0x44)
    info('A'*16, 0x40)
    assert info('/HOST/Work')[7] == 0x0d
    meta = info('mixed.txt')
    assert meta[4:7] == bytes.fromhex('06 34 12')
    assert meta[10:14] != bytes(4)

    first = opened('lines.txt', 0)
    second = opened('Mixed.Txt', 1)
    assert (first, second) == (0x40, 0x41)
    opened('Mixed.Txt', 1, 0x56)
    call(0xc9, [3, first, 0x7f, 13])
    write(0x2000, b'........')
    assert fetch(first, 8) == b'ONE\r'
    assert read(0x2004, 4) == b'....'
    assert fetch(second, 8) == b'BIN\nDATA'
    assert call(0xcf, [2, first, 0, 0, 0])[2:] == b'\x04\0\0'
    assert fetch(first, 8) == b'TWO\r'
    call(0xce, [2, first, 0, 0, 0])
    call(0xc9, [3, first, 0, 0])
    assert fetch(first, 8) == b'ONE\rTWO\r'
    call(0xd2, [2, first, 0, 0x34], 0x56)
    call(0xd2, [2, first, 0, 0x38])
    assert call(0xd3, [2, first, 0, 0])[2:] == b'\0\x38'
    call(0xcc, [1, second])

    sub = share/'Work'/'Sub'
    directory = opened('/HOST/WORK/SUB', 1)
    assert fetch(directory, 5) == b'\0\0\0\0\xe3'
    (sub/'Added').write_bytes(b'fresh')
    before = fetch(directory, 512)
    assert before.startswith(b'SUB') and b'ADDED' not in before
    call(0xcc, [1, directory])
    directory = opened('/HOST/WORK/SUB', 1)
    after = fetch(directory, 512)
    assert b'ADDED' in after
    i = after.index(b'MIXED.TXT') - 1
    assert after[i+16] == 6 and after[i+31:i+33] == b'\x34\x12'
    assert after[i+33:i+37] == meta[10:14]
    call(0xcc, [1, directory])
    for i in range(10):
        (sub/f'FILE{i}').touch()
    directory = opened('/HOST/WORK/SUB', 1)
    data = fetch(directory, 1024)
    assert len(data) == 1024 and data[37:39] == b'\x0d\0'
    assert b'MIXED.TXT' in data[512:]
    call(0xcc, [1, directory])

    call(0xd2, [2, first, 0, 0x30])
    refs = [opened(f'FILE{i}', i+1) for i in range(7)]
    assert refs == list(range(0x41, 0x48))
    opened('FILE8', 8, 0x42)
    prefix(volume)
    assert get_prefix() == volume.encode()+b'/'
    assert info('PRODOS')[4] == 0xff
    call(0xce, [2, first, 0, 0, 0])
    assert fetch(first, 3) == b'ONE'
    call(0xcc, [1, 0])
    call(0xcf, [2, first, 0, 0, 0], 0x43)
    prefix('/HOST')
    prefix('')
    assert read(0xbf9a, 1) == b'\0'
    call(0xc7, [1, 0, 0x12])
    assert read(0x1200, 1) == b'\0'


def prepare_home(home, args):
    """Prepare only the caller-provided disposable home and its disk copies."""
    prefs = home/'Library/Application Support/jawaidbazyar2/GSSquared'
    prefs.mkdir(parents=True)
    (home/'Documents').mkdir()
    share = home/'share'
    share.mkdir()
    (share/'HELLO.TXT').write_bytes(b'BAZFAST TEST\r')
    sub = share/'Work'/'Sub'
    sub.mkdir(parents=True)
    (sub/'Lines.Txt').write_bytes(b'ONE\nTWO\n')
    if not (args.basic or args.transition):
        mixed = sub/'Mixed.Txt'
        mixed.write_bytes(b'BIN\nDATA')
        finder = b'p\x06\x12\x34pdos' + bytes(24)
        subprocess.run(['xattr', '-wx', 'com.apple.FinderInfo', finder.hex(), mixed], check=True)
        (home/'SECRET').write_bytes(b'outside')
        (share/'ESCAPE').symlink_to(home/'SECRET')
        (share/'OUTSIDE').symlink_to(home, target_is_directory=True)
    settings = f"gs2_settings_version = 1\n[host_fst]\ndir = '{share}'\n"
    if not args.live:
        settings += "prodos8 = 'rw'\n" if args.writable else "prodos8 = 'ro'\n"
    (prefs/'system_settings.toml').write_text(settings)
    conflict = None
    if args.conflict:
        conflict = home/'conflict.po'
        subprocess.run([args.cp2,'cdi',conflict,'140k','prodos'],check=True)
        subprocess.run([args.cp2,'move',conflict,':','HOST'],check=True)
        conflict.chmod(0o444)
    disk = home/('boot.hdv' if args.transition else 'boot.po')
    if args.kernel:
        source = home/('source'+args.disk.suffix)
        shutil.copyfile(args.disk,source)
        subprocess.run([args.cp2,'cdi',disk,'140k','prodos'],check=True)
        subprocess.run([args.cp2,'move',disk,':','PRODOS.TEST'],check=True)
        subprocess.run([args.cp2,'copy',source,'PRODOS','BASIC.SYSTEM',disk],check=True)
    else:
        shutil.copyfile(args.disk,disk)
    original = disk.read_bytes()
    disk.chmod(0o644 if args.filer or args.transition else 0o444)
    return prefs, share, conflict, disk, original


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("disk", type=Path, help="Boot image or source disk for --kernel")
    parser.add_argument("--live", choices=["p8","gsos","bazfast"], help="Test F4 mode changes on a disposable BASIC boot disk")
    parser.add_argument("--transition", action="store_true", help="Boot a prepared GS/OS transition test HDV")
    parser.add_argument("--platform", type=int, choices=[3,5,6], default=3, help="Enhanced IIe, IIgs ROM 01 or ROM 03")
    parser.add_argument("--kernel", choices=KERNELS, help="Build a temporary BASIC boot disk from PRODOS and BASIC.SYSTEM")
    parser.add_argument("--filer", type=Path, help="ProDOS 1.1.1 User's Disk for round trip on writable copies")
    parser.add_argument("--cp2", type=Path, default=Path.home()/'src/cp2_1.0.5_osx-x64_sc/cp2')
    parser.add_argument("--writable", action="store_true", help="Test writes inside the disposable share")
    parser.add_argument("--basic", action="store_true", help="Use a disk booting BASIC.SYSTEM directly")
    parser.add_argument("--failures", choices=["quota","fault","safety","collision"])
    parser.add_argument("--temp-dir", type=Path, default=Path('/tmp'), help="Disposable fixture parent (case-sensitive for collision)")
    parser.add_argument("--conflict", action="store_true", help="Test a native HOST disk in drive 2 using cp2")
    args = parser.parse_args()
    if args.live == 'gsos' and args.platform == 3:
        args.platform = 5
    if args.transition:
        if args.platform==3 or args.live or args.kernel or args.basic or args.filer or args.failures or args.conflict:
            parser.error("--transition requires a IIgs and a prepared test volume")
        args.writable = True
    if args.platform in (5,6) and not (args.basic or args.live or args.transition) and (
            args.kernel or args.filer or args.failures or args.conflict or args.writable):
        parser.error("Use --basic for IIgs tests outside the stock 2.4.3 menu")
    if args.live and (args.basic or args.failures or args.filer or args.conflict or args.writable):
        parser.error("--live is a separate scenario")
    if args.kernel and (args.filer or args.failures or args.conflict):
        parser.error("--kernel supports MLI and BASIC tests only")
    if args.conflict and (args.basic or args.filer or args.failures or args.writable):
        parser.error("--conflict extends the read-only MLI run")
    if args.basic and args.failures not in (None,"quota"):
        parser.error("Only the quota scenario uses BASIC")
    if args.filer and (args.basic or args.failures):
        parser.error("Run FILER separately")
    if args.filer or args.failures:
        args.writable = True
    with tempfile.TemporaryDirectory(dir=args.temp_dir) as tmp:
        home = Path(tmp).resolve()
        prefs, share, conflict, disk, original = prepare_home(home, args)
        sock = str(home/'test.sock')
        env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home))
        if args.failures in ('fault', 'quota'):
            from faults import prepare_io
            prepare_io(home, env, args.failures, args.basic)
        with (home/'emu.log').open('w') as log:
            slot = 7 if args.transition else 6
            proc = subprocess.Popen([ROOT/'build/GSSquared','-p',str(args.platform),f'-ds{slot}d1={disk}',
                                     '--debug',sock,'--no-quit-confirm'],env=env,stdout=log,stderr=log)
            try:
                with Client() as c:
                    for _ in range(200):
                        try:
                            c.connect(sock)
                            break
                        except OSError:
                            time.sleep(.05)
                    c.hello()
                    try:
                        if args.transition:
                            transition(c,share)
                        elif args.live:
                            from live import exercise_live
                            exercise_live(c, prefs, args.live, caller, args.platform in (5,6))
                        elif args.filer:
                            filer(c,share,args.filer,args.cp2.resolve())
                        elif args.platform in (5,6) and not args.basic:
                            gs_stock(c,share)
                        elif args.basic:
                            basic(c, share, args.writable, args.failures=="quota", args.kernel)
                        else:
                            exercise(c, share, args.writable, args.failures, conflict, args.kernel)
                    except Exception:
                        print((home/'emu.log').read_text()[-1200:])
                        raise
                    finally:
                        c.quit()
                assert proc.wait(timeout=10) == 0
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(timeout=10)
        if args.failures=='safety':
            assert (share/'TARGET').read_bytes()==b'persisted'
        if not (args.filer or args.transition):
            assert disk.read_bytes() == original
        assert (share/'HELLO.TXT').read_bytes() == b'BAZFAST TEST\r'
        print('PASS')


if __name__ == '__main__':
    main()
