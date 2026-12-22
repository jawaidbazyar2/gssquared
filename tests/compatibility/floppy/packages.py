"""Build opt-in packages using pinned media identities, even without the lab."""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
PAYLOAD = "8be748815e707b8b4af584ec806e4596a4ec09e1b1c76086d1e66afb3c65836c"


def check(description, expected):
    return dict(description=description, expected=expected, source="Docs/FloppyTests.md acceptance checks")


def register(root, siblings, package_for):
    media = json.loads((HERE / "media.json").read_text())
    for name, spec in json.loads((HERE.parent / "catalog.json").read_text()).items():
        if name.startswith("woz-"):
            key = name[4:]
            media[key] = dict(title=spec["title"], expected=spec["milestone"],
                              file=f"media/{key}.woz", sha256=spec["sha256"])

    def disk(key):
        return dict(path=str(siblings / "gs2_floppy_test_suite" / media[key]["file"]),
                    sha256=media[key]["sha256"], writable=False)

    def add(name, suite, scenario, key, platform, checks, completion, first=None):
        inputs = {"boot": disk(first or key)}
        if first:
            inputs["second"] = disk(key)
        spec = dict(id=name, suite="floppy-" + suite, version="1", scoring="1",
                    platforms=[platform], slot=5 if platform == 5 and scenario == "boot" else 6,
                    tags=["compatibility", "private", "disk", "floppy"],
                    timeout=240 if scenario == "wings" or platform == 5 else 150, host_sensitive=True, scenario=scenario, inputs=inputs,
                    capture_only=not checks, checks=checks, completion=completion,
                    title=media[key]["title"], milestone=media[key]["expected"])
        package_for(root, spec, "floppy/collector.py")

    add("flux-prodos", "protection", "flux", "45", 2,
        dict(branch=check("ProDOS loader success branch", "$08FC"),
             payload=check("SHA-256 of extracted 15,360-byte PRODOS at $2000", PAYLOAD),
             menu=check("ProDOS User’s Disk menu", "PRODOS USER'S DISK")),
        "Observe loader branch, payload and menu")
    add("beach-head-ii", "protection", "beach", "beach", 3,
        dict(branch=check("Beach-Head II track 18 success branch", "$4635")),
        "Observe track 18 branch and capture the later display")
    for first, second in (("06", "05"), ("29", "28")):
        add("boot13-" + second, "swaps", "boot13", second, 2,
            dict(prompt=check("DOS 3.2 banner and prompt", "DOS 3.2")),
            "Run BOOT13, swap media and reach the DOS 3.2 prompt", first)
    add("border-zone", "swaps", "border", "24", 2,
        dict(chapter=check("Chapter 1 location", "Your Compartment")),
        "Swap at Side 2 request and enter chapter 1", "23")
    for first, second in (("20", "21"), ("43", "44")):
        add("wings-" + second, "swaps", "wings", second, 2, {},
            "Press Space, swap sides, press Return and capture rank selection for review", first)
    for key in ("f15", "f15woz", "galactic", "rescue", "alienmind", "tomahawk"):
        gs = key in ("alienmind", "tomahawk")
        add("floppy-" + key, "formats", "boot", key, 5 if gs else 3, {},
            "Capture 90 seconds and at least 270M guest cycles" if gs else "Capture 48 seconds for review")

    for key in ("lock", "demo", "p243", "pascal", "bankmap", "artwhere", "p19", "lemon",
                "lode", "f15", "galactic", "rescue"):
        add("bench-" + key, "bench", "bench", key, 3, {},
            "Sample Disk II motor and head through 24 million guest CPU cycles")
    for key in ("bankmap", "45", "29", "beach"):
        add("iwm-" + key, "iwm", "iwm", key, 5, {},
            "Capture IIgs S6D1 boot at 15 and 37 seconds")
