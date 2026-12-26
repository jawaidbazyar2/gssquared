"""Score only VIA sequences that contain explicit READ_EXPECT records."""
import re
import sys
from pathlib import Path


def collect(ctx):
    for vector in range(6, 10):
        code, output = ctx.native("w6522", str(vector))
        failures = 0
        for line in output.splitlines():
            if not line.startswith(("MATCH ", "MISMATCH ")):
                continue
            match = re.fullmatch(r"(MATCH|MISMATCH) +cycle=(\d+) reg=(\w\w) "
                                 r"(?:value=|expected=(\w\w) actual=)(\w\w)", line)
            if not match:
                raise ValueError(line)
            verdict, cycle, reg, expected, actual = match.groups()
            key = f"via{vector}.c{cycle}.reg{reg.lower()}"
            reference = ctx.manifest["checks"][key]["expected"]
            mismatch = int(actual, 16) != reference
            if mismatch != (verdict == "MISMATCH") or (expected and int(expected, 16) != reference):
                raise ValueError(f"VIA vector changed: {line}")
            failures += mismatch
            ctx.observe(key, int(actual, 16))
        marker = (f"FAIL: {failures} read expectation mismatch(es)" if failures
                  else "PASS: all read expectations matched")
        if not output.rstrip().endswith(marker) or (code and not failures):
            raise ValueError(f"incomplete VIA vector {vector}")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["mbtest", *sys.argv[1:]]))
