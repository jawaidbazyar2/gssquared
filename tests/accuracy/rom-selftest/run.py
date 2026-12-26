"""Select the firmware diagnostic at the warm-reset Apple-key decision."""
import os
import re
import sys
import time
from pathlib import Path

# ROM folder, address of BPL after reading $C062, branch bytes and
# fall-through, bytes to skip (BPL on IIe, BPL and BCC on IIgs).
ENTRY = {
    3: ("apple2e_enh", 0xC2BE, "10034c00c6", 2),
    5: ("apple2gs", 0xFF8545, "100b9009e23020b8a15c4071ff", 4),
    6: ("apple2gs_rom3", 0xFF7F9F, "100b9009e230202e9c5c0064ff", 4),
}


def decode(platform, chars):
    if len(chars) != 960:
        raise ValueError("expected 40 by 24 text screen")
    text = bytes(x & 127 for x in chars).decode("ascii")
    rows = [text[i:i+40].strip(" ") for i in range(0, len(text), 40)]
    good = "System OK" if platform == 3 else "System Good"
    for row in rows:
        if platform != 3 and re.fullmatch(r"System Bad: *[0-9A-F]{8}", row):
            return False, row
        if platform == 3 and re.fullmatch(r"(ROM|RAM|MMU|IOU|ZP)[: ][ -~]+", row):
            return False, row
    if good in rows:
        return True, good


def collect(ctx):
    from gs2debug import REG_PC, VIDEO_MODE_TEXT40
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    machine, address, signature, skip = ENTRY[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    with ctx.emulator("-s", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected machine")
        offset = (address & 65535) - 65536
        if not rom.read_bytes()[offset:].startswith(bytes.fromhex(signature)):
            raise ValueError("unrecognized diagnostic reset path")
        time.sleep(0.8)
        c.pause()
        c.reset(cold_start=False)
        bp = c.bp_set(kind=BP_KIND_EXEC, address=address)
        c.continue_()
        stop = c.wait_stopped(timeout=min(10, ctx.remaining()))
        if stop.reason != STOP_BP_EXEC or stop.bp_id != bp or stop.pc != address:
            raise ValueError("unexpected diagnostic selection stop")
        c.bp_clear(bp)
        ctx.event("select-diagnostic", branch=address, resume=address+skip)
        c.set_regs(REG_PC, pc=(address+skip) & 65535)
        c.continue_()

        def result():
            return decode(ctx.platform, c.video_text(page=1, mode=VIDEO_MODE_TEXT40).chars)

        passed, message = ctx.wait_for(result, "ROM diagnostic verdict", interval=0.15)
        time.sleep(0.05)
        ctx.observe("diagnostic", passed, message=message)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["rom-selftest", *sys.argv[1:]]))
