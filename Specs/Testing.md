# GSSquared testing architecture

[Current inventory](TestInventory.md) • [Runner guide](../tests/README.md) • [Published test notes](../Docs/Tests.md)

A developer should be able to reproduce a failure with one command, find the
guest or host code behind it, change GSSquared, and see exactly which checks
changed. A reader should be able to trace a published result back to the same
test, machine configuration and build. The [runner guide](../tests/README.md) lists implemented commands.
The inventory covers existing tests, including those still awaiting packages.

## What runs where

| Directory under `tests/` | What the runner exercises | Example |
| --- | --- | --- |
| `harnesses/` | A native program links selected GSSquared modules outside the emulator | CPU plus generic MMU running Klaus's binary |
| `accuracy/` | Apple II software observes the emulated machine through guest-visible interfaces | Arekkusu MemState, IWMTest |
| `system/` | A host-driven scenario exercises the complete application | Finder polling, Host FST writes, repeated resets |
| `compatibility/` | A specific application or disk must reach defined milestones | Alien Mind reaches its title screen |
| `performance/` | A fixed workload produces measurements | CPU throughput |

Classify by what establishes success. A Python driver reading an IWMTest result
array still runs an accuracy test. A 6502 payload running on a bare CPU module
still belongs to a harness. Use tags for CPU, MMU, timing, regression,
reliability and other overlapping concerns. Keep one owner for each check even
if several commands select it. Utilities can retain their self-tests in
`apps/` and expose them to the runner through CTest.

## Test packages and inputs

Give each runnable test a stable ID, a Python `run.py` entry point, a short
README and a machine-readable manifest. Share code and media across related
tests. For example, `accuracy/arekkusu/memstate/` can serve several programs
on one release disk. The manifest declares supported machine profiles, tags,
prerequisites, input hashes, check IDs, completion conditions, timeouts and
scoring revision. Parameterized checks must expand deterministically before
execution so a stopped run cannot silently lose checks.

Keep runnable images under `disks/` and corresponding readable assembly under
`src/` when available. Record author, upstream location, version, hashes,
rights, extraction procedure and any line-ending or encoding conversions.
Identify which binary the source describes. Label uncertain matches explicitly.
Use CiderPress II for Apple II disk inspection and extraction.

| Maintenance model | Authoritative input | Reproduction |
| --- | --- | --- |
| Reference build | Exact published disk or binary | Run unchanged. Preserve matching source for inspection. No assembler required. |
| Maintained build | Source, build recipe and pinned dependencies | Document tool versions and disk assembly. Provide a ready-to-run image and verify it against the build or explain nondeterministic fields. |

Authorship is metadata. A third-party suite built locally can use the maintained
workflow. A copied release of our own test can use the reference workflow.
Prefer assembled [reference fixtures](../tests/external/README.md) with
matching source under `tests/external/`. Reserve optional pinned submodules
for tests that require an upstream build. Keep normal builds independent of
optional inputs. For private images, ROMs and material without redistribution
clearance, provide a manifest and local media lookup by hash. Never publish
those files as part of results. A missing input must name the expected version
and how to supply it. A wrong hash is an error.

Each README explains the purpose, supported hardware, exact manual procedure,
expected behavior and evidence, source locations, build or acquisition steps,
and the shortest replay command. Cite the basis for each expectation, such as
a real-machine capture, the test author's limits or an independent reference.
Record physical machine configuration and uncertainty for hardware comparisons.
Keep emulator-to-emulator comparisons and frozen implementation checks labeled
as regression evidence. They cannot establish physical accuracy on their own.

## Running and scoring

Use the runner for individual checks, complete runs and historical comparisons.

```sh
python3 tests/run.py --list
python3 tests/run.py debug-smoke --platform 3
python3 tests/run.py --replay RUN_ID
python3 tests/run.py iwmtest --platform 5
python3 tests/run.py arekkusu --failures-only
python3 tests/run.py memstate --platform 6
python3 tests/run.py --tag native --failures-only
python3 tests/run.py --tag cpu
python3 tests/run.py --all
python3 tests/run.py --history --latest
python3 tests/run.py --history iwmtest
python3 tests/run.py --set-baseline v1.2.0 --run RUN_ID
python3 tests/run.py --tag cpu --compare v1.2.0 --json
python3 tests/run.py --release --compare v1.2.0
python3 tests/run.py boot-storage --repeat 3 --json
```

The [release profile](../tests/release.json) specifies the required packages
and platforms. Compare against a complete original run that covers them.
The [endurance workload](../tests/system/boot-storage/README.md) runs
separately. Repeating a live selection stores each attempt independently.

Generate the [local scoreboard](../tests/dashboard/README.md) with
`python3 tests/run.py --dashboard`. Use [Compare](../tests/dashboard/README.md#compare-screenshots)
to inspect visual differences. The [public report](../tests/dashboard/README.md#public-report) uses an explicit selection.

```sh
python3 tests/run.py --report
```

The top-level runner resolves selections and profiles, checks prerequisites,
creates the run record and delegates to each package. Direct package execution
uses the same framework and records. Return a concise summary with changed
checks, expected and observed values, run ID and replay command. JSON mode
writes one versioned document to stdout and diagnostics to stderr. Filtering
console output never discards recorded checks.

1. Create a unique workspace, socket, preferences, host folder and disposable
   media copies. Record the resolved inputs, including initial BRAM, slot
   assignments and write protection. Prevent writes to originals.
2. For native tests, invoke the selected executable or named CTest case.
   Require an explicit success condition. Adapt old text output strictly until
   structured results exist. A missing terminal marker is incomplete.
3. For guest tests, reuse [gs2debug](../clients/python/README.md). Launch
   with `--debug` and `--no-quit-confirm`. Wait for observable milestones
   using bounded deadlines. Prefer emulated cycles for timing checks and a
   separate wall-clock watchdog for hangs. Record input events and seeds.
4. Capture the smallest sufficient evidence. Prefer result bytes, registers,
   disk contents or screen text. For visual tests pin the renderer, geometry,
   frame, reference and tolerance. Leave subjective checks manual. A boot
   proves only the named milestone. Verify writes by saving and reopening the
   disposable output using a supported path.
5. Always attempt protocol `QUIT` via `c.quit()` and wait for exit. Record
   unexpected termination, timeout and cleanup failures independently. Save
   partial evidence even when the test cannot finish.
6. Score checks separately from collecting evidence so saved captures can test
   the scorer offline. Preserve the original score when rescoring. Link the new
   assessment to its source run and changed scoring revision.

Use exit 0 for a complete passing selection, 1 for observed failures or
regressions and 2 for incomplete execution or infrastructure errors, with 2
taking precedence. Report both failure and completion counts. A separate
regression gate can allow known failures while requiring full coverage of a
declared baseline. Empty selections and absent required inputs cannot pass.

## Permanent scoreboard

See [regression history](../tests/README.md#regression-history) for current
commands, baseline selection and archive restoration.

Write an immutable, versioned JSON record for every attempt, including local
iterations. Use unique IDs independent of Git commit and clock resolution.
Store compact records in the separate Git repository `../gssquared-testresults`,
resolved relative to the GSSquared checkout root. Allow a path override for
other checkout layouts. Back up the repository and verify restoration.
A local SQLite index and generated pages must be rebuildable from
the records alone. Keep bulky captures in a separate artifact store, referenced
by digest. Retain enough expected and actual data to explain a verdict after
large traces expire. Guest runs store PNG evidence under
`artifacts/<UUID>/<package>/<machine>/` in the results repository.
Case records include relative paths, dimensions and SHA-256 digests.
Offline replay references the original images. See the
[screenshot conventions](../tests/README.md#screenshot-evidence).

| Record | Required information |
| --- | --- |
| Run | ID, UTC time, duration, command, selection, baseline ID, host OS and architecture, build type, compiler, Git revision, dirty state, executable digest, runner revision |
| Case | Suite and version, test ID, machine and ROM digest, effective settings, media digests, scoring revision, expected check set, attempt number, completion and termination reason |
| Check | Stable ID, description, expectation and provenance, observed value, units or tolerance, verdict, evidence references |
| Publication | Selected run IDs, release or development label, comparison baseline, report schema and generation time |

Use explicit unknowns for missing historical metadata. Preserve the original
run identifiers and build records. Never infer a clean build from a commit
hash. For local changes retain a patch or source snapshot reference where
possible. Mark runs with insufficient reconstruction data accordingly.

**Score individual checks.** PASS and FAIL require observations. ERROR,
TIMEOUT, SKIP and MANUAL explain unresolved checks. Record crashes as process
outcomes and as failures of applicable reliability checks. Preserve every
retry. Flag inconsistent outcomes across equivalent attempts as UNSTABLE
and show their distribution. Never select the best retry as the result.

Report passed, failed, unresolved and total planned checks. Show accuracy as
passed divided by evaluated checks, alongside coverage as evaluated divided
by planned checks. Use “unscored” for zero evaluated checks. Mark incomplete
runs prominently. Keep known failures visible. A suite exposing only one final
verdict contributes one check until finer evidence exists.

Compare stable check IDs within the same machine profile, input versions and
scoring semantics. Include host or renderer in the comparison key when it
affects the test. Compare against the previous equivalent iteration and a
named release baseline separately. PASS → FAIL is a regression and FAIL →
PASS a fix. Report lost coverage, new checks, removed checks, instability and
changed expectations separately. A missing observation never clears a
failure. For example, 61/67 followed by 61/67 can hide one fix and one
regression. Preserve both. Require an explicit mapping and review before
comparing across revised tests.

Track reliability separately through completed boots, crashes, hangs,
reset loops and verified write/read cycles per attempt. Record workload,
repetitions and host conditions for performance distributions. Keep scores
per suite and machine so larger suites cannot conceal unrelated failures.

## Reports and rollout

Generate a common snapshot from explicitly selected runs. Render the current
results and history into a managed section of [Tests.md](../Docs/Tests.md)
and a public data export for gssquared.net. Preserve authored context and
existing links. Show version, date, profile, coverage, changes, outstanding
failures and reproduction instructions. Clearly label stale or manual results.
Never silently combine different builds into a release score. Publish only
reviewed public fields, excluding local paths, private media and raw memory.
Report generation is local and separate from website deployment.

| Phase | Completion check |
| --- | --- |
| 2. Organize | Move reviewed sources with dependencies intact. Check CMake, CTest discovery, links, ignore rules and local-only assets against the inventory. |
| 3. Framework | Exercise passing, failing, missing, timed-out and malformed cases with fixtures. Verify cleanup, replay, JSON and exit status. |
| 4. IWMTest | Reproduce all seven historical scores and screen checks offline. Run a fresh isolated ROM 01 test before retiring the old workflow. |
| 5. Harnesses | Start with `cputest`. Detect a deliberate failing terminal PC even when the executable exits zero. Preserve CTest coverage. |
| 6. Guest suites | Start with one MemState program. Verify disk/source pairing, machine-specific expectations and repeated runs before expanding. |
| 7. History | Rebuild from records and test equal-score regressions, incomplete runs, unstable retries and changed baselines. |
| 8A. Snapshot | Generate a versioned snapshot with subsystem groups, per-check expectation provenance and test success metrics. |
| 8B. Local dashboard | Open the generated page via file URL. Check selection, heatmap, screenshots and live refresh without an HTTP server. |
| 8C. Reporting | Generate both outputs from the same snapshot and verify totals, links, redaction and preservation of hand-written notes. |
| 8D. Visual comparisons | Compare matched captures at native dimensions and support a local reference PNG. Keep visual differences separate from scored checks. |
| 9. Releases | Define required profiles and checks, run against identified release binaries and flag regressions or lost coverage. |
| 10. Endurance | Repeat compatibility, reset and storage workloads with bounded runs and recorded failure evidence. |

## Coverage roadmap and handoff

[Open decisions and prerequisites](TestQuestions.md) are tracked separately from observed failures.

The following phases expand the original rollout. Work in separate packages
on `1.2/testmigration`. Keep test observations independent of emulator changes.
A completed capture means evidence exists. Score only documented expectations.
Preserve original disks, keep private inputs outside Git and archive live results
in `../gssquared-testresults`. Use `--results build/<experiment>` for probes.
The [inventory](TestInventory.md) identifies source material and dependencies.

| Phase | Current coverage and next step |
| --- | --- |
| 11. Video | [VidModes](../tests/accuracy/arekkusu/vidmodes/README.md) collects VIDSYNC timing, LANGSEL settings, FLASHHZ delay and VIDMODES frame samples. The II Plus VPR, VIDSYNC and VIDMODES runs record undimmed scanner PNGs at breakpoints and live PNGs after resuming. Keep these visual observations unscored. |
| 12. FloatBus | [FloatBus](../tests/accuracy/floatbus/README.md) uses the intact 260630 release. Keep sanity, per-mode spot checks and snapshot review distinct. |
| 13. CPU and IRQ | [6502IRQ](../tests/compatibility/IRQ.md) covers profiles 3, 5 and 6. [CPUCYCLES](../tests/accuracy/arekkusu/cputest/README.md) evaluates five CPU modes on each IIgs. |
| 14. Memory | [Memory runners](../tests/compatibility/memory/NOTES.md) cover Apple II Audit, truegs quick mode and CRC-verified MMU1 captures. Hardware comparison of MMU1 and the informational MemState tables remains open. |
| 15. Diagnostics | [Firmware self-tests](../tests/accuracy/rom-selftest/README.md) and private II Plus and IIgs diagnostic sequences are automated. [Guest keyboard diagnostics](../tests/compatibility/memory/KEYBOARD.md) check individual key transitions. External serial loopback is deferred. |
| 16. Peripherals | [ADB, IWM and Mockingboard probes](../tests/compatibility/devices/README.md), ThunderClock DOS and ProDOS disks, and slot checks run separately. Audio quality still needs a reference. |
| 17. System | [Debugger packages](../tests/system/debug-smoke/NOTES.md), [Host FST](../tests/compatibility/host/README.md) and [Finder polling](../tests/system/issue125/README.md) have permanent runners. |
| 18. Floppy | [45 WOZ boots](../tests/compatibility/README.md), [format checks, swaps, protection, IWM and timing](../tests/compatibility/floppy/NOTES.md) run with the stock executable. The disk-save tests verify writeback and error recovery through ProDOS and direct file comparison. |
| 19. Software | Textfunk, both Crazy Cycles demos and the FTA XMAS Demo have timed captures. The [demo gallery](../tests/dashboard/README.md) compares exact pixels across attempts. |
| 20. Reliability | [Reset loops](../tests/system/reset-loop/README.md) and [storage endurance](../tests/system/storage-endurance/README.md) exercise repeated cold boots, writes, remounts and reads. Use `--repeat` for additional independent sessions. |
| 21. Releases | Review additions to the release profile and pin a baseline for an identified build before changing publication. |
| 22. Hardware references | Deferred until the separate real IIgs remote-control project is available. |

For a fresh session, start with `python3 tests/run.py --list` and
`python3 tests/compatibility/run.py --list`. Check the latest local evidence
with `python3 tests/run.py --dashboard`. Update this table as work lands.
