"""mmutest native checks."""
import sys
from pathlib import Path


def collect(ctx):
    ctx.terminal("ram", "mmutest", "--verify", passed=r"PASS: 49152 RAM bytes verified",
                 failed=r"Read back value mismatch at address .*")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["mmutest", *sys.argv[1:]]))
