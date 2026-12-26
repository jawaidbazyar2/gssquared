"""Exercise debugger file transfers with generated files and a paused CPU."""
import os
import sys
from pathlib import Path


def exercise(ctx, c):
    from gs2debug import MEM_ENSONIQ, MEM_MAIN, MEM_MAIN_RAW, MEM_MEGAII, ProtocolError
    from gs2debug.types import E_BAD_LENGTH, E_INTERNAL

    gs = ctx.platform in (5, 6)
    data = bytes((37 * i + i // 256 + 11) & 255 for i in range(4096))
    payload = ctx.work / "payload.bin"
    payload.write_bytes(data)
    empty = ctx.work / "empty.bin"
    empty.write_bytes(b"")

    def check(name, domain, address, offset=0, limit=0, path=payload, error=None):
        try:
            count = c.load_mem(domain, address, str(path), file_offset=offset, max_length=limit)
        except ProtocolError as exc:
            ctx.observe(name, exc.code == error, code=exc.code, expected_code=error)
            return
        if error is not None:
            ctx.observe(name, False, accepted=count, expected_code=error)
            return
        expected = b"" if path == empty else data[offset:offset + limit if limit else None]
        got = c.read_mem(domain, address, len(expected)) if expected else b""
        ctx.observe(name, count == len(expected) and got == expected,
                    loaded=count, requested=len(expected), matched=got == expected)

    check("whole", MEM_MAIN, 0x2000)
    check("slice", MEM_MAIN, 0x3000, 513, 256)
    check("eof", MEM_MAIN, 0x3200, 4000, 500)
    check("empty", MEM_MAIN, 0x3400, path=empty)
    check("raw", MEM_MAIN_RAW, 0x20000 if gs else 0x4000, 100, 128)
    check("megaii", MEM_MEGAII, 0x4100, limit=64, error=None if gs else E_INTERNAL)
    check("doc", MEM_ENSONIQ, 0x100, limit=64, error=None if gs else E_INTERNAL)
    check("missing", MEM_MAIN, 0x2000, path=ctx.work / "missing.bin", error=E_INTERNAL)
    check("directory", MEM_MAIN, 0x2000, path=ctx.work, error=E_INTERNAL)
    check("offset", MEM_MAIN, 0x2000, offset=len(data) + 1, error=E_BAD_LENGTH)
    check("raw-range", MEM_MAIN_RAW, 0x7FFFFF00, limit=512, error=E_BAD_LENGTH)
    check("main-range", MEM_MAIN, 0xFFFFF0 if gs else 0xFFF0, limit=32, error=E_BAD_LENGTH)


def collect(ctx):
    from gs2debug import STOP_PAUSE

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    with ctx.emulator(rom=ctx.build / "resources/roms" / machine / "main.rom") as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        c.pause()
        if c.wait_stopped(timeout=5).reason != STOP_PAUSE:
            raise ValueError("Expected debugger pause")
        exercise(ctx, c)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-loadmem", *sys.argv[1:]]))
