"""Derive the scoreboard from immutable run records. Never launch a test."""
import hashlib
import json
import re
import sqlite3
import tempfile
import uuid
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path

from .model import ROOT, UNRESOLVED, read, summarize


def encode(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)


def baseline(runs, name, pin=None):
    """Resolve a UUID or create/read an immutable local name."""
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,79}", name):
        raise ValueError("invalid baseline name")
    path = runs.parent / "baselines" / (name + ".json")
    try:
        key = str(uuid.UUID(name))
    except ValueError:
        key = None
    if pin:
        if key:
            raise ValueError("use a descriptive baseline name")
        key = str(pin)
    elif not key:
        if not path.is_file():
            raise ValueError(f"unknown baseline {name}")
        key = str(uuid.UUID(read(path)["run"]))
    record = read(runs / (key + ".json"))
    if record["schema"] != 1 or record["id"] != key or record.get("source_run"):
        raise ValueError("baseline must refer to an original schema 1 run")
    if pin:
        if not record["summary"]["complete"]:
            raise ValueError("cannot pin an incomplete run")
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("x", encoding="utf-8") as f:
            f.write(encode(dict(run=key)) + "\n")
    return key


def index_record(db, record):
    key = record["id"]
    historical = record.get("historical", {}).get("id")
    utc = record["utc"]
    if utc:
        stamp = datetime.fromisoformat(utc.replace("Z", "+00:00"))
        if not stamp.tzinfo:
            raise ValueError(f"missing UTC offset in {key}")
        order = stamp.astimezone(timezone.utc).strftime("%Y%m%dT%H%M%S.%f")
    elif historical and re.fullmatch(r"\d{8}-\d+", historical):
        order = historical
    else:
        raise ValueError(f"missing run date in {key}")
    env = record["environment"]
    host = [env.get("os"), env.get("architecture")]
    db.execute("INSERT INTO runs VALUES (?,?,?,?,?,?,?,?)",
               (key, order, utc, historical, record.get("source_run"), env.get("revision"),
                env.get("dirty"), record.get("baseline_id")))
    for c in record["cases"]:
        identity = [c["suite"], c["id"], c["platform"]]
        inputs = dict(c.get("planned_inputs", {}))
        inputs.update(c.get("inputs", {}))
        if c["id"] == "iwmtest":
            inputs.pop("blank", None)  # Disposable scratch disk.
        profile = dict(version=c["version"], scoring=c["scoring"], inputs=inputs,
                       rom=c.get("rom_sha256"), settings=c.get("settings"))
        if c.get("host_sensitive") or "performance" in c.get("tags", []) or c["id"] == "cpuperftest":
            profile["host"] = host
        binaries = [p.get("sha256") for p in c.get("processes", [])]
        binaries += [e["details"]["sha256"] for e in c.get("events", []) if e["action"] == "ctest"]
        retry = [host, binaries, c.get("package_sha256")] if binaries and all(binaries) else None
        summary = summarize([c])
        cur = db.execute("INSERT INTO cases(run,identity,profile,retry,summary,tags) VALUES (?,?,?,?,?,?)",
                         (key, encode(identity), encode(profile), encode(retry), encode(summary),
                          encode(c.get("tags", []))))
        for check in c["checks"]:
            spec = {k: check[k] for k in ("expected", "range", "units") if k in check}
            verdict = check["verdict"]
            if verdict not in ("PASS", "FAIL") and verdict not in UNRESOLVED:
                raise ValueError(f"invalid verdict in {key}")
            db.execute("INSERT INTO checks VALUES (?,?,?,?)",
                       (cur.lastrowid, check["id"], encode(spec), verdict))


def build(db, runs, current=None):
    db.executescript("""
        CREATE TABLE runs(id TEXT PRIMARY KEY, ordering, utc, historical, replay, revision, dirty, baseline_id);
        CREATE TABLE cases(id INTEGER PRIMARY KEY, run, identity, profile, retry, summary, tags);
        CREATE TABLE checks(case_id, name, expectation, verdict, PRIMARY KEY(case_id, name));
    """)
    for path in sorted(runs.glob("*.json")):
        record = read(path)
        if record["schema"] != 1 or str(uuid.UUID(record["id"])) != path.stem:
            raise ValueError(f"invalid run file {path.name}")
        index_record(db, record)
    if current:
        index_record(db, current)
    db.commit()


def changes(old, new, known=None):
    """Compare by ID and retain the last evaluated verdict through coverage gaps."""
    out = defaultdict(list)
    for name in sorted(old.keys() | new.keys()):
        if name not in old:
            out["added"].append(name)
            continue
        if name not in new:
            out["removed"].append(name)
            continue
        spec, before = old[name]
        expected, after = new[name]
        if spec != expected:
            out["changed_expectation"].append(name)
            continue
        if after in UNRESOLVED:
            if before not in UNRESOLVED:
                out["lost_coverage"].append(name)
            continue
        if before in UNRESOLVED:
            out["restored_coverage"].append(name)
            before = (known or {}).get(name)
        if before == "PASS" and after == "FAIL":
            out["regressions"].append(name)
        if before == "FAIL" and after == "PASS":
            out["fixes"].append(name)
    return dict(out)


def compare(previous, profile, checks, known=None):
    if not previous:
        return {"status": "no_match"}
    run, prior, old = previous
    different = sorted(k for k in profile.keys() | prior.keys() if profile.get(k) != prior.get(k))
    if different:
        result = dict(run=run, status="incompatible", fields=different)
        if different == ["scoring"]:
            result["changed_expectation"] = sorted(k for k in old.keys() & checks.keys()
                                                   if old[k][0] != checks[k][0])
        return result
    return dict(run=run, status="compared", **changes(old, checks, known))


def scoreboard(db, selected=None, reference=None, names=(), platform=None, tags=(), catalog=None):
    prior, latest, known, pinned = {}, {}, defaultdict(dict), {}
    distributions = defaultdict(lambda: defaultdict(Counter))
    rows = []
    query = """SELECT runs.id,utc,historical,revision,dirty,cases.id,identity,profile,retry,summary,tags
               FROM cases JOIN runs ON cases.run=runs.id WHERE replay IS NULL
               ORDER BY ordering,runs.id,cases.id"""

    def checks_for(case_id):
        return {name: (spec, verdict) for name, spec, verdict in db.execute(
            "SELECT name,expectation,verdict FROM checks WHERE case_id=?", (case_id,))}

    if reference:
        for i, identity, profile in db.execute("SELECT id,identity,profile FROM cases WHERE run=?", (reference,)):
            pinned[identity] = (reference, json.loads(profile), checks_for(i))

    for run, utc, historical, revision, dirty, i, identity, raw, retry, summary, labels in db.execute(query):
        suite, name, machine = json.loads(identity)
        if names and name not in names and suite not in names:
            continue
        if platform is not None and machine != platform:
            continue
        if tags and not set(tags).issubset(json.loads(labels) or (catalog or {}).get(name, [])):
            continue
        checks = checks_for(i)
        profile = json.loads(raw)
        # A missing disk can prevent ROM identification altogether. Preserve
        # lost coverage for the requested profile without claiming a ROM match.
        last_attempt = latest.get(identity)
        if (last_attempt and not profile["rom"] and last_attempt[1]["rom"]
                and all(v in UNRESOLVED for _, v in checks.values())
                and dict(profile, rom=last_attempt[1]["rom"]) == last_attempt[1]):
            raw = encode(last_attempt[1])
            profile = last_attempt[1]
        group = (identity, raw)
        last = prior.get(group, latest.get(identity))
        memory = known[group]
        for k in list(memory):
            if k not in checks or last[2][k][0] != checks[k][0]:
                del memory[k]
        delta = compare(last, profile, checks, memory)
        for k, (_, v) in checks.items():
            if v not in UNRESOLVED:
                memory[k] = v
        prior[group] = latest[identity] = (run, profile, checks)
        # Different executable, collector or expectations start a new retry group.
        if retry != "null":
            signature = encode({k: v[0] for k, v in checks.items()})
            counts = distributions[group, retry, signature]
            for k, (_, v) in checks.items():
                counts[k][v] += 1
        else:
            counts = {}
        if selected and selected != run:
            continue
        row = dict(run=run, utc=utc, historical=historical, revision=revision,
                   dirty=None if dirty is None else bool(dirty),
                   version=profile["version"], scoring=profile["scoring"],
                   suite=suite, id=name, platform=machine, summary=json.loads(summary),
                   previous=delta, failures=sorted(k for k, v in memory.items() if v == "FAIL"),
                   unresolved={k: v for k, (_, v) in checks.items() if v in UNRESOLVED},
                   unstable={k: dict(v) for k, v in counts.items() if len(v) > 1})
        if reference:
            row["baseline"] = compare(pinned.get(identity), profile, checks)
        rows.append(row)
    if not rows:
        raise ValueError("no matching original attempts")
    return rows


def report(runs, current=None, latest=False, **kwargs):
    db = sqlite3.connect(":memory:")
    try:
        build(db, runs, current)
        rows = scoreboard(db, **kwargs)
        if latest:
            rows = list({(r["suite"], r["id"], r["platform"]): r for r in rows}.values())
        if current is None:
            # Keep a disposable queryable snapshot outside the results repository.
            folder = ROOT / "build" / "history"
            folder.mkdir(parents=True, exist_ok=True)
            path = folder / (hashlib.sha256(str(runs).encode()).hexdigest()[:16] + ".sqlite3")
            with tempfile.TemporaryDirectory(dir=folder) as stage:
                pending = Path(stage) / path.name
                cache = sqlite3.connect(pending)
                try:
                    db.backup(cache)
                finally:
                    cache.close()
                pending.replace(path)
            return dict(schema=1, index=str(path), rows=rows)
        return dict(schema=1, rows=rows)
    finally:
        db.close()


def show(rows, details=False):
    for row in rows:
        if details:
            s = row["summary"]
            accuracy = "unscored" if s["accuracy"] is None else f"{s['accuracy']:.1%}"
            date = row["historical"] or row["utc"]
            if s.get("captures"):
                state = "captured" if s["complete"] else "INCOMPLETE"
                print(f"{date}  {row['run']}  {row['id']} ({row['platform']})  {state} · unscored")
                continue
            print(f"{date}  {row['run']}  {row['id']} ({row['platform'] if row['platform'] is not None else 'native'})"
                  f"  {s['passed']}/{s['planned']} passed  {s['failed']} failed  {s['unresolved']} unresolved"
                  f"  accuracy {accuracy}  coverage {s['coverage']:.1%}" + ("" if s["complete"] else "  INCOMPLETE"))
            if row["failures"]:
                print("  outstanding", ", ".join(row["failures"]))
        for label in ("previous", "baseline"):
            if label not in row:
                continue
            diff = row[label]
            if details or label == "baseline" or diff["status"] == "incompatible":
                print(" ", label, diff.get("run", ""), diff["status"])
            for kind, items in diff.items():
                if kind not in ("run", "status"):
                    print(" ", label, kind, ", ".join(items))
        for name, counts in row["unstable"].items():
            print("  UNSTABLE", name, encode(counts))
