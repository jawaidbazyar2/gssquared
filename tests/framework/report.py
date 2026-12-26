"""Generate the manual's managed section and a static site from one public snapshot."""
import json
import re
import tempfile
import uuid
from datetime import datetime
from pathlib import Path

from . import dashboard
from .model import ROOT, TESTS, archived_manifest, discover, read

START = "<!-- gs2-scoreboard:start -->"
END = "<!-- gs2-scoreboard:end -->"


def public_case(case, manifest):
    """Only emit catalog text and typed measurements. Never forward diagnostics."""
    if (case["suite"], case["version"], case["scoring"]) != (
            manifest["suite"], manifest["version"], manifest["scoring"]):
        raise ValueError(f"review revised package {case['id']} before publication")
    if case["platform"] not in manifest.get("platforms", [None]):
        raise ValueError("unknown machine profile")
    specs = {case["id"] + "." + k: v for k, v in manifest["checks"].items()}
    if set(specs) != {c["id"] for c in case["checks"]}:
        raise ValueError(f"check set changed for {case['id']}")
    for check in case["checks"]:
        spec = specs[check["id"]]
        if any(check.get(k) != spec.get(k) for k in ("expected", "range", "units")):
            raise ValueError(f"expectation changed for {check['id']}")
        value = check.get("actual")
        if type(value) not in (bool, int, float, type(None)) and value not in ("PASS", "FAIL"):
            raise ValueError(f"unreviewed measurement type for {check['id']}")
        clean = dict(spec, id=check["id"], verdict=check["verdict"])
        if value is not None:
            clean["actual"] = value
        check.clear()
        check.update(clean)
    case.pop("error", None)
    case.pop("seconds", None)


def public_snapshot(runs, folder, plan, packages):
    selected = str(uuid.UUID(plan["run"]))
    approved = plan.get("screenshots", {})
    shots = {}
    # Restrict the history engine itself to the selected records. Comparisons,
    # retry distributions and baseline names must not expose private attempts.
    with tempfile.TemporaryDirectory() as tmp:
        subset = Path(tmp) / "runs"
        subset.mkdir()
        for key in dict.fromkeys([selected, *plan["history"]]):
            path = runs / (str(uuid.UUID(key)) + ".json")
            record = read(path)
            if record["id"] != key or record.get("source_run") or not record["cases"]:
                raise ValueError("select original attempts for the public scoreboard")
            if record["utc"]:
                record["utc"] = datetime.fromisoformat(record["utc"].replace("Z", "+00:00")).isoformat()
            env = record["environment"]
            if env.get("revision") and not re.fullmatch("[0-9a-f]{7,64}", env["revision"]):
                raise ValueError("invalid build revision")
            for case in record["cases"]:
                _, manifest = archived_manifest(*packages[case["id"]], case)
                public_case(case, manifest)
                for shot in case.pop("screenshots", []):
                    label = f"{case['id']}/{case['platform']}/{shot['name']}"
                    if key == selected and label in approved:
                        if shot["sha256"] != approved[label] or not re.fullmatch("[a-f0-9]{64}", shot["sha256"]):
                            raise ValueError(f"changed public screenshot {label}")
                        item = dashboard.evidence(runs.parent, folder, shot)
                        if "error" in item:
                            raise ValueError(f"cannot verify public screenshot {label}")
                        shots[label] = item
            (subset / path.name).write_text(json.dumps(record), encoding="utf-8")
        if shots.keys() != approved.keys():
            raise ValueError("reviewed screenshot missing from the selected run")
        data = dashboard.snapshot(subset, folder, selected)
    for row in data["cases"]:
        if row["run"] == selected:
            prefix = f"{row['id']}/{row['platform']}/"
            row["screenshots"] = [s for k, s in shots.items() if k.startswith(prefix)]
    data.update(scope="public", latest=data["selection"], label="Development build")
    return data


def percent(rate):
    return f"{rate:.1%}" if rate is not None else "Unscored"


def cell(value):
    if isinstance(value, str) and re.fullmatch(r"[0-9a-fA-F]{64}", value):
        return value[:12] + "…"
    return str(value).replace("|", "\\|").replace("\n", " ")


def markdown(data):
    rows = [data["cases"][i] for i in data["selection"]]
    first, total = rows[0], data["summary"]
    revision = (first["revision"] or "unknown")[:12]
    state = {True: "modified", False: "clean", None: "unknown"}[first["dirty"]]
    date = first["historical"] or first["utc"][:10] + " UTC"
    evaluated = total["passed"] + total["failed"]
    deltas = [r["comparisons"]["previous"] for r in rows]
    compared = sum(d["status"] == "compared" for d in deltas)
    def count(key):
        return sum(len(d.get(key, [])) for d in deltas)
    lines = [
        START, "## Automated test results", "",
        f"{data['label']} · {date} · revision `{revision}` · working tree {state}",
        "", f"**{percent(total['success_rate'])} test success rate** · {total['passed']} of {evaluated} evaluated checks passed · "
        f"{total['failed']} failed · {total['unresolved']} unresolved · {percent(total['coverage'])} execution coverage", "",
        "These results describe the tests we have. They do not measure overall Apple II hardware accuracy.", "",
        f"Compared {compared} of {len(rows)} test profiles with previous equivalent attempts in the published history. "
        f"Found {count('regressions')} regressions, {count('fixes')} improvements and {count('lost_coverage')} lost observations.",
        "", "| Test | Profile | Version | Passed / planned | Failed | Unresolved |",
        "| --- | --- | --- | ---: | ---: | ---: |"]
    if not total["complete"]:
        lines.insert(3, "**Incomplete run.**\n")
    for r in rows:
        if r.get("capture_only"):
            continue
        s = r["summary"]
        lines.append(f"| {cell(r['title'])} | {cell(r['machine'])} | {cell(r['version'])} | "
                     f"{s['passed']} / {s['planned']} | {s['failed']} | {s['unresolved']} |")
    if total.get("captures"):
        lines.extend(["", f"Informational screens captured {total['captured']} of {total['captures']} "
                      "(excluded from success rates)."])
    lines.extend(["", "### Outstanding failures", ""])
    failures = [(r, c) for r in rows for c in r["checks"] if c["verdict"] == "FAIL"]
    if failures:
        lines.extend(["| Profile | Check | Description | Expected | Observed |",
                      "| --- | --- | --- | ---: | ---: |"])
        for r, c in failures:
            bounds = c.get("range")
            expect = (bounds[0] if bounds[0] == bounds[1] else f"{bounds[0]}–{bounds[1]}") if bounds else c["expected"]
            lines.append(f"| {cell(r['machine'])} | `{c['id']}` | {cell(c['description'])} | "
                         f"{cell(expect)} | {cell(c.get('actual'))} |")
    else:
        lines.append("No observed failures.")
    lines.extend(["", "### Recorded history", "",
                  "Pass counts by test and profile, oldest first. Earlier attempts can differ in configuration.", ""])
    for r in rows:
        attempts = [a for a in data["cases"] if (a["id"], a["platform"]) == (r["id"], r["platform"])]
        if len(attempts) > 1:
            scores = [f"{a['summary']['passed']}/{a['summary']['planned']}" for a in attempts]
            if len(set(scores)) > 1:
                series = " → ".join(scores)
                lines.append(f"- {r['title']} ({r['machine']}) · {series}")
    lines.extend(["", f"Run ID `{data['run']}`. See the [runner guide](../tests/README.md) for prerequisites.",
                  "Run the automated suite from the checkout root with `python3 tests/run.py --all --failures-only`.",
                  "A modified checkout may differ from the recorded build.", "",
                  "## Historical notes and manual tests", "",
                  "The original observations below may describe older builds and are excluded from the automated totals.",
                  END])
    return "\n".join(lines)


def replace_section(text, section):
    if START not in text and END not in text:
        title, sep, rest = text.partition("\n")
        if not sep or not title.startswith("# "):
            raise ValueError("missing test document title")
        return title + "\n\n" + section + "\n" + rest
    if text.count(START) != 1 or text.count(END) != 1 or text.index(END) < text.index(START):
        raise ValueError("invalid managed section markers in Tests.md")
    return text[:text.index(START)] + section + text[text.index(END) + len(END):]


def generate(runs, build, document, plan):
    output = build / "public-scoreboard"
    build.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        stage = Path(tmp) / "site"
        (stage / "images").mkdir(parents=True)
        data = public_snapshot(runs, stage, plan, discover(TESTS))
        dashboard.write_site(stage, data)
        original = document.read_bytes().decode("utf-8")
        updated = replace_section(original, markdown(data))
        if output.exists():
            allowed = {"index.html", "snapshot.json", "data.js", "dashboard.css", "dashboard.js", "visual.js", "frames.js"}
            for file in output.rglob("*"):
                relative = file.relative_to(output).as_posix()
                if file.is_symlink() or not (relative in allowed or relative == "images"
                                             or re.fullmatch(r"images/[0-9a-f]{64}\.png", relative)):
                    raise ValueError(f"unmanaged file in public export: {relative}")
            if output.is_symlink() or read(output / "snapshot.json").get("scope") != "public":
                raise ValueError("unexpected public scoreboard output directory")
            output.replace(Path(tmp) / "previous")
        try:
            stage.replace(output)
        except OSError:
            previous = Path(tmp) / "previous"
            if previous.exists():
                previous.replace(output)
            raise
        if updated != original:
            document.write_bytes(updated.encode("utf-8"))
    return data


def run(args, runs):
    plan = read(dashboard.ASSETS / "publication.json")
    if args.run and str(args.run) != plan["run"]:
        plan = dict(run=str(args.run), history=[], screenshots={})
    data = generate(runs, args.build.resolve(), ROOT / "Docs/Tests.md", plan)
    if args.json:
        print(json.dumps(data, allow_nan=False))
    else:
        print("Generated Docs/Tests.md and", args.build.resolve() / "public-scoreboard/index.html")
        print("Selected run", data["run"], "·", percent(data["summary"]["success_rate"]), "test success rate")
    return 0
