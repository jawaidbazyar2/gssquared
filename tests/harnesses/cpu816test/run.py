"""Require the terminal verdict from the full SNES instruction ROM."""
import sys
from pathlib import Path


def collect(ctx):
    code, output = ctx.native("cpu816test", "--rom", ctx.inputs["full"])
    verdicts = [line for line in output.splitlines() if line in ("Test passed!", "Test failed!")]
    if len(verdicts) != 1 or (code and verdicts[0] == "Test passed!"):
        raise ValueError(f"missing or contradictory SNES verdict: {output[-400:]}")
    failure = [line for line in output.splitlines() if line.startswith("Test failed at PC:")]
    if failure and verdicts[0] == "Test passed!":
        raise ValueError("contradictory SNES PC and verdict")
    ctx.observe("full", verdicts[0] == "Test passed!", marker=verdicts[0], failure=failure)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["cpu816test", *sys.argv[1:]]))
