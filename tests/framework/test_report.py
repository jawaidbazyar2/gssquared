"""Public output tests run against disposable archives, without guest media."""
import json
import sys
import tempfile
import unittest
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from framework import report
from framework.model import TESTS, read, score, summarize


class ReportTests(unittest.TestCase):
    def test_sha_display(self):
        self.assertEqual(report.cell("8be748815e70" + "a"*52), "8be748815e70…")
        self.assertEqual(report.cell("z"*64), "z"*64)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.runs = self.root / "runs"
        self.runs.mkdir()
        self.doc = self.root / "Tests.md"
        self.doc.write_text("# Tests\n\n[Author's link](FloppyTests.md)\n")
        self.original = self.doc.read_bytes()
        self.site = self.root / "public-scoreboard"
        self.plan = dict(run=self.save(3, False), history=[self.save(1, True)], screenshots={})

    def save(self, day, result):
        manifest = read(TESTS / "system/debug-smoke/manifest.json")
        key = str(uuid.uuid4())
        secret = "/Users/private/SECRET"
        case = dict(id=manifest["id"], suite=manifest["suite"], version=manifest["version"],
                    platform=3, diagnostic=secret, observations={
                        "platform": dict(actual=True),
                        "ping": dict(actual=result, evidence={"memory": secret})},
                    screenshots=[dict(path=secret, name="private")])
        score(manifest, case)
        record = dict(schema=1, id=key, utc=f"2026-12-{day:02d}T12:00:00Z", cases=[case],
                      command=[secret], environment=dict(compiler=secret), summary=summarize([case]))
        (self.runs / (key + ".json")).write_text(json.dumps(record))
        return key

    def generate(self):
        return report.generate(self.runs, self.root, self.doc, self.plan)

    def test_same_selection_redaction_and_preservation(self):
        private = self.save(2, False)
        data = self.generate()
        self.assertEqual(data, read(self.site / "snapshot.json"))
        self.assertEqual(data["scope"], "public")
        self.assertNotIn("attempts", data)
        self.assertEqual((self.site / "frames.js").read_text().strip(), "window.GS2_FRAMES={};")
        self.assertEqual(len(data["cases"]), 2)
        self.assertEqual(data["summary"]["success_rate"], 0.5)
        self.assertEqual(data["cases"][-1]["comparisons"]["previous"]["regressions"], ["debug-smoke.ping"])
        for path in (self.doc, self.site / "snapshot.json", self.site / "data.js"):
            text = path.read_text()
            self.assertNotIn(private, text)
            self.assertNotIn("SECRET", text)
        self.assertFalse(list((self.site / "images").iterdir()))
        text = self.doc.read_text()
        self.assertIn("50.0% test success rate", text)
        self.assertIn("debug-smoke.ping", text)
        self.assertEqual(text.replace("\n" + report.markdown(data) + "\n", "").encode(), self.original)
        self.generate()
        self.assertEqual(self.doc.read_text(), text)

    def test_missing_screenshot_keeps_previous_site(self):
        self.generate()
        before = (self.site / "snapshot.json").read_bytes()
        self.plan["screenshots"] = {"debug-smoke/3/result": "a" * 64}
        with self.assertRaises(ValueError):
            self.generate()
        self.assertEqual((self.site / "snapshot.json").read_bytes(), before)

    def test_unreviewed_strings_and_markers(self):
        path = self.runs / (self.plan["run"] + ".json")
        record = read(path)
        record["cases"][0]["checks"][0]["actual"] = "/Users/private/SECRET"
        path.write_text(json.dumps(record))
        with self.assertRaises(ValueError):
            self.generate()
        self.assertEqual(self.doc.read_bytes(), self.original)
        for text in [report.START, report.END + report.START, report.START * 2 + report.END]:
            with self.assertRaises(ValueError):
                report.replace_section(text, "new results")
