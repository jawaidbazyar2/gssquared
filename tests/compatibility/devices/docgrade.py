"""Boot an unmodified private DOCGRADE disk and record its own verdict."""
import base64
import hashlib
import os
import re
import zlib


def verdict(screen, report):
    groups = [(int(n), int(total)) for n, total in re.findall(r"(\d+)/(\d+) PASSED", screen)]
    if [total for _, total in groups] != [11, 2, 6, 15, 12, 12, 1] or any(n > t for n, t in groups):
        raise ValueError("Incomplete DOCGRADE group scores")
    passed = sum(n for n, _ in groups)
    total = re.search(r"TEST FAILURES\s*=\s*(\d+)", screen)
    if not total or passed + int(total[1]) != 59:
        raise ValueError("Inconsistent DOCGRADE failure count")

    if report == b"ALL PASSED\r":
        failed = []
    else:
        lines = report.decode("ascii").splitlines()
        if len(lines) < 2 or lines[0] != "TESTS FAILED:":
            raise ValueError("Missing DOCGRADE text verdict")
        failed = [line.partition(" ")[0] for line in lines[1:]]
        if any(not re.fullmatch(r"[GXSMDIR]\d+", name) for name in failed):
            raise ValueError("Malformed DOCGRADE failure list")
    if len(failed) != len(set(failed)) or len(failed) + passed != 59:
        raise ValueError("DOCGRADE screen and text verdict disagree")
    return passed, failed


def collect(ctx):
    from gs2debug import MEM_MAIN, STOP_PAUSE
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    if os.getenv("GS2_COMPAT_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator(f"-ds7d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Unexpected IIgs platform")
        # The image digest pins these addresses. Install the stop only after
        # ProDOS has loaded the guest, in case firmware executes there first.
        ctx.wait_for(lambda: c.read_mem(MEM_MAIN, 0x541e, 4) == bytes.fromhex("78d82c82"),
                     "DOCGRADE entry point", interval=0.2)
        c.pause()
        if c.wait_stopped(timeout=5).reason != STOP_PAUSE:
            raise ValueError("Unexpected stop before DOCGRADE")
        bp = c.bp_set(kind=BP_KIND_EXEC, address=0x548b)
        c.continue_()
        stop = c.wait_stopped(timeout=ctx.remaining())
        if stop.reason != STOP_BP_EXEC or stop.bp_id != bp or stop.pc != 0x548b:
            raise ValueError("DOCGRADE did not reach the post-save loop")
        c.bp_clear(bp)

        # Read the actual ProDOS WRITE buffers. The runner discards the
        # mounted copy after QUIT. These are data files, never the program.
        size = int.from_bytes(c.read_mem(MEM_MAIN, 0x1efe, 2), "little")
        if not 0 < size <= 0x16fe:
            raise ValueError("Invalid DOCGRADE text length")
        report = c.read_mem(MEM_MAIN, 0x0800, size)
        passed, failed = verdict("\n".join(c.video_text().as_lines()), report)
        readings = b"".join(c.read_mem(MEM_MAIN, addr, min(4096, 0xb7d0 - addr))
                            for addr in range(0x7000, 0xb7d0, 4096))
        if len(readings) != 18384 or readings[0x800:0x804] != b"GX\x01\x01":
            raise ValueError("Invalid DOCGRADE readings")
        ctx.event("docgrade", passed=passed, failed=failed, text=report.decode("ascii"),
                  sha256=hashlib.sha256(readings).hexdigest(),
                  bin_zlib_base64=base64.b64encode(zlib.compress(readings)).decode("ascii"))
        if not ctx.manifest.get("capture_only"):
            ctx.observe("passed", passed, failed=failed)
