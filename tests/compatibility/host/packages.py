"""Opt-in macOS ProDOS Host FST scenarios."""
from pathlib import Path
from framework.model import read


def register(root, siblings, package_for):
    media = read(Path(__file__).with_name("media.json"))

    def disk(version):
        return dict(media[version], path=str(siblings / media[version]["path"]))

    def add(scenario, description, profiles=(3,), kernel=None, writable=False):
        name = "p8-" + scenario
        inputs = {"boot": disk(kernel or "2.4.3")}
        if scenario == "filer":
            inputs["users"] = disk("1.1.1")
        if scenario.startswith("transition"):
            inputs = {k: dict(v, path=str((siblings if k == "boot" else Path(__file__).resolve().parents[3]) / v["path"]))
                      for k, v in read(Path(__file__).with_name("transition.json")).items()}
            if scenario == "transition-installed":
                inputs.pop("drivers")
                inputs["boot"] = dict(
                    path=str(siblings / "IIgsDisks/generic-gs-601-drives-2026-02-07/GGSHD1.hdv"),
                    sha256="135a5d0907ec26d0ad99a9fbb377f785136d19187cb3d74161af057aeef60499")
        check = dict(description=description, expected=True,
                     source="tests/system/p8hosttest assertions and fixture postconditions")
        spec = dict(id=name, suite="p8host", version="1", scoring="1",
                    platforms=list(profiles), tags=["private", "system", "hostfst", "macos"],
                    timeout=540 if scenario.startswith("transition") else 300, host_sensitive=True, scenario=scenario, kernel=kernel,
                    writable=writable, inputs=inputs, checks={"scenario": check},
                    completion="Complete " + description + " and verify the disposable fixtures")
        package_for(root, spec, "host/collector.py")

    add("stock", "ProDOS 2.4.3 read-only host access", (3, 5, 6))
    add("writable", "ProDOS 2.4.3 writable MLI operations", writable=True)
    add("conflict", "native HOST volume name conflict and recovery")
    add("filer", "FILER RAM5 round trip", writable=True)
    for scenario in ("safety", "quota", "fault"):
        add(scenario, "MLI " + scenario + " handling", writable=True)
    add("basic-quota", "BASIC quota reporting", kernel="2.4.3", writable=True)
    add("transition", "GS/OS to BASIC.SYSTEM and back", (5, 6), writable=True)
    add("transition-installed", "installed Host FST round trip", (5, 6), writable=True)
    for setting in ("p8", "gsos", "bazfast"):
        add("live-" + setting, "live " + setting + " configuration changes",
            (5, 6) if setting == "gsos" else (3, 5, 6), "2.4.3")
    for kernel in media:
        for mode in ("basic", "mli"):
            for writable in (False, True):
                access = "rw" if writable else "ro"
                profiles = (3, 5, 6) if mode == "basic" and kernel == "2.4.3" else (3,)
                add(f"{mode}-{kernel}-{access}", f"ProDOS {kernel} {mode.upper()} {access}",
                    profiles, kernel, writable)
