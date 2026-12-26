import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import compare_boots


class ComparisonTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "runs").mkdir()
        self.png = self.root / "result.png"
        self.png.write_bytes(b"recorded")
        catalog = json.loads((compare_boots.HERE / "catalog.json").read_text())
        self.case = dict(id="woz-01", suite="woz-boots", platform=2, complete=True,
                         screenshots=[dict(name="result", path=self.png.name,
                                           sha256=hashlib.sha256(self.png.read_bytes()).hexdigest())],
                         inputs={"boot": {"sha256": catalog["woz-01"]["sha256"]}})
        self.save("first", 1)

    def save(self, name, day):
        (self.root / "runs" / (name + ".json")).write_text(json.dumps(
            dict(id=name, utc=f"2026-12-{day:02d}", cases=[self.case])))

    def first(self):
        ref = {"woz-01": dict(run="lab", path=self.png, note="menu")}
        with patch.object(compare_boots, "references", return_value=ref), \
                patch.object(compare_boots, "fingerprint", return_value=((1, 1), "rgb")):
            return next(compare_boots.compare(self.root, self.root))

    def test_latest_incomplete_not_hidden_by_previous_match(self):
        self.assertEqual(self.first()["status"], "exact RGB")
        self.case["complete"] = False
        self.save("second", 2)
        self.assertEqual(self.first()["status"], "incomplete")

    def test_changed_disk(self):
        self.case["inputs"]["boot"]["sha256"] = "0" * 64
        self.save("second", 2)
        self.assertEqual(self.first()["status"], "changed media")

    def test_evidence_integrity(self):
        self.png.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "Changed screenshot"):
            self.first()
