"""Capture the guest's own floating-bus verdicts before packing each snapshot."""
import os

from accuracy.arekkusu.memstate.run import PROFILES, lines

MODES = ("hgr", "hgr2", "hgr-mix", "hgr2-mix", "gr", "gr2", "gr-mix", "txt", "txt2", "shr", "shr-dp")
PR = 0x0C03
ENTRY = bytes.fromhex("4c630c4cc90e2ccf")
PROBES = ("C058", "C057", "C050", "C04F", "C047", "C030")


def run(ctx):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC

    if os.getenv("GS2_FLOATBUS_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    ctx.data["settings"] = dict(video_driver=os.getenv("SDL_VIDEO_DRIVER", "default"),
                                renderer=os.getenv("SDL_RENDER_DRIVER", "default"))
    machine, identity, _, _ = PROFILES[ctx.platform]
    modes = MODES[:9] if ctx.platform in (1, 3) else MODES
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong FloatBus platform")
        if ctx.platform in (1, 3):
            # STARTUP identifies the machine before FLOATBUS loads at $0C00.
            model = "APPLE ][+" if ctx.platform == 1 else "APPLE //E ENHANCED"

            def startup():
                rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                return any(model in row.upper() for row in rows)

            ctx.wait_for(startup, f"FloatBus {model} startup identification", interval=0.2)
        bp = c.bp_set(kind=BP_KIND_EXEC, address=PR)
        failed = False
        # BASIC lines 40–57 call PR for optional unpack, SNAP, TEST, PACK.
        calls = [(0, 0)]
        for mode in range(1, len(modes)+1):
            if mode <= 4 or mode >= 10:
                calls.append((128, mode))
            calls.extend((op, mode) for op in (0, 64, 1))
        for index, (op, mode) in enumerate(calls):
            while True:
                try:
                    st = c.wait_stopped(timeout=min(100, ctx.remaining()))
                except TimeoutError:
                    rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                    ctx.event("dispatch-timeout", mode=mode, op=op, rows=rows)
                    raise TimeoutError(f"waiting for FloatBus phase {op} mode {mode}: "
                                       + " ".join(row.strip() for row in rows[-4:])) from None
                if st.reason != STOP_BP_EXEC or st.bp_id != bp or st.pc != PR:
                    raise ValueError(f"unexpected FloatBus stop at {st.pc:#x}")
                if index or c.read_mem(MEM_MAIN, 0xC00, len(ENTRY)) == ENTRY:
                    break
                c.continue_()  # boot code may also occupy $0C03
            args = c.read_mem(MEM_MAIN, 0x300, 4)
            ctx.event("dispatch", args=args.hex(), pc=PR)
            if args[1] != mode or (mode and args[0] != op):
                raise ValueError(f"expected phase {op} mode {mode}, got {args.hex()}")
            if not index:
                if c.read_mem(MEM_MAIN, 972, 3).hex().upper() != identity:
                    raise ValueError("wrong FloatBus guest identity")
            elif index == 1:
                # First unpack still holds the return value from sanity.
                code = args[2]
                if code != 255 and code >= len(PROBES):
                    raise ValueError(f"invalid sanity code {code}")
                ctx.observe("sanity", "PASS" if code == 255 else "FAIL", code=code,
                            probe=None if code == 255 else PROBES[code])
            elif op == 1:
                code = args[2]
                failed |= bool(code)
                ctx.observe(modes[mode-1], "FAIL" if code else "PASS",
                            index=code, got=args[3] if code else None)
            if index == len(calls)-1:
                c.bp_clear(bp)
            c.continue_()

        def terminal():
            video = c.video_text(page=1, mode=VIDEO_MODE_TEXT40)
            rows = lines(video)
            if not any(row.startswith("]") for row in rows):
                return False
            ctx.event("text-screen", columns=40, rows=rows, raw=video.chars.hex())
            expected = "INSPECT SNAPSHOT FAILURES VISUALLY" if failed else "ALL SPOTCHECKS PASSED"
            if expected not in "\n".join(rows):
                raise ValueError("FloatBus final message missing or inconsistent")
            return True

        ctx.wait_for(terminal, "FloatBus BASIC prompt", interval=0.2)
