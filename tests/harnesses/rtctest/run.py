"""rtctest native checks."""
import sys
from pathlib import Path


def collect(ctx):
    import re
    code, text = ctx.native("rtctest")
    readings = re.findall(r"^b4D: ([0-9A-F]{2})$", text, re.M)
    if code or len(readings) != 1:
        raise ValueError("missing BRAM result")
    ctx.observe("bram", int(readings[0], 16))


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["rtctest", *sys.argv[1:]]))
