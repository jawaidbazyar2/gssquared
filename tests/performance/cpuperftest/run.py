"""Check execution parity and retain throughput as evidence, without a speed threshold."""
import re
import sys
from pathlib import Path


def collect(ctx):
    code, text = ctx.native("cpuperftest", "--rom", ctx.inputs["payload"], "--warmup", "1",
                            "--runs", "3", "--repeat", "10", "--log", ctx.work / "perf.log",
                            "-m", "native regression suite")
    samples = re.findall(r"last test_num (\w+) +cycles (\d+) +identical across runs", text)
    speeds = re.findall(r"^Trace(?:Enabled|Disabled) +\(t=[01]\): +([\d.]+)", text, re.M)
    if code or len(samples) != 2 or len(speeds) != 2:
        raise ValueError(f"incomplete benchmark: {text[-500:]}")
    same = samples[0] == samples[1]
    if ("cycles match" if same else "cycles WARNING: MISMATCH") not in text:
        raise ValueError("missing or inconsistent parity summary")
    ctx.observe("parity", same, samples=samples, mhz=[float(speed) for speed in speeds])


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["cpuperftest", *sys.argv[1:]]))
