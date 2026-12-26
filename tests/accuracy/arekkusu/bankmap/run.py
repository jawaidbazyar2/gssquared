"""Compare BANKMAP observations with the guest's power-on bank predictions."""
import sys
from pathlib import Path


def decode(rows, block, rom):
    if len(block) != 768 or rows[20][4:9] != f"ROM {rom}" or "KB RAM" not in rows[21]:
        raise ValueError("incomplete BANKMAP summary")
    actual, noise, expected = block[:256], block[256:512], block[512:]
    # BASIC lines 50–54 allow a ROM disk in F0–F7 when F0 starts with $92.
    romdisk = actual[0xf0] == 0x92
    failures = [bank for bank in range(256)
                if not (romdisk and 0xf0 <= bank < 0xf8)
                and (actual[bank] != expected[bank] or (bank == 0xe1 and actual[bank] != 0x5c))]
    if rows[21][4:8] != ("FAIL" if failures else "PASS"):
        raise ValueError("BANKMAP verdict conflicts with result bytes")
    return dict(failed_banks=failures, romdisk=romdisk, noise_max=max(noise),
                observed=actual.hex(), predicted=expected.hex())


def collect(ctx):
    from accuracy.arekkusu.memstate.run import gs_result
    with gs_result(ctx, "C", "BANKMAP", 40, "4cfa60a202a0fe9c") as (rows, read):
        evidence = decode(rows, read(0x2000, 768), {5: 1, 6: 3}[ctx.platform])
        ctx.observe("result", not evidence["failed_banks"], **evidence)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["bankmap", *sys.argv[1:]]))
