"""Score the native mismatch total for each CPU and retain only failing lines."""
import re
import sys
from pathlib import Path


def collect(ctx):
    for cpu in ("6502", "65c02", "65816"):
        command = ("cycletest816",) if cpu == "65816" else ("cycletest", cpu)
        code, text = ctx.native(*command)
        lines = text.splitlines()
        summary = re.fullmatch(r"Failed tests: (\d+)", lines.pop()) if lines else None
        if not summary or any(not re.search(r" FAILED \[\d+, should be \d+\]$", line)
                              for line in lines):
            raise ValueError(f"{cpu} missing or malformed cycle test output")
        failures = int(summary[1])
        if failures != len(lines) or code != int(failures > 0):
            raise ValueError(f"{cpu} cycle summary disagrees with mismatches or exit status")
        ctx.observe(cpu, failures, mismatches=lines)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["cycletest", *sys.argv[1:]]))
