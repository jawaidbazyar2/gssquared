"""Check the IIgs debugger's DOC RAM access and Ensoniq v1 snapshot."""
import os
import struct
import sys
from pathlib import Path


def snapshot(ctx, blob):
    ctx.observe("size", len(blob))
    if len(blob) < 4:
        ctx.unresolved("version", "ERROR", "Truncated Ensoniq version field")
        return
    version, = struct.unpack_from("<I", blob)
    ctx.observe("version", version)
    if version == 1 and len(blob) >= 16:
        ctx.event("ensoniq", oscillators=blob[10], output_rate_hz=struct.unpack_from("<I", blob, 12)[0])


# The documented client ID and the compiled enum can diverge. Probe both
# independently so a client regression cannot hide the device's own layout.
DEVICE_ENUM_ENSONIQ = 21


def check_device(ctx, c):
    from gs2debug import DEVICE_ID_ENSONIQ, ProtocolError

    try:
        blob = c.state_get(DEVICE_ID_ENSONIQ)
    except ProtocolError as exc:
        ctx.observe("client", False, device=DEVICE_ID_ENSONIQ, code=exc.code, message=exc.message)
    else:
        ctx.observe("client", len(blob) == 784 and blob[:4] == b"\x01\x00\x00\x00",
                    device=DEVICE_ID_ENSONIQ, length=len(blob))
    snapshot(ctx, c.state_get(DEVICE_ENUM_ENSONIQ))


def collect(ctx):
    from gs2debug import MEM_ENSONIQ, STOP_PAUSE

    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    machine = {5: "apple2gs", 6: "apple2gs_rom3"}[ctx.platform]
    with ctx.emulator(rom=ctx.build / "resources/roms" / machine / "main.rom") as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("Incorrect platform")
        c.pause()
        if c.wait_stopped(timeout=5).reason != STOP_PAUSE:
            raise ValueError("Expected debugger pause")
        ctx.observe("read", len(c.read_mem(MEM_ENSONIQ, 0, 16)))
        marker = bytes.fromhex("deadbeef")
        c.write_mem(MEM_ENSONIQ, 0x100, marker)
        ctx.observe("marker", c.read_mem(MEM_ENSONIQ, 0x100, len(marker)) == marker)
        check_device(ctx, c)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["debug-ensoniq", *sys.argv[1:]]))
