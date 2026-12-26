"""Exercise IIe boot, block driver persistence and cold reset in one session."""
import sys
from hashlib import sha256
from pathlib import Path

BLOCK = 37
SIZE = 1024 * 1024
PATTERN = bytes((i * 73 + (i >> 8) + 17) & 255 for i in range(512))


def driver(ctx, c, command, buffer, block=BLOCK):
    """Call the slot 7 ProDOS block driver while the IIe is paused."""
    from gs2debug import MEM_MAIN, REG_PC, REG_SP, REG_P
    # Select slot firmware. Patch JSR $C7xx from the ProDOS entry at $C7FF.
    # Save A and status, increment completion, then spin until paused.
    code = bytes.fromhex("8D06C0 ADFFC7 8D0A08 2000C7 8D0009 08 68 8D0109 EE0209 80FE")
    c.write_mem(MEM_MAIN, 0x800, code)
    c.write_mem(MEM_MAIN, 0x900, bytes(3))
    c.write_mem(MEM_MAIN, 0x2000, buffer)
    c.write_mem(MEM_MAIN, 0x42, bytes([command, 0x70, 0, 0x20, block & 255, block >> 8]))
    c.set_regs(REG_PC | REG_SP | REG_P, pc=0x800, sp=0x1ef, p=0x24)
    c.continue_()
    ctx.wait_for(lambda: c.read_mem(MEM_MAIN, 0x902, 1) == b"\x01", "slot 7 driver")
    c.pause()
    a, flags = c.read_mem(MEM_MAIN, 0x900, 2)
    ctx.event("driver", command=command, block=block, accumulator=a, carry=flags & 1)
    return a == 0 and not flags & 1


def collect(ctx):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    disk = ctx.work / "scratch.hdv"
    disk.write_bytes(bytes(SIZE))
    rom = ctx.build / "resources/roms/apple2e_enh/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        def menu():
            screen = bytes(b & 127 for b in c.video_text(page=1, mode=VIDEO_MODE_TEXT40).chars)
            return b"SYSTEM ID:06E000" in screen and b"(5) INTC8ROM" in screen

        if c.get_status().platform_id != 3:
            raise ValueError("wrong guest profile")
        ctx.wait_for(menu, "ProDOS startup menu", interval=0.2)
        ctx.observe("boot", True)
        ctx.screenshot("boot")
        c.pause()
        for cmd, buf in [(2, PATTERN), (1, bytes(512))]:
            if c.mount(7, 0, str(disk)):
                raise RuntimeError("could not mount disposable S7D1")
            ok = driver(ctx, c, cmd, buf)
            if c.unmount(7, 0):
                raise RuntimeError("could not eject disposable S7D1")
            if cmd == 2:
                expected = bytearray(SIZE)
                expected[BLOCK * 512:(BLOCK+1) * 512] = PATTERN
                saved = disk.read_bytes()
                ctx.observe("write", ok and saved == expected, driver_ok=ok,
                            saved_sha256=sha256(saved).hexdigest())
            else:
                actual = c.read_mem(MEM_MAIN, 0x2000, 512)
                ctx.observe("read", ok and actual == PATTERN, driver_ok=ok,
                            read_sha256=sha256(actual).hexdigest())
        # Erase the old screen so a stalled reset cannot pass on stale text.
        c.write_mem(MEM_MAIN, 0x400, bytes([0xa0]) * 1024)
        if menu():
            raise RuntimeError("startup screen did not clear")
        ctx.event("reset", cold=True)
        c.reset(cold_start=True)
        c.continue_()
        ctx.wait_for(menu, "startup menu after cold reset", interval=0.2)
        ctx.observe("reset", True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["boot-storage", *sys.argv[1:]]))
