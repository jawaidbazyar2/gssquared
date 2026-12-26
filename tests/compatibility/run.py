"""Build one temporary runner package per private disk, without importing media."""
import json
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from framework.model import ROOT, read
from framework.runner import main
from compatibility.floppy.packages import register as register_floppy
from compatibility.host.packages import register as register_host


def package_for(root, spec, collector):
    package = root / spec["id"]
    package.mkdir()
    shutil.copyfile(HERE / collector, package / "run.py")
    (package / "manifest.json").write_text(json.dumps(spec), encoding="utf-8")


def prepare(root, siblings):
    for folder in ("memory", "system", "devices"):
        for path in sorted((HERE / folder).glob("*.json")):
            spec = read(path)
            for item in spec.get("inputs", {}).values():
                source = Path(item["path"])
                item["path"] = str(ROOT / source.relative_to("gssquared")
                                   if source.parts[0] == "gssquared" else siblings / source)
            if "private" not in spec["tags"]:
                spec["tags"].append("private")
            package_for(root, spec, folder + "/" + spec.get("collector", path.stem + ".py"))
    register_host(root, siblings, package_for)
    register_floppy(root, siblings, package_for)
    irq = read(HERE / "irq.json")
    irq["inputs"]["boot"]["path"] = str(siblings / "apple2validation" / "Test_6502IRQ" / "mbtest140.po")
    irq["tags"].append("private")
    package_for(root, irq, "irq.py")
    for name, item in read(HERE / "catalog.json").items():
        floppy = name.startswith("woz-")
        disk = (siblings / "gs2_floppy_test_suite" / "media" / (name[4:] + ".woz")
                if floppy else siblings / item["path"])
        spec = dict(id=name, suite="woz-boots" if floppy else name, version="1",
                    scoring="1", platforms=[2] if floppy else item["platforms"], slot=6 if floppy else item["slot"],
                    tags=["compatibility", "private", "disk" if floppy else "video"],
                    timeout=90, host_sensitive=True, capture_only=True, checks={},
                    inputs={"boot": dict(path=str(disk), sha256=item["sha256"])},
                    completion="Capture 8, 24 and 48 seconds after connection",
                    title=item["title"], milestone=item["milestone"])
        package_for(root, spec, "capture.py")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="gs2-compat-") as tmp:
        prepare(Path(tmp), ROOT.parent)
        raise SystemExit(main(root=Path(tmp)))
