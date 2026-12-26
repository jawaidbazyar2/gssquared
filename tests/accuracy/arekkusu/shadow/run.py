"""Decode the four SHADOW checks exactly as the Applesoft driver does."""
import sys
from pathlib import Path


def decode(rows, block):
    if len(block) != 1316 or "C035" not in rows[0] or "C029" not in rows[11]:
        raise ValueError("incomplete SHADOW matrix")
    expected = bytes([1, 2]) * 120 + bytes(16)
    errors = {
        "matrix": [i for i, b in enumerate(block[:1024]) if b & 128],
        "banks": [i for i, b in enumerate(block[1024:1280]) if b != expected[i]],
        "linear": [i for i, b in enumerate(block[1280:1312]) if b & 128],
        "iolc": [i for i, b in enumerate(block[1312:]) if b != (14, 224, 14, 225)[i]],
    }
    if rows[22][74:78] != ("FAIL" if any(errors.values()) else "PASS"):
        raise ValueError("SHADOW verdict conflicts with result bytes")
    return errors


def collect(ctx):
    from accuracy.arekkusu.memstate.run import gs_result
    with gs_result(ctx, "B", "SHADOW", 80, "4c3d630878a20786") as (rows, read):
        for key, offsets in decode(rows, read(0x7000, 1316)).items():
            ctx.observe(key, not offsets, failed_offsets=offsets)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["shadow", *sys.argv[1:]]))
