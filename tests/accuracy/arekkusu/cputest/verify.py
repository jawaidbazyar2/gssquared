"""Verify the original CPU timing disk against supplied source and listings."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent


def verify(cp2, dasm):
    boot = json.loads((ROOT / "manifest.json").read_text())["inputs"]["boot"]
    disk = ROOT / boot["path"]
    if hashlib.sha256(disk.read_bytes()).hexdigest() != boot["sha256"]:
        raise ValueError("unexpected CpuTest disk")
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        subprocess.run([cp2, "extract", disk, "CPUCYCLES.B"], cwd=work, check=True)
        subprocess.run([cp2, "export", disk, "bas", "STARTUP", "CPUCYCLES"], cwd=work, check=True)
        for filename in ("STARTUP.txt", "CPUCYCLES.txt"):
            if [s.rstrip() for s in (work / filename).read_text().splitlines()] != (
                    ROOT / "src" / filename).read_text().splitlines():
                raise ValueError(f"unexpected {filename} listing")
        src = (ROOT / "src/CPUCYCLES.S").read_text()
        marker = "; sanity tests\n"
        if src.count(marker) != 1:
            raise ValueError("unexpected CPUCYCLES.S source revision")
        (work / "test.S").write_text(src.replace(marker, marker + "\tBIT $03CF\n\tBPL .+18\n"))
        subprocess.run([dasm, "test.S", "-f3", "-obuilt.bin"], cwd=work, check=True)
        if (work / "built.bin").read_bytes() != (work / "CPUCYCLES.B").read_bytes():
            raise ValueError("reassembled CPUCYCLES.B differs from disk")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cp2", default="cp2")
    parser.add_argument("--dasm", default="dasm")
    args = parser.parse_args()
    verify(args.cp2, args.dasm)
