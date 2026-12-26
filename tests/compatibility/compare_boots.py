"""Find exact RGB matches with earlier reviewed lab frames, without scoring."""
import argparse
import csv
import hashlib
from html import escape
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIBLINGS = HERE.parents[2]


def fingerprint(path):
    from PIL import Image
    with Image.open(path) as image:
        return image.size, hashlib.sha256(image.convert("RGB").tobytes()).hexdigest()


def references(lab, catalog):
    by_id = {}
    with (lab / "results.csv").open(encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            name = "woz-" + row["id"]
            if (row["test"], row["platform"], row["exit"]) != ("boot", "2", "0") or name not in catalog:
                continue
            folder = lab / "history" / row["run"]
            events = [json.loads(line) for line in (folder / "events.jsonl").read_text().splitlines()]
            if not any(e["event"] == "media" and e["id"] == row["id"] and
                       e["sha256"] == catalog[name]["sha256"] for e in events):
                continue
            if name not in by_id or row["run"] > by_id[name]["run"]:
                by_id[name] = dict(run=row["run"], path=folder / row["png"], note=row["result"])
    return by_id


def compare(results, lab):
    catalog = json.loads((HERE / "catalog.json").read_text())
    refs = references(lab, catalog)
    latest = {}
    for path in (results / "runs").glob("*.json"):
        record = json.loads(path.read_text())
        if record.get("source_run"):
            continue
        for case in record["cases"]:
            name = case["id"]
            if case["suite"] != "woz-boots" or case["platform"] != 2 or name not in catalog:
                continue
            if name not in latest or record["utc"] > latest[name][0]:
                latest[name] = record["utc"], record["id"], case
    for name in sorted(k for k in catalog if k.startswith("woz-")):
        item = dict(id=name, title=catalog[name]["title"], status="missing")
        if name in latest:
            _, item["run"], case = latest[name]
            if not case["complete"] or not case.get("screenshots"):
                item.update(status="incomplete")
            elif case["inputs"]["boot"]["sha256"] != catalog[name]["sha256"]:
                item.update(status="changed media")
            elif name not in refs:
                item.update(status="no reference")
            else:
                ref = refs[name]
                expected = fingerprint(ref["path"])
                matches = []
                for shot in case["screenshots"]:
                    path = results / shot["path"]
                    if hashlib.sha256(path.read_bytes()).hexdigest() != shot["sha256"]:
                        raise ValueError(f"Changed screenshot for {name}")
                    if fingerprint(path) == expected:
                        matches.append(shot["name"])
                item.update(status="exact RGB" if matches else "review", matches=matches,
                            reference=ref["run"], reference_rgb=expected[1], note=ref["note"])
        yield item


def review_page(rows, results, lab):
    refs = references(lab, json.loads((HERE / "catalog.json").read_text()))
    yield """<!doctype html><html lang="en"><meta charset="utf-8">
<title>Private WOZ frame review</title><style>
body{font:16px system-ui;margin:2%;background:#112030;color:white}
article{display:grid;grid-template-columns:repeat(4,1fr);gap:8px}
img{width:100%;display:block}a{color:#b7ddff}h2{font-size:16px;margin:8px 0}
</style><h1>Private WOZ frame review</h1>
<p>Rows without an exact match come first. Click a frame to see its full size.
Timing and animation can change pixels. This comparison is unscored.</p>"""
    for row in sorted(rows, key=lambda r: r["status"] == "exact RGB"):
        name = row["id"]
        yield f'<h2>{escape(name)} · {escape(row["title"])} · {escape(row["status"])}</h2>'
        if "reference" not in row:
            continue
        yield f'<div>{escape(row["note"])}</div><article>'
        record = json.loads((results / "runs" / (row["run"] + ".json")).read_text())
        case = next(c for c in record["cases"] if c["id"] == name)
        frames = [("Earlier lab", refs[name]["path"])]
        frames.extend((s["name"], results / s["path"]) for s in case["screenshots"])
        for label, path in frames:
            yield (f'<a href="{path.resolve().as_uri()}">{escape(label)}'
                   f'<img alt="{escape(label)}" src="{path.resolve().as_uri()}"></a>')
        yield "</article>"
    yield "</html>"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, default=SIBLINGS / "gssquared-testresults")
    parser.add_argument("--lab", type=Path, default=SIBLINGS / "gs2_floppy_test_suite")
    parser.add_argument("--html", type=Path, help="write a private, local frame review page")
    args = parser.parse_args()
    rows = list(compare(args.results, args.lab))
    if args.html:
        args.html.write_text("\n".join(review_page(rows, args.results, args.lab)), encoding="utf-8")
    print(json.dumps(rows, indent=2))
