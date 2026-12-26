"""Run the breakpoints checks with disposable emulator state."""
import os
import runpy
import struct
import sys
from pathlib import Path


def speaker_read(ctx, c):
    from gs2debug import MEM_MAIN
    from gs2debug.types import (BP_ACCESS_RW, BP_KIND_EXEC, BP_KIND_IO, REG_PC,
                                REG_PB, REG_DB, REG_P, STOP_BP_EXEC, STOP_BP_IO, STOP_PAUSE)
    c.pause()
    if c.wait_stopped(timeout=4).reason != STOP_PAUSE:
        raise ValueError("expected pause for speaker probe")
    # LDA $C030, NOP, BRA to self. If the I/O stop is missed the next
    # execution breakpoint distinguishes a completed read from a timeout.
    code = bytes.fromhex("AD30C0 EA 80FE")
    c.write_mem(MEM_MAIN, 0x800, code)
    if c.read_mem(MEM_MAIN, 0x800, len(code)) != code:
        raise ValueError("speaker probe not loaded")
    mask = REG_PC | REG_P
    if ctx.platform in (5, 6):
        mask |= REG_PB | REG_DB
    c.set_regs(mask, pc=0x800, p=0x34)
    io = c.bp_set(kind=BP_KIND_IO, address=0xc030, access=BP_ACCESS_RW)
    end = c.bp_set(kind=BP_KIND_EXEC, address=0x804)
    c.continue_()
    stop = c.wait_stopped(timeout=4)
    if (stop.reason, stop.bp_id) not in ((STOP_BP_IO, io), (STOP_BP_EXEC, end)):
        raise ValueError("unexpected speaker breakpoint")
    ctx.observe("speaker", stop.reason == STOP_BP_IO and stop.eaddr == 0xc030,
                reason=stop.reason, pc=stop.pc, address=stop.eaddr)
    c.bp_clear_all()


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    if not __debug__:
        raise RuntimeError("Example checks require Python assertions")
    ex = runpy.run_path(str(ctx.inputs["example"]))
    with ctx.emulator(rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        import traceback
        from gs2debug import ProtocolError
        from gs2debug.types import BP_KIND_EXEC, E_BAD_LENGTH

        ctx.wait_for(lambda: struct.unpack_from("<H", c.get_regs(), 16)[0], "CPU reset")
        for name in ("pause_continue", "raster_bp", "exec_bp", "step_into", "reset_keeps_bps"):
            try:
                ex["test_" + name](c)
            except (AssertionError, RuntimeError) as exc:
                frame = traceback.extract_tb(exc.__traceback__)[-1]
                ctx.observe(name, False, line=frame.lineno, assertion=frame.line, details=str(exc))
                c.bp_clear_all()
                c.continue_()
                ex["drain_events"](c)
            else:
                ctx.observe(name, True)
        c.bp_clear_all()
        for i in range(257):
            try:
                c.bp_set(kind=BP_KIND_EXEC, address=0x1000+i, length=1, flags=0)
            except ProtocolError as exc:
                ctx.observe("cap", i == 256 and exc.code == E_BAD_LENGTH, count=i, code=exc.code)
                break
        else:
            ctx.observe("cap", False, count=257)
        c.bp_clear_all()
        c.continue_()
        ex["drain_events"](c)
        speaker_read(ctx, c)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-breakpoints", *sys.argv[1:]]))
