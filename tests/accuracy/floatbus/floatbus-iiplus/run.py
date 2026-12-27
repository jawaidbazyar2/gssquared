"""Collect FloatBus verdicts."""
import sys
from pathlib import Path


def collect(ctx):
    from accuracy.floatbus.collector import run
    run(ctx)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["floatbus-iiplus", *sys.argv[1:]]))
