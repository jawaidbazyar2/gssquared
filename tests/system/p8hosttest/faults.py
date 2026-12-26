"""Guest MLI checks using disposable fixtures."""
import json
from pathlib import Path
import subprocess


def prepare_io(home, env, scenario, basic):
    """Build the macOS I/O fixture for this child process only."""
    library = home/'io.dylib'
    capacity = (8 if basic else 14) if scenario == 'quota' else 0
    subprocess.run(['clang', '-dynamiclib', '-Wall', '-DCAPACITY='+str(capacity),
                    '-DSHARE='+json.dumps(str(home/'share')), Path(__file__).with_name('io.c'),
                    '-o', library], check=True)
    env['DYLD_INSERT_LIBRARIES'] = str(library)


def exercise_failures(c, share, scenario, caller, wait_for_menu, unit):
    call, read, write = caller(c)
    target = share/'TARGET'

    def path(name):
        data = ('/HOST/'+name).encode()
        write(0x1100, bytes([len(data)])+data)

    def create(name, error=0):
        path(name)
        call(0xc0,[7,0,0x11,0xc3,6,0,0,1,0,0,0,0],error)

    def remove(name, error=0):
        path(name)
        call(0xc1,[1,0,0x11],error)

    def opened(name='TARGET', page=0x30, error=0):
        path(name)
        return call(0xc8,[3,0,0x11,0,page,0],error)[5]

    def space():
        path('')
        info = call(0xc4,[10,0,0x11]+[0]*15)
        return (int.from_bytes(info[5:7],'little'),int.from_bytes(info[8:10],'little'))

    def pos(cmd, n=0, error=0):
        result = call(cmd,[2,ref,*n.to_bytes(3,'little')],error)
        return int.from_bytes(result[2:],'little')

    def store(data, error=0, accepted=None):
        write(0x2000,data)
        params = call(0xcb,[4,ref,0,0x20,*len(data).to_bytes(2,'little'),255,255],error)
        count = int.from_bytes(params[6:],'little')
        assert count==(len(data) if accepted is None else accepted), count
        assert read(0x2000,len(data))==data

    if scenario=='collision':
        lower, upper = share/'Twin', share/'TWIN'
        lower.write_bytes(b'first')
        if upper.exists():
            raise RuntimeError('Use --temp-dir on a case-sensitive filesystem')
        upper.write_bytes(b'second')
        opened('TWIN',error=0x47)
        create('Twin',0x47)
        remove('twin',0x47)
        ref = opened('')
        call(0xca,[4,ref,0,0x20,0,2,0,0])
        assert b'TWIN' not in read(0x2000,512)
        call(0xcc,[1,ref])
        assert lower.read_bytes()==b'first' and upper.read_bytes()==b'second'
        print('Case collisions OK')
        return

    if scenario=='quota':
        for i in range(7):
            (share/f'F{i}').touch()
    create('TARGET')
    ref = opened()
    if scenario=='quota':
        assert space()==(14,11), space()
        data = bytes(range(256))*7
        store(data,0x48,1536)
        assert pos(0xcf)==pos(0xd1)==1536
        assert target.read_bytes()==data[:1536] and space()==(14,14)
        create('FULL',0x48)
        assert not (share/'FULL').exists()
        pos(0xd0,1537,0x48)
        store(b'X',0x48,0)
        assert pos(0xcf)==pos(0xd1)==1536
        pos(0xce,510)
        store(b'OK')
        assert target.read_bytes()==data[:510]+b'OK'+data[512:1536]
        pos(0xd0,512)
        assert space()==(14,11)
        create('A')
        create('B')
        pos(0xd0,513,0x48)  # one free block, but a sapling needs an index too
        remove('A')
        pos(0xd0,513)
        assert space()==(14,14)
        assert target.read_bytes()==data[:510]+b'OK\0'
        call(0xcc,[1,ref])
        remove('TARGET')
        remove('B')
        assert space()==(14,10)
        # Simulate external additions. The 13th child grows the directory.
        for i in range(7,10):
            (share/f'F{i}').touch()
        assert space()==(14,13)
        create('FULL',0x48)
        assert not (share/'FULL').exists()
        remove('F9')
        create('FIT')
        assert space()==(14,13)
        # A host-side addition can exceed capacity. Used space still reflects all visible files.
        (share/'EXTERNAL').write_bytes(bytes(1024))
        assert space()==(17,17)
        create('FULL',0x48)
        print('Quota and space recovery OK')
        return

    if scenario=='fault':
        assert space()[0]>100
        store(b'ABCDEFGHIJKLM',0x48,7)
        assert pos(0xcf)==pos(0xd1)==7 and target.read_bytes()==b'ABCDEFG'
        store(b'HIJKLM')
        assert pos(0xcf)==pos(0xd1)==13
        call(0xcd,[1,0],0x27)
        assert pos(0xcf)==13
        call(0xcd,[1,ref])
        create('SECOND')
        second = opened('SECOND',0x34)
        call(0xcc,[1,0],0x27)
        pos(0xcf,error=0x43)
        call(0xcf,[2,second,0,0,0],0x43)
        assert target.read_bytes()==b'ABCDEFGHIJKLM'
        assert opened()==ref
        call(0xcc,[1,ref])
        print('Short writes, unexpected ENOSPC, FLUSH and CLOSE failures OK')
        return

    store(b'original')
    for addr,count in [(0x100,4),(0xbeff,2),(0xffff,2),(0x2000,0xffff)]:
        for cmd in (0xca,0xcb):
            out = call(cmd,[4,ref,*addr.to_bytes(2,'little'),*count.to_bytes(2,'little'),255,255],0x56)
            assert out[6:]==bytes(2)
    call(0xcb,[4,ref,0,0x10,8,0,0,0],0x56)
    call(0xcb,[4,ref,0,0x20,1,0,0,0],0x56,dcb=0xfa)
    assert pos(0xcf)==8 and target.read_bytes()==b'original'
    for name in ('../SECRET','WORK//X','A\x00B','A'*16):
        create(name,0x40)
    create('target',0x47)
    create('OUTSIDE/X',0x44)
    remove('ESCAPE',0x46)
    assert (share.parent/'SECRET').read_bytes()==b'outside'
    target.chmod(0o444)
    store(b'X',0x4e,0)
    pos(0xd0,1,0x4e)
    assert target.read_bytes()==b'original' and pos(0xcf)==8
    target.chmod(0o644)
    call(0xcc,[1,ref])
    ref = opened()
    target.write_bytes(b'external')
    store(b'X',0x50,0)
    assert target.read_bytes()==b'external'
    call(0xcc,[1,ref])
    ref = opened()
    target.unlink()
    store(b'X',0x50,0)
    call(0xcc,[1,ref])
    create('TARGET')
    ref = opened()
    store(b'persist')
    moved = share.with_name('moved')
    share.rename(moved)
    create('OFFLINE',0x45)
    share.mkdir()
    (share/'TARGET').write_bytes(b'sentinel')
    store(b'X',0x45,0)
    create('OTHER',0x45)
    call(0xc5,[2,unit,0,0x20],0x45)
    before = read(0xbf31,15)
    call(0xc5,[2,0,0,0x20])
    assert read(0xbf31,1)[0]==before[0]-1
    assert b'HOST' not in read(0x2000,256)
    assert (share/'TARGET').read_bytes()==b'sentinel'
    assert (moved/'TARGET').read_bytes()==b'persist'
    assert not (moved/'OFFLINE').exists() and not (share/'OTHER').exists()
    share.rename(share.with_name('replacement'))
    moved.rename(share)
    call(0xc5,[2,unit,0,0x20])
    assert read(0xbf31,15)==before
    c.reset(cold_start=True)
    c.continue_()
    wait_for_menu(False)
    wait_for_menu(True)
    c.pause()
    pos(0xcf,error=0x43)
    assert target.read_bytes()==b'persist'
    ref = opened()
    pos(0xce,7)
    store(b'ed')
    print('Invalid buffers, permission loss, conflicts, root replacement and reset OK')
