# Private memory and diagnostic tests

Run from the repository root with `python3 tests/compatibility/run.py ID`.
The JSON packages name private files relative to the directory containing
the checkout. An alternate directory of SHA-256-named inputs also works
with `--media-dir`. Every mounted image is a disposable copy. The CPU
timing suite runs separately via [cpu-cycles](../../accuracy/arekkusu/cputest/README.md).
The [6502IRQ test](../IRQ.md) uses this same private runner.

| ID | Profiles | Measurements |
| --- | --- | --- |
| truegs-check | ROM 01 and 03 | The quick-mode TN201 and LINEAR rows each contribute one check. Parse hexadecimal counters after the result appears and verify both totals. |
| a2audit | Enhanced IIe | Score the four reported language-card, auxiliary and switch checks before the interactive prompt. |
| mmuprobe | ROM 01 and 03 | Launch the diagnostic in Finder and preserve the rendered screen and CRC-checked MMU1 packet for comparison. Unscored. |
| gs-diag | ROM 01 and 03 | Select MMU/IOU, ROM and System Speed/Interrupts in order. Record a reported failure, any observed earlier tests that advanced successfully, and skip any later tests the guest did not reach. |
| plus-diag | II Plus | Run the motherboard RAM test. Record inverse chip labels on text page two and the separate E2 language-card message. |
| gs-serial-internal | ROM 01 and 03 | Run only Serial Internal Test from the Serial Ports submenu. |
| gs-serial-crystal | ROM 01 and 03 | Run only Serial Crystal Test. Each serial test boots independently so failure of one cannot hide the other. |
| plus-rom | II Plus | Capture the six transient ROM messages for Applesoft D0 through F0 and the Autostart Monitor. Only an observed NO ERRORS ENCOUNTERED message counts as success. |

See [guest keyboard diagnostics](KEYBOARD.md) for the II Plus key grid
and the IIgs ADB keyboard checks.

## Scope and remaining work

The truegs quick run covers one Tech Note trial and 56 linearization
trials. The separate comprehensive runner is described below.
The audit disk identifies itself as Apple II Audit 1.07 on boot. Its
filesystem was not recognized by CiderPress II. The interactive section
has no automated judgments.

The external IIgs serial loopback test is deferred. Its two internal
checks run independently. Mouse, paddle, tape, color, disk port and
sound diagnostics still need peripheral setup or operator observations. A failed-ROM screen from the
dealer software has yet to be characterized, so an unexpected message
remains unresolved and cannot score a pass. The RAM test takes about two
minutes. Changing screen patterns during RAM testing are normal.

## Opt-in TrueGS comprehensive mode

Run one profile at a time. Neither general test selection includes this job.

```sh
python3 tests/compatibility/memory/full.py truegs-full --platform 5
python3 tests/compatibility/memory/full.py truegs-full --platform 6
```

The disk's TEST.SYSTEM waits for a key after the quick results. It then
sets $20CC–$20CD and starts a new run. The runner presses Space and verifies
the comprehensive banner. LINEAR starts at $2000 and iterates until $A000
exclusive. One trial for each of these 32,768 addresses means a run may
take several hours. The limit is eight hours per profile. The collector
records progress every 2,048 trials and requires complete hexadecimal
counters and a final guest result before scoring. It retains the quick
screenshot but scores only the comprehensive results.

Use `truegs-check` for routine runs. It stops after the first quick result.
The optional comprehensive run reached the final screen on ROM 01 and
ROM 03 on 2026-12-22. Each reported 32,768 LINEAR passes, one TN201 pass
and zero failures.

## MMU1 evidence

The supplied GS/OS volume boots from slot 7. Insert accelerates only
startup. The collector releases it before launching MMUPROBE from the
slot 5 volume. The collector checks the Finder icon and label before
double-clicking. An unrecognized desktop times out. The program takes
over memory and ends in a branch to itself after rendering. The collector
reads the packet at $05:8000 and verifies its length, ROM identity and CRC32.
It preserves status flags, including a partial or anomalous result.

The executable extracted from MMUPROBE2.po matches the handoff's
`program/MMUPROBE#B30000` byte for byte (SHA-256
`c9cb45c3df420b10b539636f6e2339b97ad032df1937b0bbc718e3012feb41ee`).
The complete disk images differ. The optional comparison tool uses
the SHA-256-pinned MMU1 decoder in the local specialist handoff and
compares matching ROM revisions by section.

```sh
python3 tests/compatibility/memory/compare_mmu.py ../gssquared-testresults/runs/RUN-ID.json
```

The handoff contains emulator reference packets. Its original-machine
photograph lacks a complete checksum-verified packet. The displayed
difference counts have no pass/fail meaning. Automatic hardware scoring
remains deferred pending the physical-machine reference project.
