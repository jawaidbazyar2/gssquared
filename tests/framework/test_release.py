"""Release comparisons must never hide a new failure or missing check."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from framework import release
from framework.model import TESTS, discover, read


class GateTests(unittest.TestCase):
    def setUp(self):
        self.case = dict(id="guest", platform=5, rom_sha256="rom",
                         processes=[{"sha256":"build"}],
                         checks=[dict(id="guest.a", verdict="FAIL")])
        self.row = dict(unstable={}, baseline=dict(status="compared", run="ref"))
        self.record = dict(summary=dict(complete=True), cases=[self.case],
                           baseline_id="ref", history=[self.row])

    def gate(self):
        return release.evaluate(self.record, dict(executable_sha256="build"))

    def test_known_failure_and_regression(self):
        self.assertEqual(self.gate()["exit_code"], 0)
        self.row["baseline"]["regressions"] = ["guest.a"]
        self.assertEqual(self.gate()["exit_code"], 1)
        self.record["summary"]["complete"] = False
        self.assertEqual(self.gate()["exit_code"], 2)

    def test_unstable_or_new(self):
        self.row["baseline"]["added"] = ["guest.a"]
        self.assertEqual(self.gate()["exit_code"], 1)
        self.case["checks"][0]["verdict"] = "PASS"
        self.row["unstable"]["guest.a"] = {"PASS":2, "FAIL":1}
        self.assertEqual(self.gate()["exit_code"], 1)

    def test_incomplete_comparisons(self):
        for key in ("lost_coverage", "changed_expectation", "removed"):
            with self.subTest(key=key):
                self.row["baseline"][key] = ["guest.a"]
                self.assertEqual(self.gate()["exit_code"], 2)
                del self.row["baseline"][key]
        self.row["baseline"]["status"] = "incompatible"
        self.assertEqual(self.gate()["exit_code"], 2)

    def test_other_build(self):
        self.case["processes"][0]["sha256"] = "another"
        self.assertEqual(self.gate()["exit_code"], 2)

    def test_profiles_exist(self):
        packages = discover(TESTS)
        plan = read(TESTS / "release.json")
        for key in plan["native"]:
            self.assertNotIn("platforms", packages[key][1])
        for key, ids in plan["guest"].items():
            self.assertEqual(ids, packages[key][1]["platforms"])

    def test_preflight_rejects_incomplete_or_obsolete_baseline(self):
        packages = discover(TESTS)
        plan = TESTS / "release.json"
        baseline = dict(summary=dict(complete=True), cases=[])

        def reject(message):
            with self.assertRaisesRegex(ValueError, message):
                release.prepare(packages, plan, TESTS, baseline)

        reject("baseline lacks complete")
        first = read(plan)["native"][0]
        baseline["cases"].append(dict(id=first, platform=None, complete=True,
                                      checks=[dict(id=first + ".retired")]))
        reject("release checks removed")
        baseline["source_run"] = "original"
        reject("complete original run")
