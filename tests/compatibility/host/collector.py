"""Use the original ProDOS Host FST exercises inside the runner's clean home."""
import os
from pathlib import Path
import sys
import shutil
import subprocess
import traceback
from types import SimpleNamespace

from framework.model import ROOT, digest
from framework.worker import Missing


def prepare_transition(ctx, cp2, disk):
    merlin = Path(os.environ.get("MERLIN32", ROOT.parent / "Merlin32_v1.1/MacOs/Merlin32"))
    if not merlin.is_file():
        raise Missing("Set MERLIN32 to the assembler executable")
    shutil.copyfile(ctx.inputs["source"], ctx.work / "transition.s")
    subprocess.run([merlin, ".", "transition.s"], cwd=ctx.work, check=True)
    if "drivers" in ctx.inputs:
        subprocess.run([cp2, "copy", ctx.inputs["drivers"], "System:Drivers:host.driver",
                        "System:FSTs:host.fst", disk], cwd=ctx.work, check=True)
    for command in [
        ["add", "--overwrite", str(disk) + ":System", "START"],
        ["set-attr", disk, "type=S16,aux=0x0000", "System:Start"],
        ["move", disk, "STARTUP", "OLD.STARTUP"],
    ]:
        subprocess.run([cp2, *command], cwd=ctx.work, check=True)
    ctx.event("launcher", sha256=digest(ctx.work / "START"), assembler=digest(merlin))


def collect(ctx):
    if sys.platform != "darwin":
        raise Missing("ProDOS Host FST fixtures require macOS")
    if not __debug__:
        raise RuntimeError("Host FST harness requires Python assertions")
    from system.p8hosttest import __main__ as host
    from accuracy.arekkusu.memstate.run import PROFILES

    home = ctx.work / "home"
    if Path.home().resolve() != home.resolve():
        raise RuntimeError("refusing to set up a non-isolated home")
    os.environ.update(SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    scenario = ctx.manifest["scenario"]
    cp2 = Path(os.environ.get("CP2", ROOT.parent / "cp2_1.0.5_osx-x64_sc/cp2"))
    args = SimpleNamespace(disk=ctx.inputs["boot"], platform=ctx.platform,
                           kernel=ctx.manifest["kernel"], basic=scenario.startswith("basic-"),
                           writable=ctx.manifest["writable"], conflict=scenario == "conflict",
                           filer=ctx.inputs.get("users"), cp2=cp2, live=scenario[5:] if scenario.startswith("live-") else None,
                           transition=scenario.startswith("transition"))
    if (args.kernel or args.conflict or args.filer or args.transition) and not cp2.is_file():
        raise Missing("Set CP2 to the CiderPress II executable")
    prefs, share, conflict, disk, original = host.prepare_home(home, args)
    if args.transition:
        prepare_transition(ctx, cp2, disk)
    failure = {"basic-quota": "quota", "quota": "quota", "fault": "fault",
               "safety": "safety"}.get(scenario)
    if failure:
        sys.path.insert(0, str(Path(host.__file__).parent))
        if failure in ("fault", "quota"):
            from faults import prepare_io
            prepare_io(home, os.environ, failure, args.basic)
    ctx.data["settings"] = dict(scenario=scenario, kernel=args.kernel, writable=args.writable)
    ctx.event("fixture", harness=digest(Path(host.__file__)), boot=digest(disk))
    rom = ctx.build / "resources/roms" / PROFILES[ctx.platform][0] / "main.rom"
    with ctx.emulator(f"-ds{7 if args.transition else 6}d1={disk}", rom=rom) as c:
        if c.get_status().platform_id != ctx.platform:
            raise ValueError("unexpected machine profile")
        try:
            if args.transition:
                def checkpoint(elapsed, status):
                    ctx.screenshot(f"at-{elapsed}s")
                    ctx.event("transition", seconds=elapsed, status=status.hex(),
                              pc=c.get_regs()[15:18].hex(), screen=c.video_text().as_lines())
                ctx.data["settings"]["boot_accelerator"] = "Insert"
                host.transition(c, share, checkpoint, accelerate=True)
            elif args.live:
                from system.p8hosttest.live import exercise_live
                exercise_live(c, prefs, args.live, host.caller, ctx.platform in (5, 6))
            elif args.filer:
                host.filer(c, share, args.filer, cp2)
            elif args.basic:
                host.basic(c, share, args.writable, quota=failure == "quota", kernel=args.kernel)
            elif ctx.platform in (5, 6):
                host.gs_stock(c, share)
            else:
                host.exercise(c, share, args.writable, failure, conflict, args.kernel)
        except AssertionError as exc:
            frame = traceback.extract_tb(exc.__traceback__)[-1]
            ctx.observe("scenario", False, function=frame.name, line=frame.lineno,
                        assertion=frame.line, detail=str(exc)[:200])
            return
    unchanged = bool(args.filer or args.transition) or disk.read_bytes() == original
    intact = (share / "HELLO.TXT").read_bytes() == b"BAZFAST TEST\r"
    if failure == "safety":
        intact = intact and (share / "TARGET").read_bytes() == b"persisted"
    ctx.observe("scenario", unchanged and intact, fixture_intact=intact,
                read_only_disk_unchanged=None if args.filer or args.transition else unchanged)
