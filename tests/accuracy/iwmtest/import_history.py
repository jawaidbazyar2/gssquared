"""Verify the seven original IWMTest captures and optionally archive schema 1 runs."""
import argparse
import csv
import re
import sys
import uuid
from pathlib import Path

from iwm import decode

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from framework.model import ROOT, digest, read, score, summarize, validate
from framework.runner import publish

EXPECTED = {"20261217-01": 33, "20261217-02": 42, "20261217-03": 53,
            "20261217-04": 55, "20261217-05": 59, "20261217-06": 59, "20261218-01": 61}


def historical_record(folder, manifest):
    build = (folder / "build.txt").read_text()
    revision = build.splitlines()[0]
    hashes = {Path(path).name: sha for sha, path in
              re.findall(r"^([a-f0-9]{64})  (.+)$", build, re.M)}
    if not re.fullmatch("[0-9a-f]{40}", revision) or (
            hashes["iwmtest.po"] != manifest["inputs"]["boot"]["sha256"]):
        raise ValueError(f"{folder.name}: unexpected build or boot image")
    observations = decode(manifest, (folder / "results.bin").read_bytes(),
                          (folder / "tables.bin").read_bytes(), (folder / "complete.txt").read_text())
    case = dict(id="iwmtest", suite="iwm", version="1.0", platform=5, attempt=1,
                completion=manifest["completion"], observations=observations,
                inputs={"boot": {"sha256": hashes["iwmtest.po"]}},
                events=[dict(action="prepare", details=dict(blank_sha256=hashes["fixed1.woz"],
                                                            protected_sha256=hashes["protected.woz"]))],
                processes=[dict(sha256=hashes["GSSquared"], argv=None, returncode=None)],
                seconds=None, rom_sha256=None, finished=True,
                scoring_manifest_sha256=digest(HERE / "manifest.json"))
    score(manifest, case)
    summary = summarize([case])
    if not summary["complete"] or summary["passed"] != EXPECTED[folder.name]:
        raise ValueError(f"{folder.name}: historical score mismatch")
    run_id = str(uuid.uuid5(uuid.NAMESPACE_URL, f"gssquared/iwmtest/1.0/{folder.name}"))
    environment = dict(revision=revision, dirty=True if "Working tree" in build else None,
                       os="macOS" if folder.name == "20261217-01" else None,
                       architecture=None, compiler=None, runner=None,
                       build_type="Release" if "Release" in build else None)
    return dict(schema=1, id=run_id, utc=None, seconds=None, command=None, source_run=None,
                historical=dict(id=folder.name, build=build, files={
                    f.name: digest(f) for f in sorted(folder.iterdir()) if f.is_file() and not f.name.startswith(".")}),
                environment=environment, cases=[case], summary=summary,
                replay=f"python3 tests/run.py --replay {run_id}")


def verify(source):
    manifest = read(HERE / "manifest.json")
    validate(manifest)
    records = []
    rows = []
    labels = [f"Status {i:02X}" for i in range(16)] + ["Write", "Read", "Command 08", "Command 0D"]
    for name in EXPECTED:
        record = historical_record(source / "history" / name, manifest)
        records.append(record)
        for check in record["cases"][0]["checks"]:
            group, col = divmod(check["evidence"]["slot"], 9)
            rows.append([name, f"{labels[group]} · {col+1}", check["description"],
                         check["evidence"]["address"],
                         *(f"${v:02X}" for v in [*check["range"], check["actual"]]),
                         "Pass" if check["verdict"] == "PASS" else "FAIL"])
    with (source / "results.csv").open(newline="") as f:
        original = list(csv.reader(f))[1:]
    if rows != original:
        raise ValueError("checks, addresses, bounds, readings or verdicts differ from results.csv")
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="original directory containing history/ and results.csv")
    parser.add_argument("--write", action="store_true", help="publish after verifying all records")
    parser.add_argument("--results", type=Path, default=ROOT.parent / "gssquared-testresults")
    args = parser.parse_args()
    runs = args.results / "runs"
    records = verify(args.source)
    for record in records:
        path = runs / (record["id"] + ".json")
        if path.exists():
            # Collector-only settings such as writable media can change after
            # import. Preserve the original manifest hash and compare all scores.
            saved = read(path)
            record["cases"][0]["scoring_manifest_sha256"] = saved["cases"][0]["scoring_manifest_sha256"]
            if saved != record:
                raise ValueError(f"conflicting immutable record {path}")
    for record in records:
        path = runs / (record["id"] + ".json")
        if args.write and not path.exists():
            publish(runs, record)
        if args.write and read(path) != record:
            raise ValueError(f"readback mismatch for {path}")
        print(record["historical"]["id"], record["id"], record["summary"]["passed"], "/ 67")


if __name__ == "__main__":
    main()
