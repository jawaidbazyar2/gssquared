"""Build a portable local snapshot and file:// viewer from the results archive."""
import base64
import json
import shutil
import sqlite3
import tempfile
import time
from contextlib import closing
from datetime import datetime, timezone
from pathlib import Path

from . import history
from .model import TESTS, digest, read, summarize

ASSETS = TESTS / "dashboard"


def metrics(cases):
    result = summarize(cases)
    result["success_rate"] = result.pop("accuracy")
    # The selection contains one result per program ID and machine profile.
    evaluated = [c for c in cases if c["checks"] and c["complete"]]
    passed = sum(all(check["verdict"] == "PASS" for check in c["checks"]) for c in evaluated)
    result["programs_evaluated"] = len(evaluated)
    result["programs_passed"] = passed
    result["program_success_rate"] = passed / len(evaluated) if evaluated else None
    return result


def evidence(root, folder, shot):
    item = {k: shot[k] for k in ("name", "width", "height", "sha256")}
    root = root.resolve()
    source = (root / shot.get("path", "")).resolve()
    if not source.is_relative_to(root / "artifacts") or not source.is_file():
        item["error"] = "Image unavailable"
    elif digest(source) != shot["sha256"]:
        item["error"] = "Image digest mismatch"
    else:
        item["path"] = f"images/{shot['sha256']}.png"
        dest = folder / item["path"]
        if not dest.exists():
            shutil.copyfile(source, dest)
    return item


def snapshot(runs, folder, selected=None, compare=None):
    catalog = read(ASSETS / "catalog.json")
    labels = {p.stem: history.baseline(runs, p.stem)
              for p in sorted((runs.parent / "baselines").glob("*.json"))}
    if compare:
        labels[compare] = history.baseline(runs, compare)
    with closing(sqlite3.connect(":memory:")) as db:
        history.build(db, runs)
        rows = history.scoreboard(db)
        for row in rows:
            row["comparisons"] = {"previous": row.pop("previous")}
        for label, key in labels.items():
            baseline = history.scoreboard(db, reference=key)
            for row, other in zip(rows, baseline, strict=True):
                row["comparisons"]["baseline/" + label] = other["baseline"]

    latest = {}
    source_id = None
    for i, row in enumerate(rows):
        if row["run"] != source_id:
            source_id = row["run"]
            record = read(runs / (source_id + ".json"))
            cases = iter(record["cases"])
        case = next(cases)
        name = row["id"]
        if (case["id"], case["platform"]) != (name, row["platform"]):
            raise ValueError("history and archive case order disagree")
        latest[row["suite"], name, row["platform"]] = i
        group, title, origin, *credit = catalog["packages"].get(name, ["Other", name, "unknown"])
        if case["suite"] == "p8host":
            group, title, origin = "Host filesystem", name, "internal"
        elif case["suite"].startswith("floppy-"):
            group, title, origin = "Floppy disks", name, "internal"
        row.update(subsystem=group, title=title, credit=credit[0] if credit else "GSSquared" if origin == "internal" else None,
                   machine=catalog["machines"].get(str(row["platform"]) if row["platform"] is not None
                                                   else "native", f"Platform {row['platform']}"),
                   seconds=case.get("seconds"), error=case.get("error"), complete=case["complete"],
                   screenshots=[evidence(runs.parent, folder, s) for s in case.get("screenshots", [])])
        row["summary"]["success_rate"] = row["summary"].pop("accuracy")
        if case.get("capture_only"):
            row["capture_only"] = True
        row["checks"] = []
        for check in case["checks"]:
            kind = catalog["checks"].get(check["id"], origin)
            if kind not in catalog["provenance"]:
                raise ValueError(f"unknown provenance {kind}")
            fields = ("id", "description", "source", "expected", "range", "units", "actual", "verdict", "reason")
            entry = dict(provenance=kind, **{k: check[k] for k in fields if k in check})
            if name == "cycletest" and check.get("evidence", {}).get("mismatches"):
                entry["mismatches"] = check["evidence"]["mismatches"]
            row["checks"].append(entry)
    indices = [i for i, r in enumerate(rows) if r["run"] == selected] if selected else list(latest.values())
    if not indices:
        raise ValueError("select an original run from this archive")
    return dict(schema=1, scope="local", generated=datetime.now(timezone.utc).isoformat(),
                run=selected, selection=indices, latest=list(latest.values()),
                comparison="baseline/" + compare if compare else "previous", baselines=labels,
                provenance=catalog["provenance"], summary=metrics([rows[i] for i in indices]), cases=rows)


def write_site(stage, data, watch=False):
    data["watch"] = watch
    payload = json.dumps(data, allow_nan=False, separators=(",", ":"))
    (stage / "snapshot.json").write_text(payload, encoding="utf-8")
    (stage / "data.js").write_text("window.GS2_DATA=" + payload + ";\n", encoding="utf-8")
    # Local file origins cannot read pixels from sibling PNGs through Canvas.
    # Load a data URL bundle only when an offline comparison is requested.
    frames = {p.stem: base64.b64encode(p.read_bytes()).decode("ascii")
              for p in sorted((stage / "images").glob("*.png"))}
    (stage / "frames.js").write_text("window.GS2_FRAMES=" + json.dumps(frames) + ";\n", encoding="utf-8")
    for name in ("index.html", "dashboard.css", "dashboard.js", "visual.js"):
        shutil.copyfile(ASSETS / name, stage / name)


def generate(runs, output, selected=None, compare=None, watch=False):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        stage = Path(tmp)
        (stage / "images").mkdir()
        data = snapshot(runs, stage, selected, compare)
        # Developer-only context. Public exports have a separate allowlist.
        attempts = {}
        for row in data["cases"]:
            key = row["run"]
            if key not in attempts:
                record = read(runs / (key + ".json"))
                cases = iter(record["cases"])
                attempts[key] = {field: record[field] for field in
                                 ("batch", "iteration", "repetitions", "release", "baseline_id")
                                 if field in record}
            case = next(cases)
            if case.get("capture_only"):
                shots = {shot["name"]: shot for shot in row["screenshots"]}
                for event in case.get("events", []):
                    if event["action"] == "review" and "private" in case.get("tags", []):
                        row.update(title=f"{case['id']} · {event['details']['title']}", subsystem="Compatibility")
                        row["milestone"] = event["details"]["milestone"]
                    if event["action"] == "frame" and case["id"] in ("langsel", "vidmodes", "flashhz"):
                        frame = event["details"]
                        if frame.get("name") in shots and "intervals" in frame:
                            shots[frame["name"]]["frame"] = frame
                    if event["action"] == "vidsync":
                        timing = event["details"]
                        if timing["name"] in shots:
                            shots[timing["name"]]["timing"] = timing
                    if event["action"] == "text-screen":
                        row["screen"] = event["details"]["rows"]
        data["attempts"] = attempts
        write_site(stage, data, watch)
        (output / "images").mkdir(exist_ok=True)
        for path in (stage / "images").iterdir():
            path.replace(output / "images" / path.name)
        for name in ("dashboard.css", "dashboard.js", "visual.js", "frames.js", "snapshot.json", "data.js", "index.html"):
            (stage / name).replace(output / name)
    return data


def run(args, runs):
    output = args.build / "dashboard"
    last = None
    while True:
        signature = [(p.name, p.stat().st_mtime_ns) for parent in (runs, runs.parent / "baselines")
                     for p in sorted(parent.glob("*.json"))]
        if signature != last:
            data = generate(runs, output, str(args.run) if args.run else None, args.compare, args.watch)
            last = signature
            if args.json:
                print(json.dumps(data, allow_nan=False))
            else:
                print("Dashboard", (output / "index.html").as_uri(), flush=True)
        if not args.watch:
            return 0
        time.sleep(2)
