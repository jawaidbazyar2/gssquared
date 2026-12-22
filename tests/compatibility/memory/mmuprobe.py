"""Launch the IIgs MMU takeover diagnostic on a disposable GS/OS desktop."""
import os
import time
import zlib


def packet(raw, revision):
    if raw[:5] != b"MMU1\x01" or raw[6] != revision:
        raise ValueError("wrong MMU1 format or ROM revision")
    n = int.from_bytes(raw[8:10], "little")
    if not 68 <= n <= len(raw) or zlib.crc32(raw[:n-4]) != int.from_bytes(raw[n-4:n], "little"):
        raise ValueError("invalid MMU1 packet length or CRC")
    return raw[:n]


def collect(ctx):
    from accuracy.arekkusu.memstate.run import PROFILES, lines
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40, MOUSE_SPACE_EM
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator("-s", f"-ds7d1={ctx.inputs['boot']}", f"-ds5d1={ctx.inputs['probe']}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("wrong machine")
        accepted = False

        def desktop():
            nonlocal accepted
            if not accepted:
                rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
                if "Battery RAM has been changed" in "".join(rows):
                    c.tap_key(40)
                    accepted = True
            # Finder has opened the supplied volume. Identify the application
            # label and icon on the 640-column desktop before clicking.
            def row(y):
                return c.read_mem(MEM_MAIN, 0xe12000 + 160*y + 12, 16).hex()
            return (row(63) == "0003c000f0f0f003f003f0f0f003f00f"
                    and row(46) == "fff0444444444440707770440fffffff")

        c.key_down(73)
        try:
            ctx.wait_for(desktop, "Finder MMUPROBE application", interval=.4)
        finally:
            c.key_up(73)
        time.sleep(1)
        ctx.screenshot("finder")
        c.mouse_move(78, 47, space=MOUSE_SPACE_EM)
        time.sleep(.25)
        for _ in range(2):
            c.mouse_down(78, 47, space=MOUSE_SPACE_EM)
            time.sleep(.07)
            c.mouse_up(78, 47, space=MOUSE_SPACE_EM)
            time.sleep(.08)

        def done():
            # 40-byte trace entry, PB and PC. The release branches to itself
            # at $05:013A after rendering the completed packet.
            return c.get_regs()[15:18] == bytes.fromhex("053a01")

        ctx.wait_for(done, "MMUPROBE render completion", interval=.5)
        if c.read_mem(MEM_MAIN, 0x5013a, 2) != b"\x80\xfe":
            raise ValueError("unexpected MMUPROBE terminal loop")
        raw = packet(c.read_mem(MEM_MAIN, 0x58000, 3264), 1 if ctx.platform == 5 else 3)
        ctx.event("mmu1", flags=raw[5], length=len(raw), packet=raw.hex())
