"""Optional source verification using CiderPress II and DASM. No emulator needed."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
PROGRAMS = ("SWITCHES", "VIDMODES", "VIDSYNC", "FLASHHZ", "LANGSEL", "BEAMPOS", "IRQTEST")


def irq_disk_source(source):
    """Reconstruct the release file in memory, preserving the distributed source."""
    changes = [
        ("BMI fail3\t; fail 9@XX", "BMI fail2\t; fail 9@XX"),
        ("\tJSR waitMG2\t; wait for VBL status bit & IRQ",
         "\tLDA #$01\n\tJSR waitMG2\t; wait for VBL status bit & IRQ"),
    ]
    for old, new in changes:
        if source.count(old) != 1:
            raise ValueError("unrecognized IRQTEST.S revision")
        source = source.replace(old, new)
    return source


def verify(cp2, dasm):
    boot = json.loads((ROOT / "beampos/manifest.json").read_text())["inputs"]["boot"]
    disk = (ROOT / "beampos" / boot["path"]).resolve()
    if hashlib.sha256(disk.read_bytes()).hexdigest() != boot["sha256"]:
        raise ValueError("unexpected VidModes disk")
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        subprocess.run([cp2, "extract", disk, *(name + ".B" for name in PROGRAMS)],
                       cwd=work, check=True)
        listings = sorted(f.relative_to(ROOT / "src") for f in (ROOT / "src").rglob("*.txt"))
        guest_paths = [":".join(path.with_suffix("").parts) for path in listings]
        subprocess.run([cp2, "export", disk, "bas", *guest_paths], cwd=work, check=True)
        for listing in listings:
            exported = [s.rstrip() for s in (work / listing).read_text().splitlines()]
            if exported != (ROOT / "src" / listing).read_text().splitlines():
                raise ValueError(f"{listing} differs from the disk listing")
        for name in PROGRAMS:
            source = ROOT / "src" / (name + ".S")
            if name == "IRQTEST":
                rebuilt = work / source.name
                rebuilt.write_text(irq_disk_source(source.read_text()))
                source = rebuilt
            subprocess.run([dasm, source, "-f3", "-orebuilt.bin"], cwd=work, check=True)
            original = (work / (name + ".B")).read_bytes()
            if original != (work / "rebuilt.bin").read_bytes():
                raise ValueError(f"{name}.B differs from the disk binary")
            note = " (reconstructed source)" if name == "IRQTEST" else ""
            print(f"{name}.B matched all {len(original)} bytes{note}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cp2", default="cp2")
    parser.add_argument("--dasm", default="dasm")
    args = parser.parse_args()
    def tool(value):
        path = Path(value).expanduser()
        return path.resolve() if path.is_file() else value

    verify(tool(args.cp2), tool(args.dasm))
