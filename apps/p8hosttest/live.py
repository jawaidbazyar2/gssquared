"""Live Host Folder and BazFast checks for the stock macOS IIe and IIgs control panel layouts."""
import time
from gs2debug import REG_PC, REG_P, REG_SP, REG_PB, REG_DB, REG_E, REG_D, REG_Y, REG_X


def exercise_live(c, prefs, platform, caller, gs=False):
    def click(x,y):
        if gs and platform == 'p8':
            y += 152  # IIgs connections panel has additional rows
        c.mouse_move(x,y)
        time.sleep(.12)
        c.mouse_down(x,y)
        c.mouse_up(x,y)
        time.sleep(.25)
    def mode():
        v=(prefs/'system_settings.toml').read_text().split('[host_fst]')[-1].split('[')[0]
        return v

    if platform == 'bazfast':
        return test_bazfast(c, prefs, click, caller, gs)
    if platform == 'p8':
        for _ in range(250):
            if ']' in [line.rstrip() for line in c.video_text().as_lines()]:break
            time.sleep(.1)
        call,read,write=caller(c)
        assert read(0xbf00,3)==bytes.fromhex('4c74c7')
    else:
        time.sleep(2)
    c.key_down(61)  # F4
    c.key_up(61)
    time.sleep(1.1)
    if platform == 'p8':
        test_p8(c, caller, click, mode, gs)
    else:
        test_gsos(c, caller, click, mode)


def test_p8(c, caller, click, mode, gs):
    call,read,write=caller(c,gs=gs)
    c.pause()
    write(0x1100,b'\x0f/HOST/HELLO.TXT')
    ref=call(0xc8,[3,0,0x11,0,0x30,0])[5]
    c.continue_()
    # A writer blocks downgrade and Off, but GS/OS remains independent.
    click(430,288)
    assert "prodos8 = 'rw'" in mode()
    click(362,288)
    assert "prodos8 = 'rw'" in mode()
    click(430,236)
    assert "gsos = 'ro'" in mode()
    c.pause()
    call(0xca,[4,ref,0,0x20,13,0,0,0])
    assert read(0x2000,13)==b'BAZFAST TEST\r'
    call(0xcc,[1,ref])
    c.continue_()
    click(430,288)
    assert "prodos8 = 'ro'" in mode()
    c.pause()
    ref=call(0xc8,[3,0,0x11,0,0x30,0])[5]
    c.continue_()
    # A read-only reference remains read-only across a mode change.
    click(520,288)
    assert "prodos8 = 'rw'" in mode()
    click(430,288)
    assert "prodos8 = 'ro'" in mode()
    c.pause()
    call(0xcb,[4,ref,0,0x20,1,0,0,0],0x4e)
    call(0xcc,[1,ref])
    c.continue_()
    click(362,288)
    assert "prodos8 = 'off'" in mode()
    assert read(0xbf00,3)==bytes.fromhex('4cb7bf')
    click(520,288)
    assert read(0xbf00,3)==bytes.fromhex('4c74c7')
    assert "prodos8 = 'rw'" in mode()


def test_gsos(c, caller, click, mode):
    # Exercise the real WDM handler directly, without a GS/OS system disk.
    call,read,write=caller(c)
    def fst(cmd,err=0,cookie=0,access=3):
        c.pause()
        write(0x1032,bytes.fromhex('00110000'))
        write(0x103a,bytes.fromhex('00120000'))
        write(0x1042,bytes.fromhex('0040'))
        write(0x1100,bytes([3])+bytes(7)+bytes([access,0]))
        write(0x1200,b'\x0f\0:Host:HELLO.TXT')
        # WDM $FF, save A/X/Y and a completion flag, then spin.
        write(0x800,bytes.fromhex('42ff 8d0009 8e0209 8c0409 ee0609 80fe'))
        write(0x900,bytes(8))
        c.set_regs(REG_PC|REG_PB|REG_DB|REG_E|REG_D|REG_P|REG_SP|REG_X|REG_Y,pc=0x800,sp=0x1ef,p=4,d=0x1000,x=cmd,y=cookie)
        c.continue_()
        for _ in range(100):
            time.sleep(.03)
            r=read(0x900,8)
            if r[6]: break
        print(hex(cmd),r.hex())
        assert r[6]==1 and int.from_bytes(r[:2],'little')==err
        return int.from_bytes(r[2:4],'little')
    fst(0x8001)
    cookie=fst(0x2010)
    assert cookie>=0x8000
    click(430,388)
    assert "gsos = 'rw'" in mode()
    click(362,388)
    assert "gsos = 'rw'" in mode()
    click(430,440)
    assert "prodos8 = 'ro'" in mode()
    fst(0x2014,cookie=cookie)
    reader=fst(0x2010,access=1)
    click(430,388)
    assert "gsos = 'ro'" in mode()
    click(362,388)
    assert "gsos = 'ro'" in mode()
    fst(0x2014,cookie=reader)
    for op in (1,2,4,5,11,19,24,36,37):
        fst(0x2000+op,0x2b)
    fst(0x2010,0x4e)
    click(362,388)
    assert "gsos = 'off'" in mode()
    fst(0x2010,0x88,access=1)
    click(520,388)
    assert "gsos = 'rw'" in mode()
    cookie=fst(0x2010)
    fst(0x2014,cookie=cookie)
    fst(0x8002)


def test_bazfast(c, prefs, click, caller, gs):
    """Exercise both slot 7 STATUS entry formats and ProDOS 2.4.3 discovery."""
    call, read, write = caller(c, gs=gs)

    def wait_basic():
        for _ in range(400):
            if ']' in [line.strip() for line in c.video_text().as_lines()]:
                return
            time.sleep(.1)
        raise AssertionError(c.video_text().as_lines())

    def status(expected):
        # Run a guest JSR to BazFast's SmartPort entry, then loop at $0800+.
        c.pause()
        for extended in (False, True):
            inline = bytes.fromhex('40 00100000' if extended else '00 0010')
            write(0x800, bytes.fromhex('8d06c0 205ac7') + inline +
                  bytes.fromhex('8d0009 ee0109 80fe'))
            write(0x900, bytes(2))
            write(0x1000, bytes.fromhex('03 00 0011 000000'))
            write(0x1100, bytes(8))
            if gs:
                c.set_regs(REG_PB | REG_DB | REG_E | REG_D, e=1)
            c.set_regs(REG_PC | REG_SP | REG_P, pc=0x800, sp=0x1ef, p=0x24)
            c.continue_()
            time.sleep(.15)
            c.pause()
            assert read(0x900,2)==bytes([0,1]), read(0x900,2)
            assert read(0x1100,1)==bytes([expected]), read(0x1100,1)
        print("Standard and extended STATUS", expected)
        c.continue_()

    wait_basic()
    original = read(0xbf31,15)
    print("Original DEVLST", original.hex())
    default = 32 if gs else 8
    assert "units_override" not in (prefs/"system_settings.toml").read_text()
    status(default)
    for units in (8 if gs else 32, default):
        c.tap_key(61)
        time.sleep(1)
        click(510 if units == 8 else 556, 514 if gs else 362)
        settings = (prefs/'system_settings.toml').read_text()
        assert f'units_override = {units}' in settings.split('[bazfast]')[-1].split('[')[0], settings
        c.tap_key(61)
        time.sleep(.7)
        status(units)
        c.reset(cold_start=True)
        time.sleep(1)
        wait_basic()
        table = read(0xbf31,15)
        print(units, "DEVLST", table.hex())
        if units == default:
            assert table == original
        else:
            assert table != original
        if units == 8:
            # Both stock profiles have S3D1 available at eight units.
            assert table[table[0]+1] == 0x34
            c.paste_text('CATALOG /HOST\n')
            for _ in range(150):
                lines = ''.join(c.video_text().as_lines())
                if 'TOTAL BLOCKS:' in lines and 'HELLO.TXT' in lines:
                    break
                time.sleep(.1)
            else:
                raise AssertionError(lines)
            print(lines[lines.index("BLOCKS FREE:"):].strip())
            c.pause()
            call(0xc5,[2,0x30,0,0x20])
            assert read(0x2000,5)==b'\x34HOST'
            c.continue_()
