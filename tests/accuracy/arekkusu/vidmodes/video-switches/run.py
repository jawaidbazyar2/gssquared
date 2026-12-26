"""Capture video-switches on the original VidModes disk."""
import sys
from pathlib import Path


def collect(ctx):
    from accuracy.arekkusu.capture import capture
    capture(ctx, vidmodes=True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
    from framework.runner import main
    raise SystemExit(main(["video-switches", *sys.argv[1:]]))
