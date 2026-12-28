"""Phasor card."""
import sys
from pathlib import Path


def collect(ctx):
    ctx.terminal("card", "phasortest", passed="PASS Phasor card", failed=r"FAIL .*")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["phasortest", *sys.argv[1:]]))
