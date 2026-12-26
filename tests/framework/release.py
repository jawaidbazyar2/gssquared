"""Regression gate for a Release build, independent of absolute test success."""
import sys

from .model import digest, read


def prepare(packages, plan_path, build, baseline):
    plan = read(plan_path)
    if plan["version"] != 1 or not plan["native"] or not plan["guest"]:
        raise ValueError("invalid release profile")
    required = [(key, None) for key in plan["native"]]
    required += [(key, p) for key, platforms in plan["guest"].items() for p in platforms]
    if len(set(required)) != len(required) or not any(p is not None for _, p in required):
        raise ValueError("missing or duplicate release profile")
    if not baseline["summary"]["complete"] or baseline.get("source_run"):
        raise ValueError("release comparison requires a complete original run")
    cases = {(c["id"], c["platform"]): c for c in baseline["cases"]}
    selected = []
    for name, platform in required:
        path, manifest = packages[name]
        if manifest.get("capture_only"):
            raise ValueError(f"informational capture cannot be a scored release check: {name}")
        if platform not in manifest.get("platforms", [None]):
            raise ValueError(f"unsupported release profile {name} {platform}")
        old = cases.get((name, platform))
        if not old or not old["complete"]:
            raise ValueError(f"baseline lacks complete {name} {platform}")
        removed = {c["id"] for c in old["checks"]} - {name+"."+k for k in manifest["checks"]}
        if removed:
            raise ValueError(f"release checks removed: {sorted(removed)}")
        selected.append((path, manifest, platform))
    executable = build / ("GSSquared.exe" if sys.platform == "win32" else "GSSquared")
    return selected, dict(policy_sha256=digest(plan_path), executable_sha256=digest(executable))


def evaluate(record, target):
    errors, failures, known = [], [], []
    if not record["summary"]["complete"]:
        errors.append("incomplete execution")
    rows = record.get("history", [])
    if len(rows) != len(record["cases"]):
        errors.append("missing comparisons")
    for case, row in zip(record["cases"], rows):
        key = f"{case['id']}@{case['platform'] if case['platform'] is not None else 'native'}"
        processes = case.get("processes", [])
        if not processes or any(not p.get("sha256") for p in processes):
            errors.append(f"{key} unidentified executable")
        if case["platform"] is not None:
            if not processes or processes[0].get("sha256") != target["executable_sha256"]:
                errors.append(f"{key} guest executable mismatch")
            if not case.get("rom_sha256"):
                errors.append(f"{key} missing ROM identity")
        diff = row.get("baseline", {})
        if diff.get("status") != "compared" or diff.get("run") != record["baseline_id"]:
            errors.append(f"{key} incompatible or absent baseline")
            continue
        for reason in ("removed", "lost_coverage", "changed_expectation"):
            if diff.get(reason):
                errors.append(f"{key} {reason}: {', '.join(diff[reason])}")
        for cid in row["unstable"]:
            failures.append(f"{key} unstable {cid}")
        regressions = set(diff.get("regressions", [])) | set(diff.get("added", []))
        for check in case["checks"]:
            if check["verdict"] == "FAIL":
                dest = failures if check["id"] in regressions else known
                dest.append(f"{key} {check['id']}")
    return dict(**target, errors=errors, failures=failures, known_failures=known,
                exit_code=2 if errors else int(bool(failures)))
