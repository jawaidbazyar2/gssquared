# Private IIgs peripheral observations

Use `python3 tests/compatibility/run.py adb-srq iwm-sense iwm-write` from
the project root, optionally selecting `--platform 5` or `--platform 6`.
Each case uses a clean emulator with isolated media. These packages use
locally built media under `tests/accuracy`. A matching file can also be
supplied under its full SHA-256 name with `--media-dir`. Keep the source
disk images local. The manifest hashes identify the tested builds.
Rebuilding a disk can change its digest even when its program is unchanged.

- **adb-srq** boots [ADBTEST](../../accuracy/adbtest/adbtest.s) from
  `adbtest.po` on slot 7 and starts the guest program through BASIC.
  It captures the status table before input, after A, B and 1, and after
  Escape. Compare the KEY, WAS, NOW and MOD rows and SRQ status counters.
- **iwm-sense** boots a writable copy of `iwmprobe.po` in slot 6 with a
  protected blank in S5D1 and a blank in S5D2. It captures the initial
  SENSE and timer report. The optional W/P paths are left untouched.
- **iwm-write** boots `iwmwrite800.hdv` on slot 7, ejects the protected
  S5D1, mounts a freshly generated disposable copy of a blank image and
  confirms the destructive probe only after the mount succeeds. It
  captures the warning and final handshake report.

For builds and interpretation see the [ADBTEST Makefile](../../accuracy/adbtest/Makefile)
and [IWM probe notes](../../accuracy/iwmprobe/README.md). These records are
unscored pending reference measurements. Completing the guest's report does
not certify hardware behavior.

## Tom Charlesworth's mb-audit

Run `python3 tests/compatibility/run.py mb-audit`. The private 140 KB
`AppleIIDisks/mb-audit-v1.58.po` is copied into a fresh workspace and
mounted read-only in slot 6. This profile uses the enhanced IIe with the
single default Mockingboard in slot 4. It selects quick mode (A), sends a
warm reset at the slot 4 prompt, then exits manual tone testing with Escape.
Tone quality, soak mode, speech demos and dual-card configurations are outside
this verdict.

The guest stops at its first failed test, so one aggregate check uses the
explicit failure or final pass text. A partial run receives no pass. Review
the captured text and screenshots for component details and warnings.
The private disk's MBA is 17,493 bytes, SHA-256
`e9d6df03808f85682656de461161942b91eff4173ce11673cdcfc1b85cad8619`.
The sibling source identifies itself as v1.58A and its local build is 17,541
bytes. The runner uses the v1.58 disk's own messages without assuming binary
offsets from that later listing.
