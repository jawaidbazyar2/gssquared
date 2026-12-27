"""Drive menu item 2 of Arekkusu's MemState_260731 disk."""
from contextlib import contextmanager
import hashlib
import sys
from pathlib import Path

# ROM folder, first three SYSID bytes, main RAM KiB, text width.
PROFILES = {
    1: ("apple2_plus", "EAEAEA", 64, 40),
    3: ("apple2e_enh", "06E000", 128, 40),
    5: ("apple2gs", "06E001", 8192, 80),
    6: ("apple2gs_rom3", "06E003", 8192, 80),
}
# The program modifies its own instructions after this entry region.
ENTRY = "88db71ab51ade944ec644ffb6757ffdd78bc513b685e421f114cc7dfef1424f9"


def lines(video):
    # Apple II inverse uppercase uses character codes $00–$1F.
    text = "".join(chr(x if x >= 32 else x + 64) for x in (b & 127 for b in video.chars))
    return [text[i:i + video.cols] for i in range(0, len(text), video.cols)]


def finished(rows, width):
    if len(rows) != 24 or len(rows[-1]) != width or not rows[-1].startswith("]"):
        return None
    verdict = rows[-1][-5:-1]
    if verdict not in ("PASS", "FAIL"):
        return None
    screen = "\n".join(rows)
    if not all(name in screen for name in ("ALTZP", "INTCX", "LCRO", "LCRW")):
        raise ValueError("incomplete MEMSTATE matrix")
    return verdict


def decode(platform, block):
    # 22 rows of 32 bytes per pass. IIgs also stores four Mega II IRQ words.
    gs = platform != 3
    if len(block) != (1420 if gs else 706):
        raise ValueError("incomplete result buffer")
    for base in ([0, 704] if gs else [0]):
        if any(not block[base + row * 32] & 128 for row in (0, 3, 12, 17)):
            raise ValueError("missing matrix header")
    lc = block[-4:] if gs else block[-2:]
    evidence = {"lc_bytes": lc.hex()}
    if gs:
        first, second, switched, normal = (block[i:i+2] for i in range(1408, 1416, 2))
        evidence.update(irq_words=block[1408:1416].hex(),
                        irq_match=normal == second and switched == (first if platform == 5 else second))
    ro = lc[::2] == (b"\x03\x03" if gs else b"\x03")
    rw = lc[1::2] == (b"\x0f\x07" if gs else b"\x0f")
    return ro, rw, evidence


@contextmanager
def program(ctx, key, name, *, vidmodes=False):
    from gs2debug import VIDEO_MODE_TEXT40

    machine, system, ram, width = PROFILES[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected debug platform")

        def menu():
            rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
            ready = ("(@) EXAMPLES" in "\n".join(rows) and "(6) BEAMPOS" in rows[8] if vidmodes
                     else "(5) INTC8ROM" in rows[7] and "(2) MEMSTATE" in rows[4])
            if ready:
                if f"({key}) {name}" not in "\n".join(rows):
                    raise ValueError(f"missing {name} menu entry")
                return rows[0].strip()

        disk = "VidModes" if vidmodes else "MemState"
        identity = ctx.wait_for(menu, f"{disk} startup menu", interval=0.2)
        if not identity.startswith("SYSTEM ID:" + system):
            raise ValueError(f"unexpected guest identity {identity}")
        ctx.event("menu", identity=identity, profile_ram_kib=ram, drive="S6D1", key=key)
        c.paste_text(key)
        yield c


@contextmanager
def gs_result(ctx, key, name, width, signature):
    """Wait for Applesoft to return from one of the three IIgs programs."""
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80

    with program(ctx, key, name) as c:
        def terminal():
            mode = VIDEO_MODE_TEXT40 if width == 40 else VIDEO_MODE_TEXT80
            rows = lines(c.video_text(page=1, mode=mode))
            if any(row.startswith("]") for row in rows[12:]):
                return rows

        def read(address, size):
            return c.read_mem(MEM_MAIN, address, size)

        rows = ctx.wait_for(terminal, f"{name} BASIC prompt", interval=0.2)
        if read(0x6000, 8).hex() != signature:
            raise ValueError(f"unexpected {name}.B entry")
        yield rows, read


def collect(ctx):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40, VIDEO_MODE_TEXT80

    width = PROFILES[ctx.platform][3]
    with program(ctx, "2", "MEMSTATE") as c:

        def terminal():
            mode = VIDEO_MODE_TEXT40 if width == 40 else VIDEO_MODE_TEXT80
            rows = lines(c.video_text(page=1, mode=mode))
            verdict = finished(rows, width)
            if verdict:
                return verdict, rows[-1][2:].strip()

        verdict, last = ctx.wait_for(terminal, "MEMSTATE verdict and BASIC prompt", interval=0.2)
        if hashlib.sha256(c.read_mem(MEM_MAIN, 0x6000, 128)).hexdigest() != ENTRY:
            raise ValueError("unexpected MEMSTATE.B entry")
        ro, rw, evidence = decode(ctx.platform, c.read_mem(MEM_MAIN, 0x7000, 706 if width == 40 else 1420))
        if verdict == "PASS" and not (ro and rw and evidence.get("irq_match", True)):
            raise ValueError("guest PASS conflicts with language card or ROM readback")
        ctx.observe("result", verdict, terminal=last, **evidence)
        ctx.observe("lcro", ro, raw=evidence["lc_bytes"])
        ctx.observe("lcrw", rw, raw=evidence["lc_bytes"])


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["memstate", *sys.argv[1:]]))
