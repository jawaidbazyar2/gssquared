"""fastmemorymaptest native checks."""
import sys
from pathlib import Path


def collect(ctx):
    ctx.registered_checks()


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["fastmemorymaptest", *sys.argv[1:]]))
