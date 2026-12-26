"""Collect the SWITCHES table from Arekkusu's MemState disk."""
import sys
from pathlib import Path


def collect(ctx):
    from accuracy.arekkusu.capture import capture
    capture(ctx)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from framework.runner import main
    raise SystemExit(main(["switches", *sys.argv[1:]]))
