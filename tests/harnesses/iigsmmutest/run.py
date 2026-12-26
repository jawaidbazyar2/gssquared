"""Measure the IIgs MMU cases with each supported ROM."""
import re
import shutil
import sys
from pathlib import Path


def collect(ctx):
    for name, directory, flags in (("rom01", "apple2gs", "-l"), ("rom03", "apple2gs_rom3", "-l3")):
        target = ctx.work / "assets/roms" / directory / "main.rom"
        target.parent.mkdir(parents=True)
        shutil.copyfile(ctx.inputs[name], target)
        code, text = ctx.native("iigsmmutest", flags)
        values = {}
        for verdict, number, label in re.findall(r"^  (PASS|FAIL): (\d+|motor) - (.+)$", text, re.M):
            key = f"{name}.{number}"
            if key in values or ctx.manifest["checks"][key]["description"] != label:
                raise ValueError(f"duplicate or changed MMU vector: {key}")
            values[key] = verdict == "PASS"
        errors = sum(not ok for ok in values.values())
        summary = re.findall(r"^===== (ALL PASS|FAILURES): (\d+) tests run, (\d+) failed, "
                             r"(\d+) assertion failures =====$", text, re.M)
        if (len(summary) != 1 or int(summary[0][1]) != len(values) or int(summary[0][2]) != errors
                or (summary[0][0] == "ALL PASS") != (errors == 0)
                or (int(summary[0][3]) > 0) != bool(errors) or (code and not errors)):
            raise ValueError(f"{name} MMU summary disagrees with test output: {text[-400:]}")
        if errors:
            ctx.event("assertions", rom=name, failures=[s for s in text.splitlines() if "failed:" in s][:20])
        ctx.observe_many(values)

    for flag in ("shadow", "aux"):
        code, text = ctx.native("iigsmmutest", "--" + flag)
        if code and ("mismatch" in text or "region map changed" in text):
            ctx.observe(flag, False, detail=text[-500:])
        elif code or "compare passed" not in text:
            raise ValueError(f"{flag} predicate comparison incomplete: {text[-400:]}")
        else:
            ctx.observe(flag, True)


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from framework.runner import main
    raise SystemExit(main(["iigsmmutest", *sys.argv[1:]]))
