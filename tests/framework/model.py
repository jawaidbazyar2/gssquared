"""Manifest validation and deterministic scoring, independent of execution."""
import hashlib
import json
import math
import re
from collections import Counter
from pathlib import Path

TESTS = Path(__file__).resolve().parents[1]
ROOT = TESTS.parent
ID = re.compile(r"[a-z0-9][a-z0-9_.-]*")
UNRESOLVED = ("ERROR", "TIMEOUT", "SKIP", "MANUAL")


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key {key}")
        result[key] = value
    return result


def read(path):
    value = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique)
    json.dumps(value, allow_nan=False)
    return value


def number(value):
    return type(value) in (int, float) and math.isfinite(value)


def validate(m):
    for key in ("id", "suite", "version", "scoring", "completion"):
        if not isinstance(m[key], str) or not m[key].strip():
            raise ValueError(f"invalid {key}")
    for key in ("id", "suite"):
        if not ID.fullmatch(m[key]):
            raise ValueError(f"invalid {key}")
    if not number(m["timeout"]) or m["timeout"] <= 0:
        raise ValueError("timeout must be positive")
    for key in ("tags", "platforms"):
        values = m.get(key, [])
        if not isinstance(values, list) or len(set(values)) != len(values):
            raise ValueError(f"invalid {key}")
        for value in values:
            if key == "tags" and not ID.fullmatch(value):
                raise ValueError("invalid tag")
            if key == "platforms" and (type(value) is not int or value < 0):
                raise ValueError("invalid platform")
    for name, spec in m.get("inputs", {}).items():
        if not ID.fullmatch(name) or not re.fullmatch("[0-9a-f]{64}", spec["sha256"]):
            raise ValueError(f"invalid input {name}")
        if not isinstance(spec["path"], str) or Path(spec["path"]).name in ("", ".."):
            raise ValueError(f"invalid path for {name}")
        if type(spec.get("writable", False)) is not bool:
            raise ValueError("writable must be boolean")
    if type(m.get("host_sensitive", False)) is not bool:
        raise ValueError("host_sensitive must be boolean")
    if type(m.get("capture_only", False)) is not bool:
        raise ValueError("capture_only must be boolean")
    if m.get("capture_only"):
        if m["checks"] != {} or not m.get("platforms"):
            raise ValueError("capture_only requires a guest profile and no scored checks")
    elif not m["checks"]:
        raise ValueError("no checks")
    for name, spec in m["checks"].items():
        if not ID.fullmatch(name) or not all(
            isinstance(spec[k], str) and spec[k].strip() for k in ("description", "source")
        ):
            raise ValueError(f"invalid check {name}")
        if set(spec) - {"expected", "range", "source", "description", "units"}:
            raise ValueError(f"unknown check fields for {name}")
        if ("expected" in spec) == ("range" in spec):
            raise ValueError(f"{name} needs one expectation")
        if "range" in spec:
            lo, hi = spec["range"]
            if not number(lo) or not number(hi) or lo > hi:
                raise ValueError(f"invalid bounds for {name}")
        elif type(spec["expected"]) not in (str, bool, int, float):
            raise ValueError(f"expected a scalar for {name}")


def discover(root):
    packages = {}
    for path in sorted(root.rglob("manifest.json")):
        if not path.with_name("run.py").is_file():
            raise ValueError(f"{path}: missing run.py")
        try:
            m = read(path)
            validate(m)
            if m["id"] in packages:
                raise ValueError(f"duplicate test ID {m['id']}")
        except (KeyError, AttributeError, TypeError, ValueError) as exc:
            raise ValueError(f"{path}: {exc}") from exc
        packages[m["id"]] = (path.parent, m)
    return packages


def archived_manifest(package, current, case):
    """Use a retained definition only for a matching historical version and digest."""
    if case["version"] != current["version"]:
        for path in package.glob("manifest-v*.json"):
            if digest(path) == case.get("manifest_sha256"):
                old = read(path)
                validate(old)
                if old["id"] == current["id"] and old["version"] == case["version"]:
                    return path, old
    return package / "manifest.json", current


def score(m, case):
    """Rebuild verdicts from observations. Never invent a missing observation."""
    checks = []
    if not isinstance(case["observations"], dict):
        raise ValueError("observations must be an object")
    if m.get("capture_only"):
        case.update(capture_only=True, checks=[], scoring=m["scoring"])
        if not case.get("error") and not (case.get("finished") and any(
                s["name"] == "result" and s.get("path") and s.get("sha256")
                for s in case.get("screenshots", []))):
            case.update(error_kind="ERROR", error="missing completed guest capture")
        case["complete"] = not case.get("error")
        return
    for name, spec in m["checks"].items():
        check = dict(spec, id=m["id"] + "." + name)
        data = case["observations"].get(name)
        if data is None:
            check.update(verdict=case.get("error_kind", "ERROR"),
                         reason=case.get("error", "missing observation"))
        elif "reason" in data:
            if data.get("verdict") not in UNRESOLVED:
                raise ValueError(f"invalid unresolved verdict for {name}")
            check.update(data)
        else:
            actual = data["actual"]
            check.update(data)
            if "range" in spec:
                lo, hi = spec["range"]
                valid = number(actual)
                passed = valid and lo <= actual <= hi
            else:
                expected = spec["expected"]
                valid = type(actual) is type(expected)
                passed = valid and actual == expected
            if valid:
                check["verdict"] = "PASS" if passed else "FAIL"
            else:
                check.update(verdict="ERROR", reason="unexpected observation type")
        checks.append(check)
    case.update(checks=checks, scoring=m["scoring"])
    case["complete"] = not case.get("error") and all(
        c["verdict"] in ("PASS", "FAIL") for c in checks)


def summarize(cases):
    counts = Counter(c["verdict"] for case in cases for c in case["checks"])
    planned = sum(counts.values())
    passed, failed = counts["PASS"], counts["FAIL"]
    evaluated = passed + failed
    captures = [c for c in cases if c.get("capture_only")]
    complete = bool(planned or captures) and all(c["complete"] for c in cases)
    extra = dict(captures=len(captures), captured=sum(c["complete"] for c in captures)) if captures else {}
    return dict(**extra, planned=planned, passed=passed, failed=failed,
                unresolved=planned-evaluated, complete=complete,
                coverage=evaluated/planned if planned else 0,
                accuracy=passed/evaluated if evaluated else None,
                exit_code=2 if not complete else int(bool(failed)))
