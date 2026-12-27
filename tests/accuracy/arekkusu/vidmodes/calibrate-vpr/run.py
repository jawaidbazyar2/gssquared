"""Observe Lancaster vaporlock on the VidModes disk without adjusting phase."""
import sys
from pathlib import Path

# CALIBRATE/VPR.B, showPG2. Execution stops precede the store instructions.
ENTRY = bytes.fromhex("4cd9600878204e61203360a29f20166124ee8d55c020d260e6eec6ee24ee8d54c0")
POINTS = (("frame", 0x6010), ("page2", 0x6012), ("page1", 0x601E))


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines, program
    from accuracy.arekkusu.vidmodes.vidsync.run import SAMPLES, measure
    from accuracy.arekkusu.vidmodes.live import capture_scanner, resume_scanout
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    with program(ctx, "!", "CALIBRATE", vidmodes=True) as c:
        def screen():
            return lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))

        def menu():
            rows = screen()
            return "(1) VPR" in rows[3] and "(4) IRQ" in rows[6]

        ctx.wait_for(menu, "CALIBRATE submenu", interval=0.2)
        c.paste_text("1")
        stops = {addr: c.bp_set(kind=BP_KIND_EXEC, address=addr) for _, addr in POINTS}
        samples = {name: [] for name, _ in POINTS}
        for i in range(SAMPLES):
            for name, addr in POINTS:
                if i or name != "frame":
                    c.continue_()
                st = c.wait_stopped(timeout=min(ctx.remaining(), 40 if not i else 10))
                if st.reason != STOP_BP_EXEC or st.bp_id != stops[addr] or st.pc != addr:
                    raise ValueError(f"unexpected VPR stop at {st.pc:#x}, expected {addr:#x}")
                if not i and name == "frame":
                    if c.read_mem(MEM_MAIN, 0x6000, len(ENTRY)) != ENTRY:
                        raise ValueError("unexpected VPR.B entry")
                    if "C052 VAPORLOCK" not in screen()[23]:
                        raise ValueError("missing VPR calibration ruler")
                samples[name].append(st)
        for name, addr in POINTS:
            ctx.event("vpr", name=name, address=addr, **measure(samples[name]))

        # Pausing at STA PAGE1 leaves PAGE2 selected. Let complete frames
        # scan out before the framework takes the result screenshot.
        capture_scanner(ctx, c, "result")
        resume_scanout(ctx, c, stops.values())


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
    from framework.runner import main
    raise SystemExit(main(["calibrate-vpr", *sys.argv[1:]]))
