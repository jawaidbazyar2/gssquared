"""Checks for the offline dashboard with a disposable results archive."""
import base64
import hashlib
import json
import sys
import tempfile
import unittest
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from framework import dashboard
from framework.model import TESTS, discover, read, summarize


class DashboardTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.runs = self.root / "runs"
        self.runs.mkdir()
        self.output = self.root / "dashboard"

    def save(self, day, verdict, replay=None, machine=5, shot=None):
        key = str(uuid.uuid4())
        case = dict(suite="iwm", id="iwmtest", platform=machine, version="1.0", scoring="1",
                    complete=verdict in ("PASS", "FAIL"), error=None,
                    screenshots=[shot] if shot else [], checks=[
                        dict(id="iwmtest.sample", description="An example", expected=True,
                             actual=verdict == "PASS", source="guest verdict", verdict=verdict)])
        record = dict(schema=1, id=key, utc=f"2026-01-{day:02d}T00:00:00Z", source_run=replay,
                      cases=[case], summary=summarize([case]), environment={})
        (self.runs / (key + ".json")).write_text(json.dumps(record))
        return key

    def test_catalog_covers_manifests(self):
        catalog = read(dashboard.ASSETS / "catalog.json")
        for name, (_, manifest) in discover(TESTS).items():
            group, title, origin, *_ = catalog["packages"][name]
            self.assertTrue(group and title)
            self.assertIn(origin, catalog["provenance"])
            for platform in manifest.get("platforms", []):
                self.assertIn(str(platform), catalog["machines"])

    def test_selection_and_coverage(self):
        baseline = self.save(1, "PASS")
        failed = self.save(2, "FAIL")
        self.save(3, "TIMEOUT", machine=6)
        self.save(4, "PASS", replay=baseline)
        data = dashboard.generate(self.runs, self.output, compare=baseline)
        self.assertEqual(len(data["cases"]), 3)
        self.assertEqual(data["selection"], [1, 2])
        self.assertEqual(data["summary"]["success_rate"], 0)
        self.assertEqual(data["summary"]["coverage"], 0.5)
        self.assertEqual(data["summary"]["programs_evaluated"], 1)
        self.assertIsNone(data["cases"][-1]["summary"]["success_rate"])
        self.assertEqual(data["cases"][1]["comparisons"][data["comparison"]]["regressions"],
                         ["iwmtest.sample"])
        self.assertEqual(data["cases"][1]["checks"][0]["provenance"], "external")
        self.assertEqual(read(self.output / "snapshot.json"), data)
        js = (self.output / "data.js").read_text(encoding="utf-8")
        self.assertEqual(json.loads(js.removeprefix("window.GS2_DATA=").rstrip(";\n")), data)
        selected = dashboard.generate(self.runs, self.output, selected=failed)
        self.assertEqual(selected["selection"], [1])
        self.assertEqual(selected["summary"]["coverage"], 1)
        with self.assertRaises(ValueError):
            dashboard.generate(self.runs, self.output, selected=str(uuid.uuid4()))
        self.assertEqual(read(self.output / "snapshot.json"), selected)

    def test_unscored_screens_never_change_check_or_program_success(self):
        captured = dict(suite="info", platform=3, capture_only=True, complete=True, checks=[])
        failed = dict(suite="test", platform=3, complete=True, checks=[dict(verdict="FAIL")])
        data = dashboard.metrics([captured, failed])
        self.assertEqual((data["captured"], data["planned"], data["programs_evaluated"]), (1, 1, 1))
        self.assertEqual(data["program_success_rate"], 0)
        self.assertEqual(data["success_rate"], 0)
        captured.update(complete=False, suite="test")
        data = dashboard.metrics([captured, failed])
        self.assertFalse(data["complete"])
        self.assertEqual(data["programs_evaluated"], 1)
        self.assertIsNone(dashboard.metrics([captured])["program_success_rate"])

    def test_programs_count_separately_within_one_suite_and_across_machines(self):
        def program(name, machine, verdict):
            return dict(id=name, suite="arekkusu", platform=machine, complete=verdict != "TIMEOUT",
                        checks=[dict(verdict="PASS"), dict(verdict=verdict)])

        summary = dashboard.metrics([program("memstate", 5, "PASS"), program("mustbe0", 5, "FAIL"),
                                     program("memstate", 6, "PASS"), program("mustbe0", 6, "TIMEOUT")])
        self.assertEqual(summary["programs_evaluated"], 3)
        self.assertEqual(summary["programs_passed"], 2)
        self.assertAlmostEqual(summary["program_success_rate"], 2/3)
        self.assertEqual(summary["passed"], 6)

    def test_local_timing_attached_by_shot_name(self):
        shot = dict(name="result", width=1, height=1, sha256="0"*64, path="missing.png")
        path = self.runs / (self.save(1, "PASS", shot=shot) + ".json")
        record = read(path)
        timing = dict(name="result", intervals=[238944], method="POS")
        case = record["cases"][0]
        case.update(id="vidsync", capture_only=True, checks=[], events=[
            dict(action="vidsync", details=timing),
            dict(action="vidsync", details=dict(timing, name="different"))])
        path.write_text(json.dumps(record))
        data = dashboard.generate(self.runs, self.output)
        self.assertEqual(data["cases"][0]["screenshots"][0]["timing"], timing)
        self.assertEqual(data["summary"]["planned"], 0)

    def test_manual_milestone_and_frame_samples_are_local(self):
        shot = dict(name="result", width=1, height=1, sha256="0"*64, path="missing.png")
        for day, name in enumerate(("woz-01", "langsel"), 1):
            path = self.runs / (self.save(day, "PASS", shot=shot) + ".json")
            record = read(path)
            case = record["cases"][0]
            case.update(id=name, capture_only=True, checks=[], tags=["private"] if day == 1 else [],
                        events=[dict(action="review", details=dict(title="Test disk", milestone="Menu")),
                                dict(action="frame", details=dict(name="result", intervals=[123]))])
            path.write_text(json.dumps(record))
        private, video = dashboard.generate(self.runs, self.output)["cases"]
        self.assertEqual(private["milestone"], "Menu")
        self.assertNotIn("milestone", video)
        self.assertEqual(video["screenshots"][0]["frame"]["intervals"], [123])
        for row in dashboard.snapshot(self.runs, self.output)["cases"]:
            self.assertNotIn("milestone", row)
            self.assertNotIn("frame", row["screenshots"][0])

    def test_evidence_integrity_and_paths(self):
        path = self.root / "artifacts" / "result.png"
        path.parent.mkdir()
        path.write_bytes(b"fixture")
        sha = hashlib.sha256(path.read_bytes()).hexdigest()
        shot = dict(name="result", width=1, height=1, sha256=sha, path="artifacts/result.png")
        self.save(1, "PASS", shot=shot)
        self.save(2, "PASS", shot=dict(shot, sha256="0"*64))
        self.save(3, "PASS", shot=dict(shot, path="outside.png"))
        (self.root / "outside.png").write_bytes(b"fixture")
        shots = [r["screenshots"][0] for r in dashboard.generate(self.runs, self.output)["cases"]]
        self.assertEqual((self.output / shots[0]["path"]).read_bytes(), b"fixture")
        frames = (self.output / "frames.js").read_text(encoding="utf-8")
        decoded = json.loads(frames.removeprefix("window.GS2_FRAMES=").rstrip(";\n"))
        self.assertEqual(decoded, {sha: base64.b64encode(b"fixture").decode("ascii")})
        self.assertIn("mismatch", shots[1]["error"])
        self.assertNotIn("path", shots[2])
        self.assertEqual(len(list((self.output / "images").iterdir())), 1)
