"""Capture vidmodes on the original VidModes disk."""
import sys
from pathlib import Path


def collect(ctx):
    from accuracy.arekkusu.vidmodes.visual import capture
    capture(ctx)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
    from framework.runner import main
    raise SystemExit(main(["vidmodes", *sys.argv[1:]]))
