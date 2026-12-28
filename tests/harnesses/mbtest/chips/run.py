"""Shared AY and SSI chip tests."""
import sys
from pathlib import Path


def collect(ctx):
    ctx.terminal("chips", "mbchiptest", passed="PASS AY and SSI interfaces", failed=r"FAIL .*")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["mbchiptest", *sys.argv[1:]]))
