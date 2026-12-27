# Running GSSquared tests

Run commands from the checkout root. For current coverage and media versions
see the [test inventory](../Specs/TestInventory.md). The [testing architecture](../Specs/Testing.md)
describes the runner and scoreboard.

## Python runner

Use Python 3.10 or newer. No package installation is required. The [debug smoke package](system/debug-smoke/README.md),
[IWMTest](accuracy/iwmtest/README.md) and [MemState](accuracy/arekkusu/memstate/README.md) need a native build,
its ROMs and a working graphical session.

```sh
python3 tests/run.py --list
python3 tests/run.py --tag native --failures-only
python3 tests/run.py --tag cpu
python3 tests/run.py debug-smoke --platform 3
python3 tests/run.py iwmtest --failures-only
python3 tests/run.py memstate --platform 6
python3 tests/run.py arekkusu
python3 tests/run.py --tag vidmodes --tag accuracy
python3 tests/run.py --tag informational
python3 tests/run.py --tag protocol --failures-only
python3 tests/run.py --all --json
python3 tests/run.py --replay RUN_ID
```

Use a test ID or suite name to select packages. Repeated tags must all
match. `--all` covers packages with a manifest and Python collector.
The [native packages](harnesses/README.md) need a desktop build and CTest
on PATH. They cover the registered CTest cases and additional checks.
IWMTest, MemState and VidModes include their original boot disks.
Manual procedures remain separate.
Point `--build` at an alternate build directory.

Each attempt creates `../gssquared-testresults/runs/<UUID>.json` locally.
Use `--results PATH` for a different archive, including when replaying.
The runner never commits or publishes results. Review paths and diagnostic
text before sharing records. Replay rescores saved observations against
current expectations without launching the emulator and writes a new record
linked to its source. The original stays intact.

Informational programs record unscored screenshots and text. A successful
capture adds no checks to the success rate. A missing or incomplete capture
makes the run incomplete. For informational-only runs, exit 0 means all
captures completed.

For scored runs, exit 0 means all checks passed, 1 means at least one observed failure, and
2 means incomplete execution or a runner error, even if other checks failed.
The summary reports evaluated accuracy and coverage separately. Filtering
the text display leaves the complete JSON record intact.

See [writing packages](framework/README.md) for the manifest, collector
and failure conventions. Run the framework fixtures with Python and CTest
on PATH. They use temporary results and need no emulator or external media.

```sh
python3 -m unittest discover -s tests/framework -v
```

## Release regression check

Run against a complete original attempt in the results archive. Substitute a
reviewed UUID or a [named baseline](#pinning-a-comparison) for BASELINE.

```sh
python3 tests/run.py --release --build build --compare BASELINE
```

The [release profile](release.json) selects 18 native harnesses and six
guest configurations, currently 826 checks. The runner requires a CMake
Release build and records the profile and executable hashes. Each guest
must identify its ROM and run the selected executable. Review the recorded
revision and working tree status before treating a build as a release.
Running the check leaves baseline selection and publication unchanged.

| Exit | Release decision |
| --- | --- |
| 0 | Complete comparison with no regressions, newly failing checks or instability. Existing failures remain visible. |
| 1 | A regression, failing new check or unstable result needs investigation. |
| 2 | Execution or comparison is incomplete. Check for lost coverage, changed expectations or missing build evidence. |

With `--json`, `release.exit_code` controls the process exit status.
`summary.exit_code` still reflects every observed failure.

## Private compatibility runs

Use the [compatibility runner](compatibility/README.md) for WOZ boots, demos,
diagnostics, peripheral utilities, filesystem checks, truegs and CLI/SEI
with local media. Results go to the same archive. The main catalog has
no dependency on private media.

## Bounded endurance runs

```sh
python3 tests/run.py boot-storage --repeat 3 --json
python3 tests/run.py reset-loop
python3 tests/run.py memstate --platform 5 --repeat 10
```

Use `--repeat` with a live selection for 1–100 attempts. Each attempt has
its own workspace, evidence and run UUID. Multiple attempts share a batch
UUID and record their iteration. JSON output for a batch lists the runs
and their individual outcomes. The highest exit code wins, so a passing
retry cannot hide an earlier failure or timeout.

[Repeated cold resets](system/reset-loop/README.md) exercise three resets in one process.
[Boot, storage and reset](system/boot-storage/README.md) is included in
`--all` and can be run independently of the release profile.

## Local scoreboard

```sh
python3 tests/run.py --dashboard
```

Open `build/dashboard/index.html` directly in your browser. The
[dashboard guide](dashboard/README.md) covers the test success metrics,
history heatmap, evidence browser, comparison controls and optional
`--watch` refresh mode. The dashboard works offline without a server.

## Public scoreboard

Run `python3 tests/run.py --report` to regenerate the automated section
of [Tests.md](../Docs/Tests.md) and the static website bundle at
`build/public-scoreboard/`. See [publication instructions](dashboard/README.md#public-report)
for selecting runs and reviewing screenshots. Generation is local.

## Regression history

```sh
python3 tests/run.py --history --latest
python3 tests/run.py --history iwmtest
python3 tests/run.py --history --tag cpu --json
python3 tests/run.py --history --run RUN_ID --compare BASELINE_ID
```

Live runs automatically compare each test and machine with the previous
compatible attempt. Use `--history` to rebuild these comparisons offline
from the original JSON files. Use `--latest` for one row per test and
machine. Those rows can come from different builds. For one specific
build attempt, select its UUID with `--run`. A successful history query
exits 0 even when it displays past failures.

### Pinning a comparison

Choose an original, complete run after review. Known failures are allowed.
Replace `RUN_ID` below with its full UUID and choose your own label.

```sh
python3 tests/run.py --set-baseline v1.2.0 --run RUN_ID
python3 tests/run.py --history --latest --compare v1.2.0
python3 tests/run.py --tag cpu --compare v1.2.0 --json
```

The name points to one run in `baselines/<name>.json` under the results
directory. Names are immutable. Use a new name for a revised baseline.
`--compare` also accepts a UUID directly. A live comparison stores the
resolved UUID and shows baseline changes separately from changes since
the previous attempt. Known failures still count as failures. Comparisons
are informational and do not impose a release gate.

### Reading the scoreboard

- Compare each stable check within the same suite, test, machine, ROM,
  inputs, settings, version and scoring revision. Different inputs or
  revisions are marked incompatible. IWMTest ignores the disposable blank
  disk identity and distinguishes writable from read-only boot media.
- PASS to FAIL is a regression. FAIL to PASS is a fix. A missing observation
  leaves the last known failure outstanding. Added and removed checks,
  expectation changes and lost or restored coverage appear separately.
- UNSTABLE shows the verdict distribution across repeated attempts through
  that row, grouped by host, executable digests, collector and expectations.
  Offline replays never count as fresh attempts. Historical IWMTest rows
  retain their original IDs when a UTC timestamp is unavailable.
- Use `--results PATH` to read a different archive. Back up `runs/`,
  `baselines/` and `artifacts/` together. Run `--history` on a restored
  copy to rebuild the SQLite snapshot under `build/history/`. Its path
  appears in the report. The snapshot is disposable and contains tables
  named `runs`, `cases` and `checks`. Only the JSON records are needed
  to rebuild the timeline.

## Screenshot evidence

Rebuild GSSquared with `VIDEO_PNG` support before running guest tests.
II Plus VPR, VIDSYNC and VIDMODES also use `GET_SCANNER` and `SET_SCANNER`
for undimmed raster captures at instruction stops.
Find each image under the results directory using the path printed by the
runner or stored in the case’s `screenshots` list. For example, a ROM 01
MemState result lives at
`../gssquared-testresults/artifacts/<UUID>/memstate/rom01/result.png`.

A completed guest test saves `result.png` even when accuracy checks fail.
IWMTest also saves the setup, eject and insert prompts. On a collector
error or timeout the runner attempts `failure.png` before QUIT. A crashed
or unresponsive emulator may leave only earlier captures. Debug smoke
captures the current startup frame as soon as the protocol checks finish.

Each entry records the image dimensions and SHA-256. Replay keeps the
original references. The verdicts come from structured observations.
A missing required capture makes the run incomplete. Review screen
contents before sharing any evidence.

## Native checks

Configure and build using the [project instructions](../AGENTS.md), then run
the registered cases or select one by name.

```sh
ctest --test-dir build -N
ctest --test-dir build --output-on-failure
ctest --test-dir build -R '^iiemmu2test$' --output-on-failure
```

[Harnesses](harnesses/) exercise modules outside GSSquared. The IIe MMU
test uses the golden data and oracle in the retired `iiemmutest` directory.
The [diskid](../apps/diskid/) and [wozutil](../apps/wozutil/) utilities also
supply CTest cases. Executable names and the build output directory are unchanged.

### Additional CPU checks

The [CPU fixtures](external/README.md) include the assembled 6502, 65C02 and
65816 tests and matching source. The four native CPU accuracy checks run
with CTest. The shell script also runs the cycle tests and performance payload.

```sh
ctest --test-dir build -L cpu --output-on-failure
tests/performance/cpuperftest/run-cpu-tests
```

## Guest and system tests

| Entry point | What it runs |
| --- | --- |
| [IWMTest](accuracy/iwmtest/README.md) | 67 ROM 01 checks, live collection and historical import |
| [Arekkusu MemState](accuracy/arekkusu/memstate/README.md) | MEMSTATE on IIe Enhanced and IIgs ROM 01 and 03, plus MUSTBE0, SHADOW and BANKMAP on both IIgs profiles and four informational programs on all three machines |
| [Arekkusu VidModes](accuracy/arekkusu/vidmodes/README.md) | SWITCHES, VIDMODES and VIDSYNC on II Plus, IIe Enhanced and IIgs ROM 01 and 03. The II Plus also runs CALIBRATE VPR. The IIe and IIgs also run BEAMPOS, FLASHHZ and LANGSEL. IRQTEST runs on both IIgs ROMs. |
| [IWM probes](accuracy/iwmprobe/README.md) | Read and write diagnostics for IIgs hardware comparisons |
| [ADB guest test](accuracy/adbtest/Makefile) | Build with `make -C tests/accuracy/adbtest SYSTEM=/path/to/system.dsk` using a disk with PRODOS and BASIC.SYSTEM |
| [Issue 125](system/issue125/README.md) | Finder polling and ADB shift reproduction |
| [ProDOS Host FST](system/p8hosttest/README.md) | Full-emulator file access and failure scenarios |
| [Floppy procedures](../Docs/FloppyTests.md) | Boot compatibility and writeback verification with local media |

Run the polling driver unit tests without starting the emulator.

```sh
python3 -m unittest discover -s tests/system/issue125
```

Keep original disks read-only and run write tests on disposable copies.
Local experiments remain ignored under `testdev/`. The Second Sight demos
and CRT photography targets live in [examples](../examples/).
