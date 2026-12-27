"""Select packages, supervise collection, score observations and archive each run."""
import argparse
import json
import os
import platform
import shlex
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path

from . import history
from .model import ROOT, TESTS, archived_manifest, digest, discover, read, score, summarize


def metadata(build):
    def git(*args):
        try:
            # Concurrent workers only need a read-only snapshot. A status
            # timeout must not leave a partially refreshed index lock.
            return subprocess.check_output(["git", "--no-optional-locks", *args], cwd=ROOT, text=True,
                                           stderr=subprocess.DEVNULL, timeout=10).strip()
        except (OSError, subprocess.SubprocessError):
            return None

    cache = build / "CMakeCache.txt"
    settings = {}
    if cache.exists():
        for line in cache.read_text(errors="replace").splitlines():
            key, _, value = line.partition("=")
            settings[key.partition(":")[0]] = value
    status = git("status", "--porcelain")
    return dict(os=platform.platform(), architecture=platform.machine(),
                revision=git("rev-parse", "HEAD"), dirty=None if status is None else bool(status),
                build_type=settings.get("CMAKE_BUILD_TYPE"), compiler=settings.get("CMAKE_CXX_COMPILER"),
                runner={p.name: digest(p) for p in
                        [TESTS / "run.py", *sorted((TESTS / "framework").glob("*.py"))]
                        if not p.name.startswith("test_")})


def stop(proc):
    # Interrupt the worker first so the emulator context can send protocol QUIT.
    if os.name == "posix":
        proc.send_signal(signal.SIGINT)
    else:
        proc.terminate()
    try:
        proc.wait(timeout=4)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    if os.name == "posix":
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def archive_screenshots(case, work, results, run_id):
    platform = case["platform"]
    machine = {3: "iie-enhanced", 5: "rom01", 6: "rom03"}.get(platform, f"platform-{platform}")
    relative = Path("artifacts") / run_id / case["id"] / machine
    for shot in case.get("screenshots", []):
        filename = shot["name"] + ".png"
        dest = results / relative / filename
        dest.parent.mkdir(parents=True, exist_ok=True)
        source = work / filename
        if digest(source) != shot["sha256"]:
            raise ValueError(f"screenshot changed: {filename}")
        with dest.open("xb") as out:
            out.write(source.read_bytes())
        shot["path"] = (relative / filename).as_posix()


def collect(package, m, profile, args, run_id):
    start = time.monotonic()
    case = dict(id=m["id"], suite=m["suite"], version=m["version"], platform=profile,
                attempt=1, observations={}, completion=m["completion"], tags=m.get("tags", []),
                host_sensitive=m.get("host_sensitive", False),
                planned_inputs={k: dict(sha256=v["sha256"], writable=v.get("writable", False))
                                for k, v in m.get("inputs", {}).items()},
                manifest_sha256=digest(package / "manifest.json"),
                package_sha256=digest(package / "run.py"))
    with tempfile.TemporaryDirectory(prefix="gs2-") as folder:
        work = Path(folder).resolve()
        home = work / "home"
        home.mkdir()
        env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home),
                   XDG_CONFIG_HOME=str(home / "config"), XDG_DATA_HOME=str(home / "data"),
                   XDG_CACHE_HOME=str(home / "cache"), TMPDIR=str(work),
                   APPDATA=str(home), LOCALAPPDATA=str(home), USERPROFILE=str(home))
        request = dict(work=str(work), build=str(args.build), package=str(package),
                       manifest=m, platform=profile, media=str(args.media_dir) if args.media_dir else None)
        config = work / "request.json"
        config.write_text(json.dumps(request), encoding="utf-8")
        timed_out = False
        with (work / "log").open("w+b") as log:
            proc = subprocess.Popen([sys.executable, "-B", "-m", "framework.worker", str(config)],
                                    cwd=TESTS, env=env, stdout=log, stderr=log,
                                    start_new_session=True)
            try:
                proc.wait(timeout=m["timeout"])
            except subprocess.TimeoutExpired:
                timed_out = True
                stop(proc)
            except BaseException:
                stop(proc)
                raise
            checkpoint = work / "checkpoint.json"
            if checkpoint.exists():
                case.update(read(checkpoint))
            try:
                archive_screenshots(case, work, args.results.resolve(), run_id)
            except (OSError, ValueError) as exc:
                case["screenshot_error"] = str(exc)
                if not case.get("error"):
                    case.update(error_kind="ERROR", error=f"archiving screenshot: {exc}")
            if timed_out:
                case.update(error_kind="TIMEOUT", error=f"deadline {m['timeout']}s exceeded")
            elif proc.returncode or not (case.get("finished") or case.get("error")):
                case.update(error_kind="ERROR", error=f"worker stopped ({proc.returncode})")
            if case.get("error"):
                log.seek(max(0, log.tell() - 1600))
                case["diagnostic"] = log.read().decode(errors="replace")
    case["seconds"] = time.monotonic() - start
    return case


def select(packages, args):
    known = {m[k] for _, m in packages.values() for k in ("suite", "id")}
    unknown = set(args.names) - known
    if unknown:
        raise ValueError(f"unknown selection: {sorted(unknown)}")
    for package, m in packages.values():
        if args.names and not {m["id"], m["suite"]}.intersection(args.names):
            continue
        if not set(args.tag).issubset(m.get("tags", [])):
            continue
        for profile in m.get("platforms") or [None]:
            if args.platform is None or profile == args.platform:
                yield package, m, profile


def publish(runs, record):
    run_id = str(uuid.UUID(record["id"]))
    runs.mkdir(parents=True, exist_ok=True)
    content = json.dumps(record, indent=2, allow_nan=False) + "\n"
    # Publish only complete records. A hard link refuses an existing run ID.
    with tempfile.TemporaryDirectory(dir=runs) as staging:
        pending = Path(staging) / "record.tmp"
        with pending.open("w", encoding="utf-8") as out:
            out.write(content)
            out.flush()
            os.fsync(out.fileno())
        os.link(pending, runs / f"{run_id}.json")


def display(record, args):
    if args.json:
        print(json.dumps(record, allow_nan=False))
        return
    for idx, case in enumerate(record["cases"]):
        machine = f"platform {case['platform']}" if case["platform"] is not None else "native"
        passed = sum(check["verdict"] == "PASS" for check in case["checks"])
        outcome = f"{passed}/{len(case['checks'])} passed"
        if case.get("capture_only"):
            outcome = "captured · unscored" if case["complete"] else "capture incomplete"
        print(f"{case['id']} ({machine})  {outcome}")
        if case.get("error"):
            print(" ", case["error"])
        if record.get("history"):
            history.show([record["history"][idx]])
        for shot in case.get("screenshots", []):
            if "path" in shot:
                print(" ", shot["path"])
        for c in case["checks"]:
            if args.failures_only and c["verdict"] == "PASS":
                continue
            detail = c.get("reason") or f"expected {c.get('expected', c.get('range'))!r}, got {c.get('actual')!r}"
            print(f"  {c['verdict']:7} {c['id']}  {c['description']}  {detail}")
    s = record["summary"]
    accuracy = "unscored" if s["accuracy"] is None else f"{s['accuracy']:.1%}"
    if s["planned"]:
        print(f"{s['passed']} passed, {s['failed']} failed, {s['unresolved']} unresolved "
              f"of {s['planned']} | test success {accuracy} | coverage {s['coverage']:.1%}")
    if s.get("captures"):
        print(f"{s['captured']}/{s['captures']} informational captures completed (unscored)")
    if "history_error" in record:
        print("History error", record["history_error"])
    if not s["complete"]:
        print("Incomplete run")
    if "release" in record:
        gate = record["release"]
        print("Release gate", ["PASS", "FAIL", "INCOMPLETE"][gate["exit_code"]],
              "·", len(gate["known_failures"]), "known failures")
        for issue in gate["errors"] + gate["failures"]:
            print(" ", issue)
    print("Run", record["id"])
    print("Replay", record["replay"])


def batch_summary(batch, attempts, as_json):
    completed = sum(a["complete"] for a in attempts)
    scored = any(a["scored"] for a in attempts)
    passed = sum(a["scored"] and a["exit_code"] == 0 for a in attempts)
    code = max(a["exit_code"] for a in attempts)
    if as_json:
        print(json.dumps(dict(schema=1, batch=batch, attempts=attempts, completed=completed,
                              passed=passed, exit_code=code)))
    else:
        print(f"Batch {batch}  {completed}/{len(attempts)} completed" +
              (f", {passed} fully passed" if scored else " · unscored"))
    return code


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError(message)


def main(argv=None, root=TESTS):
    parser = Parser(description=__doc__, allow_abbrev=False)
    parser.add_argument("names", nargs="*", help="test IDs or suite names")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--list", action="store_true")
    action.add_argument("--release", action="store_true", help="run the release policy against --compare")
    action.add_argument("--all", action="store_true")
    action.add_argument("--replay", type=uuid.UUID, help="rescore a saved run offline")
    action.add_argument("--report", action="store_true", help="generate Tests.md and the static public scoreboard")
    action.add_argument("--dashboard", action="store_true", help="generate the static local dashboard")
    parser.add_argument("--watch", action="store_true", help="refresh the local dashboard when runs arrive")
    action.add_argument("--history", action="store_true", help="rebuild the scoreboard offline")
    action.add_argument("--set-baseline", metavar="NAME", help="pin a complete --run under a new name")
    parser.add_argument("--latest", action="store_true", help="show the last attempt per test and platform")
    parser.add_argument("--run", type=uuid.UUID, help="select an archived attempt")
    parser.add_argument("--compare", metavar="NAME_OR_UUID", help="also compare with this baseline")
    parser.add_argument("--repeat", type=int, default=1, metavar="N", help="archive N fresh attempts (1–100)")
    parser.add_argument("--tag", action="append", default=[])
    parser.add_argument("--platform", type=int)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--failures-only", action="store_true")
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--media-dir", type=Path)
    parser.add_argument("--results", type=Path, default=ROOT.parent / "gssquared-testresults")
    argv = sys.argv[1:] if argv is None else argv
    try:
        args = parser.parse_args(argv)
        if not 1 <= args.repeat <= 100:
            raise ValueError("--repeat must be between 1 and 100")
        if args.repeat != 1 and (args.report or args.dashboard or args.history or args.release
                                  or args.replay or args.list or args.set_baseline):
            raise ValueError("--repeat requires a live test selection")
        if args.report:
            if args.names or args.tag or args.platform is not None or args.latest or args.failures_only or args.watch or args.compare:
                raise ValueError("--report takes a single --run and the publication history")
            from . import report
            return report.run(args, args.results.resolve() / "runs")
        if args.dashboard:
            if args.names or args.tag or args.platform is not None or args.latest or args.failures_only or (args.json and args.watch):
                raise ValueError("select --run or filter inside the dashboard, use --watch without --json")
            from . import dashboard
            try:
                return dashboard.run(args, args.results.resolve() / "runs")
            except KeyboardInterrupt:
                return 130
        if args.watch:
            raise ValueError("--watch requires --dashboard")
        if args.latest and (not args.history or args.run):
            raise ValueError("--latest requires --history without --run")
        packages = {} if args.set_baseline or (args.history and not args.tag) else discover(root.resolve())
        runs = args.results.resolve() / "runs"
        args.build = args.build.resolve()
        if args.media_dir:
            args.media_dir = args.media_dir.resolve()
        cases = []
        if args.set_baseline:
            if not args.run or args.names or args.tag or args.platform is not None or args.compare:
                raise ValueError("--set-baseline requires --run UUID and no other selection")
            key = history.baseline(runs, args.set_baseline, args.run)
            result = dict(name=args.set_baseline, run=key)
            print(json.dumps(result) if args.json else f"Baseline {args.set_baseline}  {key}")
            return 0
        if args.run and not args.history:
            raise ValueError("--run requires --history, --report or --set-baseline")
        if args.compare and (args.replay or args.list):
            raise ValueError("--compare requires a live run or --history")
        reference = history.baseline(runs, args.compare) if args.compare else None
        if args.history:
            report = history.report(runs, latest=args.latest, selected=str(args.run) if args.run else None,
                                     reference=reference, names=args.names, tags=args.tag,
                                     platform=args.platform,
                                     catalog={m["id"]: m.get("tags", []) for _, m in packages.values()})
            if args.json:
                print(json.dumps(report, allow_nan=False))
            else:
                history.show(report["rows"], details=True)
                print("Index", report["index"])
            return 0
        if args.release:
            if not reference or args.names or args.tag or args.platform is not None:
                raise ValueError("--release requires --compare NAME_OR_UUID and the full release profile")
            from . import release
            selected, target = release.prepare(packages, root / "release.json", args.build,
                                               read(runs / (reference + ".json")))
        if args.all and args.names:
            raise ValueError("--all cannot be combined with test names")
        if args.replay:
            if args.names or args.tag or args.platform is not None:
                raise ValueError("replay uses the original selection")
            original = read(runs / f"{args.replay}.json")
            if original["schema"] != 1 or original["id"] != str(args.replay):
                raise ValueError("invalid replay record")
            if not original["cases"]:
                raise ValueError("empty replay record")
            for case in original["cases"]:
                manifest_path, m = archived_manifest(*packages[case["id"]], case)
                if m["suite"] != case["suite"] or m["version"] != case["version"]:
                    raise ValueError("cannot replay a different suite version")
                if case["platform"] not in (m.get("platforms") or [None]):
                    raise ValueError("unsupported replay platform")
                if set(case["observations"]) - set(m["checks"]):
                    raise ValueError("cannot drop recorded checks on replay")
                case["scoring_manifest_sha256"] = digest(manifest_path)
                score(m, case)
                cases.append(case)
        else:
            if not (args.release or args.list or args.all or args.names or args.tag or args.platform is not None):
                raise ValueError("select a test, --list or --all")
            if not args.release:
                selected = list(select(packages, args))
            if not selected:
                raise ValueError("no matching tests")
            if args.list:
                items = [dict(id=m["id"], suite=m["suite"], platform=p, tags=m.get("tags", []),
                              checks=len(m["checks"])) for _, m, p in selected]
                if args.json:
                    print(json.dumps(dict(schema=1, tests=items)))
                else:
                    machines = {None: "Native", 1: "Apple II Plus (1)", 3: "IIe Enhanced (3)",
                                5: "IIgs ROM 01 (5)", 6: "IIgs ROM 03 (6)"}
                    print(f"{'Test':<18} {'Machine':<17} Checks  Tags")
                    for item in items:
                        machine = machines.get(item["platform"], str(item["platform"]))
                        tags = ", ".join(t for t in item["tags"] if t != "native")
                        count = item["checks"] or "—"
                        print(f"{item['id']:<18} {machine:<17} {count:>6}  {tags}")
                return 0
        runs.mkdir(parents=True, exist_ok=True)
        batch = str(uuid.uuid4()) if args.repeat > 1 else None
        attempts = []
        for iteration in range(1, args.repeat + 1):
            if not args.replay:
                cases = []
            start = time.monotonic()
            run_id = str(uuid.uuid4())
            record = dict(schema=1, id=run_id, utc=datetime.now(timezone.utc).isoformat(),
                          command=argv, source_run=str(args.replay) if args.replay else None,
                          environment=metadata(args.build), cases=cases,
                          replay=shlex.join(["python3", "tests/run.py", "--replay", run_id,
                                             "--results", str(runs.parent)]))
            if batch:
                record.update(batch=batch, iteration=iteration, repetitions=args.repeat)
            if args.release and record["environment"]["build_type"] != "Release":
                raise ValueError("--release requires a Release build directory")
            if args.replay:
                record["collection_environment"] = original.get("collection_environment", original["environment"])
            else:
                for package, m, profile in selected:
                    try:
                        case = collect(package, m, profile, args, run_id)
                    except OSError as exc:
                        case = dict(id=m["id"], suite=m["suite"], version=m["version"],
                                    platform=profile, attempt=1, observations={},
                                    error_kind="ERROR", error=str(exc))
                    case["attempt"] = iteration
                    score(m, case)
                    cases.append(case)
            record.update(summary=summarize(cases), seconds=time.monotonic()-start)
            if not args.replay:
                record["baseline_id"] = reference
                try:
                    record["history"] = history.report(runs, current=record, selected=run_id, reference=reference)["rows"]
                except (OSError, ValueError, KeyError, TypeError, AttributeError, sqlite3.Error) as exc:
                    # An invalid older record must not discard a fresh collection.
                    record["history_error"] = str(exc)
                    record["summary"].update(complete=False, exit_code=2)
            if args.release:
                record["release"] = release.evaluate(record, target)
            publish(runs, record)
            code = record.get("release", record["summary"])["exit_code"]
            if not batch or not args.json:
                display(record, args)
            attempts.append(dict(run=run_id, complete=record["summary"]["complete"],
                                 scored=bool(record["summary"]["planned"]), exit_code=code))
        return batch_summary(batch, attempts, args.json) if batch else code
    except (OSError, ValueError, KeyError, TypeError, AttributeError, sqlite3.Error) as exc:
        if "--json" in argv:
            print(json.dumps(dict(schema=1, error=str(exc), exit_code=2)))
        else:
            print(f"runner: {exc}", file=sys.stderr)
        return 2
