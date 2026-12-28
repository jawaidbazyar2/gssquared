"""Mockingboard audio timing."""
import sys
from pathlib import Path


def collect(ctx):
    ctx.terminal("timing", "mbaudiotest", passed="PASS Mockingboard audio timing", failed=r"FAIL .*")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["mbaudiotest", *sys.argv[1:]]))
