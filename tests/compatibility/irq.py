"""Run the 6502IRQ disk using its documented monitor procedure."""
import hashlib
import os

MB = ("MBTEST", 98, "5cc9a0460b2e096850f4af0f0ffb8bc72e9989e734e998822fc953775ed9dde3")
GS = ("GSTEST", 106, "ab57536a7665cdac384101672ea28b12ce533b7d6cb74605ab3477c6ffe170f0")


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug.types import BP_KIND_EXEC, STOP_BP_EXEC
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    name, length, digest = MB if ctx.platform == 3 else GS
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    if os.getenv("GS2_COMPAT_VISIBLE") != "1":
        os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected machine")

        def rows():
            return lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))

        ctx.wait_for(lambda: any(r.startswith("]") for r in rows()), "BASIC prompt")
        ctx.screenshot("boot")
        c.reset(cold_start=False)
        ctx.wait_for(lambda: sum(r.startswith("]") for r in rows()) >= 2, "reset prompt")
        c.paste_text(f"BLOAD {name}\rCALL -151\r")
        ctx.wait_for(lambda: any(r.startswith("*") for r in rows()), "monitor prompt")
        code = c.read_mem(MEM_MAIN, 0x800, length)
        if hashlib.sha256(code).hexdigest() != digest:
            raise ValueError(f"unexpected {name} executable")
        ctx.event("loaded", name=name, sha256=digest)
        # Run uninterrupted through CLI, SEI and all IRQs. Break at the
        # final JMP $FF69, even when a long IRQ sequence scrolls the screen.
        address = 0x800 + code.index(bytes.fromhex("4c69ff"))
        bp = c.bp_set(kind=BP_KIND_EXEC, address=address)
        c.paste_text("800G\r")
        stop = c.wait_stopped(timeout=min(15, ctx.remaining()))
        if stop.reason != STOP_BP_EXEC or stop.bp_id != bp or stop.pc != address:
            raise ValueError("unexpected monitor return")
        count = int.from_bytes(c.read_mem(MEM_MAIN, 0x800+length-2, 2), "little")
        ctx.observe("count", count, screen=rows())
