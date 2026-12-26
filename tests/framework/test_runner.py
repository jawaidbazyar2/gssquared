"""Integration fixtures use a private package tree, build and results directory."""
import hashlib
import io
import json
import subprocess
import sys
import tempfile
import textwrap
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from framework import history
from framework.runner import main


class RunnerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.package = self.root / "packages/fixture"
        self.package.mkdir(parents=True)
        self.script = self.package / "run.py"
        self.results = self.root / "results"
        self.manifest = dict(id="fixture", suite="group", tags=["demo"], version="1",
                             scoring="1", timeout=5, completion="terminal marker",
                             checks={"ok": dict(description="test", source="fixture", expected=True)})
        self.write("ctx.observe('ok', True)")

    def write(self, code):
        self.script.write_text("def collect(ctx):\n" + textwrap.indent(textwrap.dedent(code), "    "))

    def invoke(self, *args, status=0):
        (self.package / "manifest.json").write_text(json.dumps(self.manifest))
        out = io.StringIO()
        with redirect_stdout(out):
            rc = main([*args, "--json", "--results", str(self.results)], root=self.package.parent)
        data = json.loads(out.getvalue())
        self.assertEqual(rc, status, data)
        if "id" in data:
            path = self.results / "runs" / (data["id"] + ".json")
            self.assertEqual(json.loads(path.read_text()), data)
            self.assertEqual(data["summary"]["exit_code"], rc)
        return data

    def test_select_and_list(self):
        self.manifest["platforms"] = [3, 5]
        self.assertEqual(len(self.invoke("--list")["tests"]), 2)
        self.assertFalse(self.results.exists())
        run = self.invoke("group", "--platform", "5", "--tag", "demo")
        self.assertEqual([c["platform"] for c in run["cases"]], [5])
        self.invoke("--tag", "absent", status=2)
        self.invoke("unknown", status=2)
        self.invoke("--platform", "x", status=2)
        self.invoke(status=2)

    def test_replay_is_offline_and_append_only(self):
        self.write("print('diagnostics')\nctx.observe('ok', False, pc=123)")
        run = self.invoke("fixture", "--failures-only", status=1)
        original = self.results / "runs" / (run["id"] + ".json")
        before = original.read_bytes()
        self.assertEqual(run["summary"]["accuracy"], 0)
        self.write("raise RuntimeError('must not run')")
        self.manifest["checks"]["ok"]["expected"] = False
        self.manifest["scoring"] = "2"
        replay = self.invoke("--replay", run["id"])
        self.assertEqual(replay["source_run"], run["id"])
        self.assertNotEqual(replay["id"], run["id"])
        self.assertEqual(replay["cases"][0]["scoring"], "2")
        self.assertEqual(original.read_bytes(), before)
        self.manifest["version"] = "2"
        self.invoke("--replay", run["id"], status=2)

    def test_cputest_failing_pc_with_zero_exit(self):
        package = Path(__file__).resolve().parents[1] / "harnesses/cputest"
        self.manifest["checks"] = json.loads((package / "manifest.json").read_text())["checks"]
        self.write(f"""
            import runpy
            import sys
            native = ctx.native
            def simulate(executable, cpu, suite, *args):
                marker = "--- Test failed at PC = 0x0400!" if suite == "test6502" else "+++ Test passed!"
                return native(sys.executable, "-c", "print(" + repr(marker) + ")")
            ctx.native = simulate
            ctx.inputs = dict.fromkeys(ctx.manifest["checks"])
            runpy.run_path({str(package / "run.py")!r})["collect"](ctx)
        """)
        case = self.invoke("--all", status=1)["cases"][0]
        self.assertEqual([p["returncode"] for p in case["processes"]], [0, 0, 0])
        self.assertCountEqual([c["verdict"] for c in case["checks"]], ["FAIL", "PASS", "PASS"])
        failure = next(c for c in case["checks"] if c["verdict"] == "FAIL")
        self.assertIn("0x0400", failure["evidence"]["marker"])

    def test_history_and_named_baselines(self):
        self.manifest["checks"]["other"] = dict(description="other", source="fixture", expected=True)
        self.write("ctx.observe('ok', True)\nctx.observe('other', False)")
        first = self.invoke("fixture", status=1)["id"]
        self.invoke("--set-baseline", "release-1", "--run", first)
        self.write("ctx.observe('ok', False)\nctx.observe('other', True)")
        second = self.invoke("fixture", "--compare", "release-1", status=1)
        row = second["history"][0]
        self.assertEqual(row["previous"], row["baseline"])
        self.assertEqual(row["baseline"]["regressions"], ["fixture.ok"])
        self.assertEqual(row["baseline"]["fixes"], ["fixture.other"])
        self.invoke("--set-baseline", "release-1", "--run", second["id"], status=2)
        self.invoke("--set-baseline", "release-2", "--run", second["id"])
        self.invoke("--replay", first, status=1)
        latest = self.invoke("fixture", "--compare", "release-1", status=1)
        self.assertEqual(latest["baseline_id"], first)
        self.assertEqual(latest["history"][0]["previous"]["run"], second["id"])
        with patch.object(history, "ROOT", self.root):
            rows = self.invoke("--history", "--compare", "release-2", "--tag", "demo")["rows"]
        self.assertEqual(len(rows), 3)
        self.assertNotIn("regressions", rows[-1]["baseline"])
        self.assertEqual(rows[-1]["baseline"]["run"], second["id"])
        self.invoke("fixture", "--compare", "absent", status=2)

    def test_history_incomplete_and_expectations(self):
        self.write("ctx.observe('ok', False)")
        self.invoke("fixture", status=1)
        self.write("ctx.unresolved('ok', 'SKIP', 'no disk')")
        gap = self.invoke("fixture", status=2)
        row = gap["history"][0]
        self.assertEqual(row["previous"]["lost_coverage"], ["fixture.ok"])
        self.assertEqual(row["failures"], ["fixture.ok"])
        self.assertIsNone(row["summary"]["accuracy"])
        self.invoke("--set-baseline", "invalid", "--run", gap["id"], status=2)
        self.write("ctx.observe('ok', True)")
        delta = self.invoke("fixture")["history"][0]["previous"]
        self.assertEqual(delta["restored_coverage"], ["fixture.ok"])
        self.assertEqual(delta["fixes"], ["fixture.ok"])
        self.manifest["checks"]["ok"]["expected"] = False
        delta = self.invoke("fixture", status=1)["history"][0]["previous"]
        self.assertEqual(delta["changed_expectation"], ["fixture.ok"])
        self.assertNotIn("regressions", delta)
        self.manifest["scoring"] = "2"
        delta = self.invoke("fixture", status=1)["history"][0]["previous"]
        self.assertEqual(delta["fields"], ["scoring"])

    def test_history_retries_and_rebuild(self):
        import sqlite3
        self.write("""
            import sys
            ctx.native(sys.executable, "-V")
            ctx.observe("ok", (ctx.package / "pass").exists())
        """)
        self.invoke("fixture", status=1)
        (self.package / "pass").touch()
        self.invoke("fixture")
        (self.package / "pass").unlink()
        last = self.invoke("fixture", status=1)
        self.assertEqual(last["history"][0]["unstable"], {"fixture.ok": {"PASS": 1, "FAIL": 2}})
        with patch.object(history, "ROOT", self.root):
            report = self.invoke("--history", "group")
            index = Path(report["index"])
            with sqlite3.connect(index) as db:
                self.assertEqual(db.execute("SELECT count(*) FROM checks").fetchone()[0], 3)
            db.close()
            index.write_bytes(b"corrupt cache")
            self.assertEqual(self.invoke("--history", "group"), report)
            self.assertTrue(index.exists())
        self.manifest["version"] = "2"
        row = self.invoke("fixture", status=1)["history"][0]
        self.assertFalse(row["unstable"])
        self.assertEqual(row["previous"]["fields"], ["version"])

    def test_history_profiles_and_check_sets(self):
        self.manifest["platforms"] = [3, 5]
        self.invoke("fixture")
        self.manifest["checks"]["new"] = self.manifest["checks"].pop("ok")
        self.write("ctx.observe('new', True)")
        row = self.invoke("fixture", "--platform", "3")["history"][0]
        self.assertEqual(row["previous"]["added"], ["fixture.new"])
        self.assertEqual(row["previous"]["removed"], ["fixture.ok"])
        self.write("ctx.data['settings'] = {'renderer': 'metal'}\nctx.observe('new', False)")
        change = self.invoke("fixture", "--platform", "3", status=1)["history"][0]["previous"]
        self.assertEqual(change["fields"], ["settings"])
        with patch.object(history, "ROOT", self.root):
            rows = self.invoke("--history", "--latest")["rows"]
        self.assertEqual([(r["platform"], r["summary"]["failed"]) for r in rows], [(3, 1), (5, 0)])

    def test_bounded_repeats_preserve_every_attempt(self):
        self.invoke("--repeat", "0", "fixture", status=2)
        self.invoke("--repeat", "101", "fixture", status=2)
        self.invoke("--repeat", "2", "--list", status=2)
        self.write("""
            counter = ctx.package / "iteration"
            value = int(counter.read_text()) + 1 if counter.exists() else 1
            counter.write_text(str(value))
            if value == 2:
                raise TimeoutError("second attempt")
            ctx.observe("ok", value == 3)
        """)
        result = self.invoke("fixture", "--repeat", "3", status=2)
        self.assertEqual([a["exit_code"] for a in result["attempts"]], [1, 2, 0])
        self.assertEqual((result["completed"], result["passed"]), (2, 1))
        for i, a in enumerate(result["attempts"], 1):
            record = json.loads((self.results / "runs" / (a["run"] + ".json")).read_text())
            self.assertEqual(record["batch"], result["batch"])
            self.assertEqual(record["iteration"], i)
            self.assertEqual(len(record["cases"]), 1)
            self.assertEqual(record["cases"][0]["attempt"], i)

    def test_native_markers(self):
        for marker, code, status in [("yes", 0, 0), ("no", 0, 1), ("no", 1, 1),
                                     ("yesterday", 0, 2), ("yes", 2, 2), ("yes\nno", 0, 2)]:
            with self.subTest(marker=marker):
                program = f"print({marker!r}); raise SystemExit({code})"
                self.write(f"""import sys
ctx.terminal("ok", sys.executable, "-c", {program!r}, passed="yes", failed="no")
""")
                run = self.invoke("--all", status=status)
                self.assertEqual(run["cases"][0]["processes"][0]["returncode"], code)

    def test_missing_wrong_and_disposable_input(self):
        sha = hashlib.sha256(b"disk").hexdigest()
        self.manifest["inputs"] = {"disk": dict(path="disk.po", sha256=sha, writable=True)}
        self.write("""
            disk = ctx.inputs['disk']
            disk.write_bytes(b'changed')
            ctx.observe('ok', True, path=str(disk))
        """)
        case = self.invoke("fixture", status=2)["cases"][0]
        self.assertEqual(case["checks"][0]["verdict"], "SKIP")
        self.assertIn(sha, case["error"])
        source = self.root / sha
        source.write_bytes(b"wrong")
        args = ["fixture", "--media-dir", str(self.root)]
        self.assertEqual(self.invoke(*args, status=2)["cases"][0]["error_kind"], "ERROR")
        source.write_bytes(b"disk")
        case = self.invoke(*args)["cases"][0]
        self.assertEqual(source.read_bytes(), b"disk")
        self.assertFalse(Path(case["checks"][0]["evidence"]["path"]).exists())

    def test_watchdog_keeps_partial_results(self):
        self.manifest["timeout"] = 1
        self.manifest["checks"]["later"] = dict(description="later", source="fixture", range=[1, 3])
        self.write("""
            import time
            ctx.observe("ok", False, path=str(ctx.work))
            time.sleep(60)
        """)
        run = self.invoke("--all", status=2)
        first, last = run["cases"][0]["checks"]
        self.assertEqual((first["verdict"], last["verdict"]), ("FAIL", "TIMEOUT"))
        self.assertEqual(run["summary"]["coverage"], 0.5)
        self.assertFalse(Path(first["evidence"]["path"]).exists())

    def test_incomplete_and_malformed(self):
        for code in ["pass", "ctx.observe('ok', 1)", "ctx.observe('unknown', True)",
                     "ctx.observe('ok', True)\nctx.observe('ok', True)",
                     "ctx.observe('ok', float('nan'))", "raise RuntimeError('broken')"]:
            with self.subTest(code=code):
                self.write(code)
                data = self.invoke("fixture", status=2)
                self.assertFalse(data["summary"]["complete"])
        self.manifest["timeout"] = -1
        self.invoke("--all", status=2)

    def test_ranges_and_manual(self):
        self.manifest["checks"]["count"] = dict(description="number", source="fixture", range=[1, 3])
        self.write("ctx.unresolved('ok', 'MANUAL', 'review')\nctx.observe('count', 3)")
        run = self.invoke("fixture", status=2)
        self.assertEqual(run["summary"]["passed"], 1)
        self.assertEqual(run["summary"]["unresolved"], 1)
        self.write("ctx.observe('ok', True)\nctx.observe('count', 4)")
        self.invoke("fixture", status=1)

    def guest_fixture(self, action):
        self.manifest["platforms"] = [5]
        self.write(f"""
            import base64
            from unittest.mock import patch
            png = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=")
            ctx.build = ctx.work
            (ctx.build / "GSSquared").write_bytes(b"fixture")
            with patch("gs2debug.Client") as client, patch("subprocess.Popen") as launch:
                launch.return_value.poll.return_value = None
                launch.return_value.returncode = 0
                client.return_value.video_png.return_value = png
                with ctx.emulator() as c:
                    ctx.screenshot("menu")
                    {action}
        """)

    def test_unscored_capture_and_replay(self):
        self.guest_fixture("ctx.event('text-screen', rows=['sample'])")
        self.manifest.update(capture_only=True, checks={})
        result = self.invoke("fixture")
        summary = result["summary"]
        self.assertEqual(summary["captured"], 1)
        self.assertEqual(summary["planned"], 0)
        self.assertIsNone(summary["accuracy"])
        self.assertEqual(self.invoke("--replay", result["id"])["summary"], summary)
        batch = self.invoke("fixture", "--repeat", "2")
        self.assertEqual((batch["passed"], batch["completed"]), (0, 2))
        self.write("pass")
        failed = self.invoke("fixture", status=2)
        self.assertEqual(failed["summary"]["captured"], 0)
        self.assertIn("missing completed guest capture", failed["cases"][0]["error"])

    def test_capture_requires_explicit_opt_in(self):
        self.guest_fixture("pass")
        self.manifest["capture_only"] = True
        self.invoke("fixture", status=2)
        self.manifest.update(capture_only=False, checks={})
        self.invoke("fixture", status=2)

    def test_guest_screenshots_and_replay(self):
        self.guest_fixture("ctx.observe('ok', False)")
        run = self.invoke("fixture", status=1)
        shots = run["cases"][0]["screenshots"]
        self.assertEqual([s["name"] for s in shots], ["menu", "result"])
        for shot in shots:
            self.assertEqual((shot["width"], shot["height"]), (1, 1))
            expected = f"artifacts/{run['id']}/fixture/rom01/{shot['name']}.png"
            self.assertEqual(shot["path"], expected)
            data = (self.results / expected).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), shot["sha256"])
        replay = self.invoke("--replay", run["id"], status=1)
        self.assertEqual(replay["cases"][0]["screenshots"], shots)
        self.assertFalse((self.results / "artifacts" / replay["id"]).exists())

    def test_guest_timeout_capture(self):
        self.guest_fixture("raise TimeoutError('waiting for menu')")
        case = self.invoke("fixture", status=2)["cases"][0]
        self.assertEqual(case["error_kind"], "TIMEOUT")
        self.assertEqual([s["name"] for s in case["screenshots"]], ["menu", "failure"])
        self.assertTrue((self.results / case["screenshots"][1]["path"]).is_file())

    def test_guest_capture_unavailable(self):
        self.guest_fixture("c.video_png.side_effect = OSError('gone'); ctx.observe('ok', True)")
        case = self.invoke("fixture", status=2)["cases"][0]
        self.assertEqual(case["screenshots"][0]["name"], "menu")
        self.assertEqual(case["screenshot_error"], "gone")
        self.assertEqual(case["checks"][0]["verdict"], "PASS")
        self.assertFalse(case["complete"])

    def test_quit_on_collector_failure(self):
        # Drive the real context manager without a GUI or ROM.
        from framework.worker import Context
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "clients/python/src"))
        self.addCleanup(sys.path.pop, 0)
        (self.root / "GSSquared").write_bytes(b"fixture")
        ctx = Context(dict(work=self.root, build=self.root, package=self.package,
                           manifest=self.manifest, platform=3, media=None))
        with patch("gs2debug.Client") as client, patch("subprocess.Popen") as launch:
            proc = launch.return_value
            proc.poll.return_value = None
            proc.returncode = 0
            client.return_value.video_png.side_effect = OSError("gone")
            with self.assertRaisesRegex(ValueError, "collector failed"):
                with ctx.emulator():
                    raise ValueError("collector failed")
            client.return_value.quit.assert_called_once()
            client.return_value.close.assert_called_once()
            proc.wait.assert_called_once()
            proc.terminate.assert_not_called()

    def test_crash_after_observation(self):
        self.write("import os\nctx.observe('ok', True)\nos._exit(7)")
        run = self.invoke("fixture", status=2)
        self.assertIn("worker stopped", run["cases"][0]["error"])
        self.assertEqual(run["summary"]["passed"], 1)

    def test_named_ctest(self):
        build = self.root / "build"
        build.mkdir()
        (build / "CTestTestfile.cmake").write_text(
            f'add_test(sample "{Path(sys.executable).as_posix()}" "-c" "print(1)")\n')
        self.write("code, _ = ctx.ctest('sample')\nctx.observe('ok', code == 0)")
        self.invoke("fixture", "--build", str(build))
        self.write("ctx.ctest('absent')\nctx.observe('ok', True)")
        self.invoke("fixture", "--build", str(build), status=2)

    def test_direct_entry(self):
        script = Path(__file__).resolve().parents[1] / "system/debug-smoke/run.py"
        result = subprocess.run([sys.executable, script, "--list", "--json"], cwd=self.root,
                                capture_output=True, text=True, check=True)
        self.assertEqual([x["platform"] for x in json.loads(result.stdout)["tests"]], [3, 5])


if __name__ == "__main__":
    unittest.main()
