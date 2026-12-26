"""Run the applemouse checks with disposable emulator state."""
import os
import runpy
import sys
import time
from pathlib import Path


def collect(ctx):
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {3: "apple2e_enh", 5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    rom = ctx.build / "resources/roms" / machine / "main.rom"
    if not __debug__:
        raise RuntimeError("Example checks require Python assertions")
    ex = runpy.run_path(str(ctx.inputs["example"]))
    with ctx.emulator(str(ctx.inputs["config"]), rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        from gs2debug import DEVICE_ID_MOUSE, ProtocolError

        # Pin the C++ enum separately from the client constant.
        mouse = 16
        try:
            blob = c.state_get(DEVICE_ID_MOUSE)
        except ProtocolError as exc:
            ctx.observe("client", False, device=DEVICE_ID_MOUSE, code=exc.code)
        else:
            ctx.observe("client", len(blob) == 32 and int.from_bytes(blob[:4], "little") == 1,
                        device=DEVICE_ID_MOUSE)
        time.sleep(4)
        ex["control_reset"](c)
        time.sleep(2)
        ex["wait_for_applesoft"](c)
        state = ex["parse_state_get"](c.state_get(mouse))
        ctx.observe("state", state["slot"] == 4 and state["version"] == 1
                    and state["max_x"] == state["max_y"] == 1023, state=state)
        c.type_text("PR#0\n", delay_s=.1)
        time.sleep(.6)
        c.type_text(ex["BASIC_PROGRAM"], delay_s=.08)
        time.sleep(.5)
        c.type_text("RUN\n", delay_s=.1)
        before = ex["wait_for_xy"](c, timeout_s=12)
        ctx.screenshot("initial")
        c.state_set(mouse, ex["pack_state_set"](dx=80, dy=40))
        after = ex["parse_state_get"](c.state_get(mouse))
        target = (after["x"], after["y"])
        ctx.observe("motion", target != before[:2], initial=before, target=target)
        seen = ex["wait_for_xy"](c, expect_x=target[0], expect_y=target[1], timeout_s=12)
        ctx.observe("applesoft", seen[:2] == target and seen[:2] != before[:2], observed=seen)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-applemouse", *sys.argv[1:]]))
