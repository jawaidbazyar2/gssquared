"""Exercise VIDSYNC's own controls and measure successive display loops."""
import os
import sys
from pathlib import Path

# Menu indices and transitions in VIDSYNC BASIC lines 11–19 and 50–65.
MODES = ("HGR", "GR", "RES", "MIX", "PAG", "AN2", "ALT", "80", "80P",
         "80S", "AN3", "DGR", "B/W", "SHR", "TXT", "BRD", "STA", "LNG")
METHODS = ("VAPOR", "VBL", "VBLIRQ", "SCBIRQ", "POS")
FRAME = 0x6022
SAMPLES = 9


def plan(platform):
    """Yield the next key, target state and whether to retain a measurement."""
    gs = platform in (5, 6)
    modes = [i for i in range(18 if gs else 12) if i != 5]  # AN2 is J-Plus only.
    methods = (4, 1, 2, 3) if gs else (0, 1)
    if platform == 1:
        # BASIC lines 52 and 54 skip AN2 and all later modes on a II Plus.
        modes = range(5)
        methods = (0,)
    key = ""
    for hz in ((60, 50) if gs else (60,)):
        for method in methods:
            yield key, (hz, method, 0, 0), True
            # Right and left arrows move the phase by one cycle.
            for arrow, phase in (("\x15", 1), ("\x08", 0), ("\x08", -1), ("\x15", 0)):
                yield arrow, (hz, method, 0, phase), phase != 0
            for mode in modes[1:]:
                yield "M", (hz, method, mode, 0), True
            yield "M", (hz, method, 0, 0), platform == 1
            if platform == 1:
                return  # M already restored HGR. There is no sync selector.
            key = "V"
        if hz == 60 and gs:
            yield "V", (60, 4, 0, 0), False
            key = "H"
    # The framework captures "result" automatically at the original setting.
    if gs:
        yield "V", (50, 4, 0, 0), False
    yield "H" if gs else "V", (60, methods[0], 0, 0), True


def label(state):
    hz, method, mode, phase = state
    return f"{hz}hz-{METHODS[method]}-{MODES[mode]}-phase{phase}".lower().replace("/", "")


def selected(state, args, rows):
    hz, method, mode, phase = state
    return (args == bytes((mode, method))
            and rows[20][7:13].strip() == METHODS[method]
            and rows[20][14:24].split() == ["PHASE", str(phase)]
            and rows[21][7:12].strip() == f"{hz} HZ"
            and rows[23][7:10].strip() == MODES[mode])


def measure(samples):
    ticks = [s.c14m for s in samples]
    if any(None in (s.h, s.v, s.c14m) for s in samples):
        raise ValueError("missing VIDSYNC raster timing")
    intervals = [b-a for a, b in zip(ticks, ticks[1:])]
    if min(intervals) <= 0:
        raise ValueError("non-increasing VIDSYNC clock")
    return dict(h=[s.h for s in samples], v=[s.v for s in samples], c14m=ticks,
                intervals=intervals, spread=max(intervals)-min(intervals),
                positions=len({(s.h, s.v) for s in samples}))


def collect(ctx):
    from accuracy.arekkusu.memstate.run import lines, program
    from accuracy.arekkusu.vidmodes.live import capture_scanner, resume_scanout
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    if os.getenv("GS2_VIDSYNC_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    ctx.data["settings"] = dict(sweep=1, samples=SAMPLES,
                                renderer=os.getenv("SDL_RENDER_DRIVER", "default"),
                                video_driver=os.getenv("SDL_VIDEO_DRIVER", "default"))
    if ctx.platform == 1:
        ctx.data["settings"]["sweep"] = 2
    steps = list(plan(ctx.platform))
    with program(ctx, "3", "VIDSYNC", vidmodes=True) as c:
        bp = c.bp_set(kind=BP_KIND_EXEC, address=FRAME)
        for index, (key, state, retain) in enumerate(steps):
            name = label(state)
            if key:
                c.paste_text(key)
            samples = []
            for attempt in range(12):
                if index or attempt:
                    c.continue_()
                st = c.wait_stopped(timeout=min(ctx.remaining(), 45 if not index else 10))
                if st.reason != STOP_BP_EXEC or st.bp_id != bp or st.pc != FRAME:
                    raise ValueError(f"unexpected stop at {st.pc:#x} during {name}")
                if not samples:
                    if not index and c.read_mem(MEM_MAIN, 0x6000, 8).hex() != "4c646008203c6220":
                        raise ValueError("unexpected VIDSYNC.B entry")
                    args = c.read_mem(MEM_MAIN, 0x300, 2)
                    rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                    if not selected(state, args, rows):
                        continue
                samples.append(st)
                if not retain or len(samples) == SAMPLES:
                    break
            if not samples or (retain and len(samples) < SAMPLES):
                raise ValueError(f"could not select {name}, args={args.hex()}, display={rows[20:]}")
            if retain:
                hz, method, mode, phase = state
                if index == len(steps)-1:
                    name = "result"
                if ctx.platform == 1:
                    ctx.screenshot("paused-" + name)
                    capture_scanner(ctx, c, name)
                    resume_scanout(ctx, c, [bp])
                if name != "result":
                    ctx.screenshot(name)
                    if ctx.platform == 1:
                        # Stop again before sending the next key.
                        bp = c.bp_set(kind=BP_KIND_EXEC, address=FRAME)
                        st = c.wait_stopped(timeout=min(ctx.remaining(), 10))
                        if st.reason != STOP_BP_EXEC or st.bp_id != bp or st.pc != FRAME:
                            raise ValueError(f"unexpected stop after live capture of {name}")
                ctx.event("vidsync", name=name, hz=hz, method=METHODS[method],
                          mode=MODES[mode], phase=phase, address=FRAME, **measure(samples))


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
    from framework.runner import main
    raise SystemExit(main(["vidsync", *sys.argv[1:]]))
