# GSSquared test inventory

[Testing architecture](Testing.md) • [Runner guide](../tests/README.md)

Use this as a migration checklist. Paths describe the current checkout.
“Local” means ignored files or sibling directories seen on this machine.
A fresh clone will lack them. Entries identify available evidence and proposed
work, without claiming fresh test verdicts. See [Tests.md](../Docs/Tests.md)
for historical observations and upstream links.

## Native programs

The tables cover all 36 original `apps/` directories. Bare names are under
`tests/harnesses/`. Other paths are relative to the checkout root. The non-web
top-level [CMake configuration](../CMakeLists.txt) enables testing.
`ctest --test-dir build -N` listed these 18 cases on macOS. Preserve the case
names and working directories when moving targets. Run individual cases with
`ctest --test-dir build -R '^wozflux$' --output-on-failure`, for example.

| Directory | CTest case | Scope and migration notes |
| --- | --- | --- |
| `cputest` | `cpu_6502_functional`, `cpu_65c02_extended`, `cpu_6502_decimal` | Bundled Klaus fixtures. Check suite-specific PC and decimal ERROR byte. |
| `cpu816test` | `cpu_65816_full` | Bundled full SNES instruction ROM. Check success loop. |
| `adbtest` | `adb_layouts` | Keyboard layouts. Separate the macOS interactive ADB app. |
| `osktest` | `osktest`, `osk_window` | On-screen keyboard logic and window behavior. Identify display requirements. |
| `apps/diskid` | `diskid_apm` | Keep utility and expose its partition map self-test. |
| `apps/wozutil` | `wozflux`, `woznib` | Keep utility. Preserve synthetic flux and NIB tests and independent writeback checks. |
| `iiemmu2test` | `iiemmu2test` | IIe mapping. Move together with the golden file and independent oracle in `iiemmutest`. |
| `uartbaudtest` | `uartbaudtest` | SCC and 6551 receive timing on the 14 MHz clock. |
| `vsgtest` | `vsgtest` | Frame equivalence against frozen video implementation. Separate timing measurements from equivalence. |
| `systemconfigtest` | `systemconfigtest`, `dialogpathstest`, `mountselectiontest`, `vocinputtest` | Configuration fixtures, dialog paths, mount selections and VOC input selection. |
| `gs2packtest` | `gs2packtest` | Package handling. Preserve fixtures. |
| `ssgputexttest` | `ssgputexttest` | Second Sight GPU Text instruction checks. |

| Other directory | Current interface or dependency | Coverage and remaining work |
| --- | --- | --- |
| `cycletest` | `cycletest` and `cycletest816` | Exercise 602 timing vectors and score one mismatch count per processor. |
| `tests/performance/cpuperftest` | `run-cpu-tests` and modified SNES payload | Benchmark. Preserve recipe and workload hash. Review tracked object, map and ROM separately. |
| `iiemmutest` | Deprecated main uses removed API | Preserve `iie_mmu_map.golden` and `iie_mmu_oracle.hpp`. Do not re-enable obsolete target. |
| `iigsmmutest`, `mmutest` | IIgs mapping predicates and Apple II MMU exercises | Score 113 IIgs checks and one Apple II verification. |
| `mbtest` | `w6522`, `n6522`, disabled `t6522b` | Score ten W6522 read expectations from `src/devices/mockingboard/tests.hpp`. |
| `rtctest`, `montest` | RTC transactions and monitor exercises | Score RTC BRAM readback. Monitor exercises remain manual. |
| `doc`, `speaker` | Ensoniq DOC and speaker experiments | Review audio output for deterministic sample checks. Speaker disabled in root build. |
| `ssppu`, `apps/vgatext`, `apps/vpp`, `apps/ui` | Rendering and UI programs | Review interactive fixtures for repeatable comparisons or examples. Keep helper tools distinct. |
| `mousebugtest` | SDL mouse capture reproducer | Retain manual platform procedure until reproducible. |
| `tests/system/p8hosttest` | Python driver for a full emulator | System suite, described below. |
| `test_6502`, `apps/dpp` | Older CPU and display code outside root build | Compare coverage before archival. |
| `apps/binprint`, `apps/gstrace`, `apps/iieromcsum`, `apps/ntsc1120` | Binary, trace, checksum and image comparison tools | Keep as utilities. Rendering comparisons may support visual tests. |
| `apps/nibblizer`, `apps/denibblizer` | Conversion tools disabled in root build | Review utility relevance separately. |

See [CPU reference binaries](../tests/external/README.md) for source, checksums,
build adaptations and precise success conditions. The CPU tests are included
in the normal native CTest run. The [native packages](../tests/harnesses/README.md)
cover all 18 registered cases. Cycle harnesses report failures through
both measurements and exit status. Review legacy
`src/test.cpp`, `src/test.hpp` and `utils/bcd-test.pl` for reusable vectors.

## Guest accuracy suites

Arekkusu permits redistribution of the suites provided their original
140 KB `.po` images remain intact. Preserve each release image unchanged
and use disposable copies for tests.

The local media root below is `~/src/AppleIIDisks/Tests/`. Source alongside
a disk is a candidate match until verified. No redistribution decision follows
from local availability. For diagnostics and probes distinguish a physical
machine observation from an emulator capture.

| Suite | Available material | First scoring task |
| --- | --- | --- |
| Ian Brumby IWMTest 1.0 | Bundled `iwmtest.po` with Ian Brumby’s permission, embedded system file and assembly documented in [capture notes](../tests/accuracy/iwmtest/README.md) | Automated ROM 01 runner with 67 screen-verified results. See migration fixture below. |
| Arekkusu MemState | Bundled original `MemState_260731.po`, readme and source for MEMSTATE, BANKMAP, CLRROM, INTC8ROM, MUSTBE0, SHADOW, SLOTROM and SWITCHES | [MEMSTATE](../tests/accuracy/arekkusu/memstate/README.md) automates menu item 2 on IIe Enhanced and IIgs ROM 01/03. MUSTBE0, SHADOW and BANKMAP also run on both IIgs profiles. DASM reproduced all eight disk binaries byte for byte. SWITCHES, CLRROM, SLOTROM and INTC8ROM capture unscored tables on all three machines. |
| [Arekkusu VidModes](../tests/accuracy/arekkusu/vidmodes/README.md) | Original VidModes_260421.po, supplied assembly and 32 exported Applesoft listings | BEAMPOS and IRQTEST produce 31 checks across three machines. Six other programs have unscored captures. CALIBRATE VPR runs on the II Plus. SWITCHES, VIDMODES and VIDSYNC also cover the II Plus. The verification script documents the IRQTEST source difference. |
| Arekkusu IRQ | Local `irqtest.po`, ignored `testdev/irqtest/` with two images and `src/IRQTEST.S`. See [IRQ timing](../Docs/IRQTiming.md). | The VidModes release above covers both timer tests. Keep standalone revisions separate until identified. |
| [Arekkusu CPU](../tests/accuracy/arekkusu/cputest/README.md) | Original 260818 release, BASIC and assembly | Five CPU modes on both IIgs ROMs. The verifier documents the source discrepancy. |
| [FloatBus](../tests/accuracy/floatbus/README.md) | Original 260630 disk and matching assembly | Score sanity and nine II Plus/IIe or eleven IIgs mode verdicts. Keep the earlier work disks local. |
| [6502IRQ](../tests/compatibility/IRQ.md) | Private apple2validation media with verified binaries | Check the interrupt count on IIe Enhanced and both IIgs ROMs. |
| [Mockingboard audit](../tests/compatibility/devices/README.md) | Private v1.58 disk | Slot 4 quick audit with one aggregate verdict. Tone checks remain manual. |
| [Memory diagnostics](../tests/compatibility/memory/NOTES.md) | Apple II Audit 1.07, MMUPROBE2 and truegs 2021.07.29 | Score four audit results and truegs counters. Preserve MMU1 packets for hardware review. |
| [Built-in diagnostics](../tests/accuracy/rom-selftest/README.md) | IIe Enhanced and IIgs ROM 01 and 03 | One terminal diagnostic result per profile. |
| [Apple diagnostics](../tests/compatibility/memory/NOTES.md) | Private II Plus 652-0334 and IIgs Diagnostic 3.1 | RAM and ROM tests on II Plus. MMU/IOU, ROM, speed and serial tests on IIgs. |

### IWMTest migration fixture

The [collector](../tests/accuracy/iwmtest/run.py) boots ROM 01 and drives both
media changes. The [importer](../tests/accuracy/iwmtest/import_history.py)
verified all 469 original observations against the result screens and CSV.
The table reports changes in individual verdicts.

| Original run | Passed / 67 | Newly passing | Regressed |
| --- | ---: | ---: | ---: |
| 20261217-01 | 33 | — | — |
| 20261217-02 | 42 | 9 | 0 |
| 20261217-03 | 53 | 11 | 0 |
| 20261217-04 | 55 | 2 | 0 |
| 20261217-05 | 59 | 4 | 0 |
| 20261217-06 | 59 | 0 | 0 |
| 20261218-01 | 61 | 2 | 0 |

The results repository holds the records and original build notes. Raw
captures and research are archived locally in `../gssquared-research/IWMTest`.
The [fixture](../tests/accuracy/iwmtest/fixtures/) retains the last capture
for offline verification. A fresh run with a writable boot copy matched all
67 measurements, including six failures. The choice of 3.5-inch blank did
not affect the comparison. Two earlier read-only boot trials scored 59/67
because the SWIM checks could sense S6D1 write protection.

#### Input collisions

The Brumby disk SHA-256 is
`cf267c706502d8957ec7ec2b8ee6bcc242ab19582be1bc6633cfe455f2d57789`.
The local media root matches. The following prefixes distinguish local copies
during inventory only. Resolve full digests in manifests.

| Relative location | SHA-256 prefix |
| --- | --- |
| `testdev/iwmtest/iwmtest.po` | `49d4f308a3f6` |
| `testdev/selftests/iwm/iwmtest.po` | `1a947cd1bebc` |
| Media root `irqtest.po` | `398d333cb2ab` |
| `testdev/irqtest/IRQTest_251229.po` | `34fa53de08fb` |
| `testdev/irqtest/irqtest.po` | `2821ebc323d3` |

## System, protocol and compatibility work

| Entry point | Existing coverage | Migration |
| --- | --- | --- |
| [debug-smoke](../tests/system/debug-smoke/README.md) | Python runner on enhanced IIe and IIgs ROM 01 | Live HELLO, platform ID, PING and clean QUIT. |
| [boot-storage](../tests/system/boot-storage/README.md) | Enhanced IIe boot, slot 7 block persistence and cold reset | Automated with disposable media. Use `--repeat` for independent attempts. |
| [p8hosttest](../tests/system/p8hosttest/README.md) | macOS ProDOS Host FST on enhanced IIe and IIgs, conflict, writable and Filer cases | The [private host runner](../tests/compatibility/host/README.md) reuses the CLI fixtures and assertions. |
| [issue125](../tests/system/issue125/README.md) | Finder polling after ProDOS 8 on ROM 01, local Bellina image | Both the stock disk and ReadOnly-disabled control must return to normal IWM activity after BYE. Keep bisection separate from regression scoring. |
| [Python examples](../clients/python/examples/) | `test_breakpoints.py`, `test_load_mem.py`, `test_regs_findmem.py`, `test_media_mount.py`, `test_video_text.py` | The [debug suite](../tests/system/debug-smoke/NOTES.md) manages setup, prerequisites and teardown. |
| Same examples | `test_applemouseiii_in4.py`, `test_bazfast.py`, `test_ensoniq_debug.py`, `test_iigs_layouts.py`, `test_mouse_event.py`, `test_thunderclock.py` | Record device and platform requirements. Separate protocol checks from guest accuracy claims. |
| [Frame tests](../clients/python/tests/test_frame.py) | Python client protocol framing | Keep as client tests. Run before relying on automation. |
| [Floppy regression procedures](../Docs/FloppyTests.md) | Local sibling `gs2_floppy_test_suite/` includes manifest, Python drivers, observations and reporting | The [private runner](../tests/compatibility/floppy/NOTES.md) uses the stock executable. Keep instrumented GS2FloppyLab writeback separate. |

The floppy suite covers 45 WOZ boots, secondary media swaps, Beach-Head II,
flux ProDOS, Alien Mind, Tomahawk, F-15 variants, Galactic Wars, Rescue
Raiders, Locksmith, Copy II Plus and format benchmarks. Preserve its per-image
milestones and private media lookup. Use the stock debugger with `save=True` on disposable destinations.
Do not infer persistence from a successful guest write.

Other compatibility candidates from Tests.md include Textfunk, Sather 3.10B,
Crazy Cycles, CCII and XMAS Demo. Define frame or timing references before
automatic scoring. The A2osX, Kernkompetenz and SenseiPlay debug examples
are investigation scripts to review for repeatable scenarios.

## Remaining development material

All 25 tracked files from six `testdev/` directories moved below. The original
ignored files remain local. Keep source, media and captures distinguishable.

| Location | Proposed handling |
| --- | --- |
| `tests/accuracy/adbtest`, `tests/accuracy/iwmprobe` | Maintained guest probes. Preserve assembly and build instructions. Distinguish the native ADB harness and Brumby IWMTest. |
| `tests/system/issue125` | System driver above, plus shift probe and Python tests. |
| `examples/gputest`, `examples/hosttext`, `examples/masks` | Second Sight demos and CRT photography targets. Prefer examples or manual references until expected output is defined. |
| `tests/accuracy/tcp_rdtime`, `tests/accuracy/audio_lores_1` | Review assembly, binary, output and LEMONADE dump for reproducible expectations. Preserve provenance. |
| Local `testdev/indextest`, `gsmmu`, `issue94`, `selftests/test6`, `ensoniq` | Review 24 index-register checks, shadowing, VIA IRQ, self-test and sound disk respectively. Recover build and scoring rules. |
| Local `testdev/gputext`, `rgb2test`, `ss80`, `ssgputext` | Review for examples alongside tracked demos. |
| Local `testdev/bcd`, `clocking`, `gsclock`, `disk2`, `nybble35`, `mb`, `synth` | Inspect for unique vectors, measurements and expected values before archiving experiments. |
| Local audio, speaker, sound effects, graphics, input, SDL and timing experiments | Archive working material separately. Check for unique fixtures before discarding generated artifacts. |
