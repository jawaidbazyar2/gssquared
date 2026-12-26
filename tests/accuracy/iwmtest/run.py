"""Run IWMTest 1.0 on ROM 01 using disposable media."""
import sys
import time
import zlib
from hashlib import sha256
from pathlib import Path

from iwm import BASE, SLOTS, decode

# IWMTEST.SYSTEM loaded at $2000. Fingerprint the entry and all five tables.
ENTRY = bytes.fromhex("20ac302018202010212093232042222011232000bf656c33")
LAYOUT = "27a2092284e3cb79fa638667d8603d112fdf01010e5d1a6c6d20dcab2070bd1d"


def protect(blank):
    disk = bytearray(blank)
    if disk[:4] != b"WOZ2" or disk[12:16] != b"INFO" or len(disk) < 23:
        raise ValueError("expected WOZ2 with INFO first")
    disk[22] = 1
    disk[8:12] = zlib.crc32(disk[12:]).to_bytes(4, "little")
    return disk


def collect(ctx):
    from gs2debug import MEM_MAIN

    # Any fresh 3.5-inch WOZ works. Keep the original outside the mounted set.
    blank = (ctx.package.parents[2] / "assets/floppyimages/blank-35-prodos.woz").read_bytes()
    drive2 = ctx.work / "drive2.woz"
    drive2.write_bytes(blank)
    protected = ctx.work / "protected.woz"
    protected.write_bytes(protect(blank))
    protected.chmod(0o444)
    replacement = ctx.work / "writable.woz"
    replacement.write_bytes(blank)
    ctx.event("prepare", protected_sha256=sha256(protected.read_bytes()).hexdigest(),
              blank_sha256=sha256(blank).hexdigest(), drive2="blank", replacement="blank")
    rom = ctx.build / "resources/roms/apple2gs/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", f"-ds5d1={protected}",
                      f"-ds5d2={drive2}", rom=rom) as c:
        if c.get_status().platform_id != 5:
            raise RuntimeError("expected IIgs ROM 01")

        def prompt(text, capture=None):
            def match():
                v = c.video_text()
                lines = [bytes(b & 127 for b in v.chars[i:i+v.cols]).decode("ascii")
                         for i in range(0, len(v.chars), v.cols)]
                screen = "\n".join(lines)
                return screen if text in screen else None
            screen = ctx.wait_for(match, text, interval=0.15)
            ctx.event("prompt", text=text)
            if capture:
                ctx.screenshot(capture)
            return screen

        prompt("Ensure there is a write-protected", "setup")
        if (c.read_mem(MEM_MAIN, 0x2000, len(ENTRY)) != ENTRY or
                c.read_mem(MEM_MAIN, BASE, SLOTS) != bytes(SLOTS)):
            raise ValueError("unexpected program or initial results")
        c.paste_text(" ")
        ctx.event("space")
        prompt("Eject the disk", "eject")
        if c.unmount(5, 0) != 0:
            raise RuntimeError("eject failed")
        ctx.event("eject", slot=5, unit=0)
        prompt("Insert a writeable disk", "insert")
        if c.mount(5, 0, str(replacement)) != 0:
            raise RuntimeError("insert failed")
        ctx.event("insert", slot=5, unit=0, writable=True)
        c.paste_text(" ")
        ctx.event("space")
        prompt("Test Results:")
        time.sleep(0.5)  # Let the guest finish drawing both columns.
        screen = prompt("Test Results:")
        block = c.read_mem(MEM_MAIN, BASE, 6*SLOTS)
        if sha256(block[SLOTS:]).hexdigest() != LAYOUT:
            raise ValueError("unexpected pointer or scoring tables")
        observations = decode(ctx.manifest, block[:SLOTS], block[3*SLOTS:], screen)
        for key, obs in observations.items():
            ctx.observe(key, obs["actual"], **obs["evidence"])


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["iwmtest", *sys.argv[1:]]))
