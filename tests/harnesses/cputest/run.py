"""Klaus Dormann's 6502 and 65C02 programs."""
import sys
from pathlib import Path


def collect(ctx):
    for key, cpu, suite in (("functional", "6502", "test6502"),
                            ("extended", "65c02", "test65c02"),
                            ("decimal", "6502", "testdecimal")):
        ctx.terminal(key, "cputest", cpu, suite, "--rom", ctx.inputs[key],
                     passed=r"\+\+\+ Test passed!", failed=r"--- Test failed at PC = 0x[0-9A-F]{4}!")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["cputest", *sys.argv[1:]]))
