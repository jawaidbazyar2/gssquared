"""Compare private MMU1 packets against the specialist handoff's emulator captures."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy

HANDOFF = Path(__file__).resolve().parents[4] / "IIGS-MMU-ROM01-specialist-handoff"
PROTOCOL = "cdd3f7b2a46d0f4006d44df33ec768318549d11f37b6d286026ae7635a534f14"


def compare(current, reference):
    if current["rom_revision"] != reference["rom_revision"]:
        raise ValueError("different ROM revisions")
    counts = {}
    for left, right in zip(current["profiles"], reference["profiles"], strict=True):
        if left["section"] != right["section"]:
            raise ValueError("different measurement schedules")
        stats = counts.setdefault(left["section"], {"cases": 0, "different": 0})
        for a, b in zip(left["observations"], right["observations"], strict=True):
            stats["cases"] += 1
            stats["different"] += int(a != b)
    return counts


def report(run, handoff):
    parser = handoff / "program/source/protocol.py"
    if hashlib.sha256(parser.read_bytes()).hexdigest() != PROTOCOL:
        raise ValueError("unrecognized MMU1 decoder")
    decode = runpy.run_path(str(parser))["decode_packet"]
    for case in run["cases"]:
        if case["id"] != "mmuprobe":
            continue
        event, = [e for e in case["events"] if e["action"] == "mmu1"]
        current = decode(bytes.fromhex(event["details"]["packet"]))
        rev = current["rom_revision"]
        if rev != {5: 1, 6: 3}[case["platform"]]:
            raise ValueError("wrong ROM revision")
        reference = decode((handoff / f"reference/rom{rev}/measurement.bin").read_bytes())
        info = {key: current[key] for key in ("rom_revision", "flags", "scheduled_cases", "measured_cases",
                                               "skipped_shadow_cases", "anomalies", "crc32")}
        if not current["flags"] and not reference["flags"]:
            info["emulator_comparison"] = compare(current, reference)
        yield info


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path, nargs="+")
    parser.add_argument("--handoff", type=Path, default=HANDOFF)
    args = parser.parse_args()
    print(json.dumps([row for p in args.run for row in report(json.loads(p.read_text()), args.handoff)], indent=2))
