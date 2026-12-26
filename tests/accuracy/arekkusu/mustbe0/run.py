"""Check MUSTBE0 reserved bits and floating bus behavior on IIgs."""
import sys
from pathlib import Path

REGISTERS = bytes.fromhex("21 23 29 2B 2D 31 32 34 35 36 3C 41")


def decode(rows, data):
    if len(data) != 48 or not rows[0].startswith("RESERVED BITS"):
        raise ValueError("incomplete MUSTBE0 results")
    results = {}
    for i, reg in enumerate(REGISTERS):
        address = f"C0{reg:02X}"
        row = rows[3+i]
        verdict = row[14:18]
        if not row.startswith(address + ":") or verdict not in ("PASS", "FAIL"):
            raise ValueError(f"missing {address} verdict")
        floating = bool(data[16+i])
        mask = data[32+i]
        passed = not mask and floating == (reg in (0x21, 0x32))
        if passed != (verdict == "PASS"):
            raise ValueError(f"{address} verdict conflicts with result bytes")
        results[address.lower()] = (passed, dict(value=data[i], floating=floating, error_mask=mask))
    return results


def collect(ctx):
    from accuracy.arekkusu.memstate.run import gs_result
    with gs_result(ctx, "A", "MUSTBE0", 40, "4cce6008782c57c0") as (rows, read):
        for key, (passed, evidence) in decode(rows, read(0x300, 48)).items():
            ctx.observe(key, passed, **evidence)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["mustbe0", *sys.argv[1:]]))
