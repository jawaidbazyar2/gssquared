# Static test scoreboard

Run `python3 tests/run.py --dashboard` from the checkout root and open
[the generated page](../../build/dashboard/index.html) in a browser.
It works with a file URL and needs no network, local HTTP server or package
installation. The generated folder is for local review. It includes all
original attempts, diagnostics and screenshots in the selected archive.

```sh
python3 tests/run.py --dashboard --watch
python3 tests/run.py --dashboard --run RUN_ID
python3 tests/run.py --dashboard --compare BASELINE_NAME
python3 tests/run.py --dashboard --results PATH --build OUTPUT_ROOT
```

- With `--watch`, open or reload the generated page once. The generator
  watches the archive and refreshes the data bundle. Visible pages check
  for updates every five seconds. Stop the generator with Ctrl-C.
- `--run` sets the initial selection to one original UUID. Without it,
  each test and machine contributes its latest attempt, including failures
  and incomplete attempts. This view can combine builds. The run picker
  switches between these views. History and Evidence always span the archive.
- The comparison menu includes previous equivalent attempts and
  [named baselines](../README.md#pinning-a-comparison). Use `--compare`
  to select a name or add an arbitrary original UUID to the menu.
- `--results` selects an archive. Files go to `<build>/dashboard/`.
  Use separate build directories for different archives. Existing
  content-addressed images are retained across refreshes.
- Use `--json` to also print the snapshot in a one-time generation.

Open **Evidence → Demo gallery** or [jump to the gallery](../../build/dashboard/index.html#demos)
to review Textfunk, Crazy Cycles I and II, and FTA XMAS Demo. Use
**Latest per test** to see all available profiles, or select one attempt.
The page compares 8, 24 and 48 second screenshots automatically against
the previous equivalent attempt or the selected baseline. Matching requires
the same program, machine and capture name. A missing image or incompatible
profile leaves the frame unmatched. Select the pixel count to open Compare
or the image to see capture details. These timed observations stay unscored.
Animation phase and host load can change the exact pixels.


## Reading the views

**Overview** groups checks by subsystem. Select a row or the attention
list to filter Checks. Growth counts distinct check IDs per machine ever
planned through each run. A larger number can mean the suite expanded.
Check success is passed divided by evaluated. Execution coverage is evaluated
divided by planned. Select **Test programs passing** to see each program, machine,
subsystem and check count. A program counts once per machine profile and
passes when all its checks pass. Incomplete programs appear separately and
informational captures stay outside the calculation. Select a program name
to inspect its check history.
A partial run covers only its selected packages. None of these metrics
estimates how much of the Apple II hardware is covered.

**Checks** supports search, sorting, result and machine filters. Select
a measurement to inspect provenance, comparison, run identity and evidence.
The reproduction command uses the current checkout. A modified build or
an older test revision may require additional material to reproduce.

**History** shows passing counts and an interactive heatmap. Columns
are chronological attempts with the oldest on the left. Choose a point
or column heading for that run's overview, or a cell for its original
measurement. A dash means the check was absent. A question mark means
the observation was unresolved. The chart includes historical changes
in configuration. Only compatible measurements produce fixes and regressions.

**Evidence** browses available guest PNGs. Select an image for metadata
and then open the full-size PNG. Missing or changed evidence is marked
unavailable. A lost screenshot does not rewrite a historical verdict.

## Snapshot schema 1

[dashboard.py](../framework/dashboard.py) reads the immutable archive via
the history index. It writes `snapshot.json` and the same object assigned
to `window.GS2_DATA` in `data.js`, which works without fetching JSON
over HTTP. The page uses only static HTML, CSS, JavaScript and PNGs.

- `schema`, `scope`, `generated` and `watch` identify the format and context.
- `cases` holds original case attempts in order. Each includes a run ID,
  revision and dirty status, test and scoring versions, suite, subsystem,
  machine, checks, summary, comparisons, outstanding failures, instability
  counts and screenshot references. Replays never contribute an attempt.
- `selection` and `latest` are zero-based indices into `cases`. `run` is
  null for latest-per-test mode. `summary` describes the initial selection.
  Rates use fractions from 0 to 1. A null success rate means unscored.
- `baselines` maps names to run IDs. `comparison` selects a key in each
  case's `comparisons`. `previous` uses the Phase 7 equivalence rules.
- `provenance` defines the expectation labels. In [catalog.json](catalog.json)
  each package declares subsystem, display name, default provenance and
  optional credit. `checks` can override provenance by full check ID.
  Third-party authorship alone does not establish hardware verification.
  Unrecognized historical packages use Other and Unclassified.
- Image paths are relative to the generated directory. The generator
  verifies SHA-256 before copying to `images/<digest>.png`.

This local snapshot is unsuitable for direct website publication. A public
export must select reviewed runs and fields, review image contents and
use a separate clean output directory.

## Compare screenshots

Open **Compare** to scan the selected captures against the previous
compatible run or a selected baseline. Check unmatched captures separately.
For manual inspection choose two archived frames or select a reference PNG
from your computer. The browser reads that file locally and never uploads
or archives it. Record the machine, video mode and capture point separately
when using a hardware reference.

The browser compares equal-sized frames in sRGB without resizing. A pixel
counts once if any RGBA channel changes by more than the tolerance (0–255).
Start at zero for an exact comparison. Use the difference view, wipe or
synchronized zoom and pan to locate changes. A startup screen captured by
debug-smoke can vary with timing. Visual differences alone do not affect
test verdicts or establish hardware accuracy.

For file URLs the browser loads `frames.js` on demand to read pixels from
the verified PNGs offline. The public bundle includes only reviewed images.
Run `node tests/dashboard/test_visual.mjs` to check the pixel calculations.

## Public report

From the repository root run `python3 tests/run.py --report`. The generator
uses [publication.json](publication.json) to select one original run for
the headline, explicit earlier runs for comparisons and a list of reviewed
PNG digests. The results repository must contain those runs and images.
Use `--results PATH` to point at a restored copy.

1. Set `run` to the full UUID of the attempt being reported. Review the
   revision, modified status and selected profiles. Choose older attempts
   for `history`. The comparison engine sees only this subset.
2. Review every image for private content before adding its SHA-256 under
   `test/platform/name` in `screenshots`. Only images from the headline
   run are eligible. A missing or changed approved image stops generation.
3. Generate and inspect [Tests.md](../../Docs/Tests.md) and
   `build/public-scoreboard/index.html`. The document's managed section
   is bounded by the two `gs2-scoreboard` comments. The report uses the
   published scope's original verdicts and the current manifest's matching
   expectations. Replays, diagnostic logs, local paths, memory captures
   and private media are excluded. The generator rejects unknown check
   sets, incompatible versions and unreviewed string observations.
4. Copy the complete public bundle into the website checkout's
   `public/tests/` directory, removing superseded images from that
   generated directory. Verify the navigation, sitemap and all linked
   evidence before a separate website deployment. The local dashboard
   directory must stay private.

For a single-run report, `--report --run RUN_ID` with a different UUID
generates both outputs with no extra history or images. It also updates
Tests.md. Regenerate with the default plan to restore the reviewed selection.
Use `--json` to print the public snapshot alongside file generation.
