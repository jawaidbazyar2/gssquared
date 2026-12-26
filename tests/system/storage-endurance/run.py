"""Repeated multi-block writes, cold boots and remounts on one scratch volume."""
from hashlib import sha256
import os
from pathlib import Path
import runpy

storage = runpy.run_path(str(Path(__file__).parents[1] / "boot-storage/run.py"))
BLOCKS = (0, 37, 255, 256, 1023, 2047)


def pattern(iteration, block):
    tag = f"GS2 {iteration}:{block} ".encode()
    return tag + bytes((i * 73 + iteration * 11 + block) & 255 for i in range(512 - len(tag)))


def collect(ctx):
    from gs2debug import MEM_MAIN, VIDEO_MODE_TEXT40
    from accuracy.arekkusu.memstate.run import lines

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    expected = bytearray(storage["SIZE"])
    disk = ctx.work / "endurance.hdv"
    disk.write_bytes(expected)
    rom = ctx.build / "resources/roms/apple2e_enh/main.rom"
    with ctx.emulator("-s", f"-ds6d1={ctx.inputs['boot']}", rom=rom) as c:
        if c.get_status().platform_id != 3:
            raise ValueError("wrong profile")

        def menu():
            rows = lines(c.video_text(page=1, mode=VIDEO_MODE_TEXT40))
            return rows[0].startswith("SYSTEM ID:06E000") and "(5) INTC8ROM" in rows[7]

        def transfer(iteration, command):
            if c.mount(7, 0, str(disk)):
                raise RuntimeError("scratch mount failed")
            failed = []
            for block in BLOCKS:
                data = pattern(iteration, block)
                buf = data if command == 2 else bytes(512)
                ok = storage["driver"](ctx, c, command, buf, block)
                if command == 2:
                    expected[block*512:(block+1)*512] = data
                else:
                    ok = ok and c.read_mem(MEM_MAIN, 0x2000, 512) == data
                if not ok:
                    failed.append(block)
            if c.unmount(7, 0):
                raise RuntimeError("scratch eject failed")
            return failed

        ctx.wait_for(menu, "initial boot", interval=.2)
        ctx.screenshot("boot")
        for i in range(1, 5):
            c.pause()
            failed = transfer(i, 2)
            saved = disk.read_bytes()
            ctx.observe(f"write-{i}", not failed and saved == expected, failed_blocks=failed,
                        expected_sha256=sha256(expected).hexdigest(), actual_sha256=sha256(saved).hexdigest())
            c.write_mem(MEM_MAIN, 0x400, bytes([0xa0]) * 1024)
            if menu():
                raise ValueError("stale startup screen")
            c.reset(cold_start=True)
            c.continue_()
            ctx.wait_for(menu, f"cold boot {i}", interval=.2)
            ctx.observe(f"boot-{i}", True)
            ctx.screenshot(f"boot-{i}")
            c.pause()
            failed = transfer(i, 1)
            ctx.observe(f"read-{i}", not failed, failed_blocks=failed)
