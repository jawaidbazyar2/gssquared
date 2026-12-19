# IWMTest v1.0 · Apple IIgs

Each check uses the inclusive limits from the running program. Values are hexadecimal.
Timing measurements use the suite’s own counters. A failure means the byte fell outside the limits.

[Run instructions](README.md) · [CSV](results.csv)

## Baseline · 2026-12-17 · ROM 01

All 67 verdicts match the results screen. Three groups account for 21 of the 34 failures.
Each of these 21 measurements returned $FF.

| Check | Failures | Expected |
|---|---:|---|
| Status 04 · Step timing | 9/9 | $01–$04 |
| Status 0E · Tachometer with motor running | 8/8 | Track-dependent ranges below |
| Status 08 · Motor-off timer | 4/4 | $66 or $1D depending on mode |

The other 13 failures cover track zero, readiness, ejection reset, drive sensing, writing and Command 08.
All three write checks failed. Each of the four Command 08 mismatches differs by bit 7 alone.

## Run history

| Run | Passed | Failed | Evidence |
|---|---:|---:|---|
| 20261217-01 | 33 | 34 | [Screen](history/20261217-01/complete.txt) · [Array](history/20261217-01/results.bin) · [Build](history/20261217-01/build.txt) |
| 20261217-02 | 42 | 25 | [Screen](history/20261217-02/complete.txt) · [Array](history/20261217-02/results.bin) · [Build](history/20261217-02/build.txt) |
| 20261217-03 | 53 | 14 | [Screen](history/20261217-03/complete.txt) · [Array](history/20261217-03/results.bin) · [Build](history/20261217-03/build.txt) |
| 20261217-04 | 55 | 12 | [Screen](history/20261217-04/complete.txt) · [Array](history/20261217-04/results.bin) · [Build](history/20261217-04/build.txt) |
| 20261217-05 | 59 | 8 | [Screen](history/20261217-05/complete.txt) · [Array](history/20261217-05/results.bin) · [Build](history/20261217-05/build.txt) |
| 20261217-06 | 59 | 8 | [Screen](history/20261217-06/complete.txt) · [Array](history/20261217-06/results.bin) · [Build](history/20261217-06/build.txt) |
| 20261218-01 | 61 | 6 | [Screen](history/20261218-01/complete.txt) · [Array](history/20261218-01/results.bin) · [Build](history/20261218-01/build.txt) |

## Latest failures

- [Status 08 · 3](#check-74) — One second motor off timer measurement
- [Status 08 · 4](#check-75) — One second timer + latch
- [Status 08 · 5](#check-76) — One second timer + async handshake
- [Status 08 · 6](#check-77) — One second timer + 2us bit cell
- [Status 0D · 1](#check-117) — Check /DRVIN
- [Status 0F · 1](#check-135) — Check if a drive is installed (SWIM only)

<a id="check-0"></a>

### Status 00 · 1 — Direction inward after setting

Expected $00 at $337B.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-1"></a>

### Status 00 · 2 — Direction inward after seek to Track 80

Expected $00 at $337C.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-2"></a>

### Status 00 · 3 — Direction inward after seek past Track 80

Expected $00 at $337D.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-3"></a>

### Status 00 · 4 — Direction outward after setting

Expected $80 at $337E.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-4"></a>

### Status 00 · 5 — Direction outward after seek to Track 0

Expected $80 at $337F.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-5"></a>

### Status 00 · 6 — Direction outward after seek past Track 0

Expected $80 at $3380.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-6"></a>

### Status 00 · 7 — Direction persists after motor off/on

Expected $A0 at $3381.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $A0 | Pass |
| 20261217-02 | $A0 | Pass |
| 20261217-03 | $A0 | Pass |
| 20261217-04 | $A0 | Pass |
| 20261217-05 | $A0 | Pass |
| 20261217-06 | $A0 | Pass |
| 20261218-01 | $A0 | Pass |

<a id="check-7"></a>

### Status 00 · 8 — Direction persists after enable off/on

Expected $80 at $3382.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-18"></a>

### Status 02 · 1 — Disk detected in drive before motor on

Expected $00 at $338D.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-19"></a>

### Status 02 · 2 — Disk detected in drive after motor on

Expected $00 at $338E.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-20"></a>

### Status 02 · 3 — Drive detects empty after disk ejected

Expected $80 at $338F.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-36"></a>

### Status 04 · 1 — Time to seek from track 3 to 4

Expected $01–$04 at $339F.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-37"></a>

### Status 04 · 2 — Time to seek from track 11 to 12

Expected $01–$04 at $33A0.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-38"></a>

### Status 04 · 3 — Time to seek from track 19 to 20

Expected $01–$04 at $33A1.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-39"></a>

### Status 04 · 4 — Time to seek from track 27 to 28

Expected $01–$04 at $33A2.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-40"></a>

### Status 04 · 5 — Time to seek from track 35 to 36

Expected $01–$04 at $33A3.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-41"></a>

### Status 04 · 6 — Time to seek from track 43 to 44

Expected $01–$04 at $33A4.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-42"></a>

### Status 04 · 7 — Time to seek from track 51 to 52

Expected $01–$04 at $33A5.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-43"></a>

### Status 04 · 8 — Time to seek from track 63 to 64

Expected $01–$04 at $33A6.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-44"></a>

### Status 04 · 9 — Time to seek from track 75 to 76

Expected $01–$04 at $33A7.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $02 | Pass |
| 20261217-04 | $02 | Pass |
| 20261217-05 | $02 | Pass |
| 20261217-06 | $02 | Pass |
| 20261218-01 | $02 | Pass |

<a id="check-45"></a>

### Status 05 · 1 — Check for high density drive (SWIM only)

Expected $00 at $33A8.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-54"></a>

### Status 06 · 1 — Disk write protect detected before motor on

Expected $00 at $33B1.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-55"></a>

### Status 06 · 2 — Disk write protect detected after motor on

Expected $00 at $33B2.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-56"></a>

### Status 06 · 3 — Disk write enabled after insertion

Expected $80 at $33B3.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-63"></a>

### Status 07 · 1 — Check if MFM mode enabled (SWIM only)

Expected $00 at $33BA.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-72"></a>

### Status 08 · 1 — Time from motor on to status reporting on

Expected $00 at $33C3.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-73"></a>

### Status 08 · 2 — Time from motor off to status reporting off

Expected $00 at $33C4.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-74"></a>

### Status 08 · 3 — One second motor off timer measurement

Expected $66 at $33C5.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $FF | FAIL |
| 20261217-04 | $FF | FAIL |
| 20261217-05 | $FF | FAIL |
| 20261217-06 | $FF | FAIL |
| 20261218-01 | $FF | FAIL |

<a id="check-75"></a>

### Status 08 · 4 — One second timer + latch

Expected $1D at $33C6.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $FF | FAIL |
| 20261217-04 | $FF | FAIL |
| 20261217-05 | $FF | FAIL |
| 20261217-06 | $35 | FAIL |
| 20261218-01 | $35 | FAIL |

<a id="check-76"></a>

### Status 08 · 5 — One second timer + async handshake

Expected $66 at $33C7.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $FF | FAIL |
| 20261217-04 | $FF | FAIL |
| 20261217-05 | $FF | FAIL |
| 20261217-06 | $FF | FAIL |
| 20261218-01 | $FF | FAIL |

<a id="check-77"></a>

### Status 08 · 6 — One second timer + 2us bit cell

Expected $66 at $33C8.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $FF | FAIL |
| 20261217-03 | $FF | FAIL |
| 20261217-04 | $FF | FAIL |
| 20261217-05 | $FF | FAIL |
| 20261217-06 | $FF | FAIL |
| 20261218-01 | $FF | FAIL |

<a id="check-81"></a>

### Status 09 · 1 — Drive detected as double-sided

Expected $80 at $33CC.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-90"></a>

### Status 0A · 1 — Number of tracks seeked initially

Expected $00–$50 at $33D5.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-91"></a>

### Status 0A · 2 — Sensing Track 0 initially

Expected $00 at $33D6.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-92"></a>

### Status 0A · 3 — Not sensing Track 0 when on Track 80

Expected $80 at $33D7.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-93"></a>

### Status 0A · 4 — Not sensing Track 0 after direction change

Expected $80 at $33D8.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-94"></a>

### Status 0A · 5 — Number of tracks seeked from Track 80 to 0

Expected $4F at $33D9.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $4F | Pass |
| 20261217-02 | $4F | Pass |
| 20261217-03 | $4F | Pass |
| 20261217-04 | $4F | Pass |
| 20261217-05 | $4F | Pass |
| 20261217-06 | $4F | Pass |
| 20261218-01 | $4F | Pass |

<a id="check-95"></a>

### Status 0A · 6 — Sensing Track 0 when on Track 0

Expected $00 at $33DA.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | Pass |
| 20261217-02 | $00 | Pass |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-96"></a>

### Status 0A · 7 — Time to report Track 0 after seek

Expected $01 at $33DB.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | FAIL |
| 20261217-02 | $00 | FAIL |
| 20261217-03 | $01 | Pass |
| 20261217-04 | $01 | Pass |
| 20261217-05 | $01 | Pass |
| 20261217-06 | $01 | Pass |
| 20261218-01 | $01 | Pass |

<a id="check-99"></a>

### Status 0B · 1 — Time from cold motor on to ready

Expected $32–$38 at $33DE.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $02 | FAIL |
| 20261217-02 | $01 | FAIL |
| 20261217-03 | $01 | FAIL |
| 20261217-04 | $35 | Pass |
| 20261217-05 | $35 | Pass |
| 20261217-06 | $35 | Pass |
| 20261218-01 | $35 | Pass |

<a id="check-100"></a>

### Status 0B · 2 — Time from hot motor on to ready

Expected $13–$19 at $33DF.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $02 | FAIL |
| 20261217-02 | $01 | FAIL |
| 20261217-03 | $01 | FAIL |
| 20261217-04 | $16 | Pass |
| 20261217-05 | $16 | Pass |
| 20261217-06 | $16 | Pass |
| 20261218-01 | $16 | Pass |

<a id="check-108"></a>

### Status 0C · 1 — Drive reports ejection after disk ejected

Expected $80 at $33E7.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-109"></a>

### Status 0C · 2 — Ejection status remains latched until reset

Expected $80 at $33E8.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-110"></a>

### Status 0C · 3 — Ejection status changes after reset

Expected $00 at $33E9.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | FAIL |
| 20261217-02 | $80 | FAIL |
| 20261217-03 | $00 | Pass |
| 20261217-04 | $00 | Pass |
| 20261217-05 | $00 | Pass |
| 20261217-06 | $00 | Pass |
| 20261218-01 | $00 | Pass |

<a id="check-117"></a>

### Status 0D · 1 — Check /DRVIN

Expected $00 at $33F0.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | FAIL |
| 20261217-02 | $80 | FAIL |
| 20261217-03 | $80 | FAIL |
| 20261217-04 | $80 | FAIL |
| 20261217-05 | $80 | FAIL |
| 20261217-06 | $80 | FAIL |
| 20261218-01 | $80 | FAIL |

<a id="check-126"></a>

### Status 0E · 1 — Tachometer period when motor off

Expected $FF at $33F9.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | Pass |
| 20261217-02 | $FF | Pass |
| 20261217-03 | $FF | Pass |
| 20261217-04 | $FF | Pass |
| 20261217-05 | $FF | Pass |
| 20261217-06 | $FF | Pass |
| 20261218-01 | $FF | Pass |

<a id="check-127"></a>

### Status 0E · 2 — Tachometer period for track 4

Expected $3E–$44 at $33FA.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $40 | Pass |
| 20261217-03 | $41 | Pass |
| 20261217-04 | $41 | Pass |
| 20261217-05 | $41 | Pass |
| 20261217-06 | $41 | Pass |
| 20261218-01 | $41 | Pass |

<a id="check-128"></a>

### Status 0E · 3 — Tachometer period for track 20

Expected $38–$3E at $33FB.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $3B | Pass |
| 20261217-03 | $3C | Pass |
| 20261217-04 | $3C | Pass |
| 20261217-05 | $3C | Pass |
| 20261217-06 | $3C | Pass |
| 20261218-01 | $3C | Pass |

<a id="check-129"></a>

### Status 0E · 4 — Tachometer period for track 28

Expected $38–$3E at $33FC.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $3B | Pass |
| 20261217-03 | $3B | Pass |
| 20261217-04 | $3B | Pass |
| 20261217-05 | $3B | Pass |
| 20261217-06 | $3B | Pass |
| 20261218-01 | $3B | Pass |

<a id="check-130"></a>

### Status 0E · 5 — Tachometer period for track 36

Expected $33–$38 at $33FD.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $36 | Pass |
| 20261217-03 | $36 | Pass |
| 20261217-04 | $36 | Pass |
| 20261217-05 | $36 | Pass |
| 20261217-06 | $36 | Pass |
| 20261218-01 | $36 | Pass |

<a id="check-131"></a>

### Status 0E · 6 — Tachometer period for track 44

Expected $33–$38 at $33FE.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $36 | Pass |
| 20261217-03 | $36 | Pass |
| 20261217-04 | $36 | Pass |
| 20261217-05 | $36 | Pass |
| 20261217-06 | $36 | Pass |
| 20261218-01 | $36 | Pass |

<a id="check-132"></a>

### Status 0E · 7 — Tachometer period for track 52

Expected $2E–$33 at $33FF.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $30 | Pass |
| 20261217-03 | $30 | Pass |
| 20261217-04 | $30 | Pass |
| 20261217-05 | $30 | Pass |
| 20261217-06 | $30 | Pass |
| 20261218-01 | $30 | Pass |

<a id="check-133"></a>

### Status 0E · 8 — Tachometer period for track 64

Expected $28–$2E at $3400.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $2B | Pass |
| 20261217-03 | $2B | Pass |
| 20261217-04 | $2B | Pass |
| 20261217-05 | $2B | Pass |
| 20261217-06 | $2B | Pass |
| 20261218-01 | $2B | Pass |

<a id="check-134"></a>

### Status 0E · 9 — Tachometer period for track 76

Expected $28–$2E at $3401.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $FF | FAIL |
| 20261217-02 | $2B | Pass |
| 20261217-03 | $2B | Pass |
| 20261217-04 | $2B | Pass |
| 20261217-05 | $2B | Pass |
| 20261217-06 | $2B | Pass |
| 20261218-01 | $2B | Pass |

<a id="check-135"></a>

### Status 0F · 1 — Check if a drive is installed (SWIM only)

Expected $00 at $3402.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | FAIL |
| 20261217-02 | $80 | FAIL |
| 20261217-03 | $80 | FAIL |
| 20261217-04 | $80 | FAIL |
| 20261217-05 | $80 | FAIL |
| 20261217-06 | $80 | FAIL |
| 20261218-01 | $80 | FAIL |

<a id="check-144"></a>

### Write · 1 — Busy time after writing byte

Expected $01–$02 at $340B.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $03 | FAIL |
| 20261217-02 | $01 | Pass |
| 20261217-03 | $01 | Pass |
| 20261217-04 | $01 | Pass |
| 20261217-05 | $01 | Pass |
| 20261217-06 | $01 | Pass |
| 20261218-01 | $01 | Pass |

<a id="check-145"></a>

### Write · 2 — No under-run after writing byte

Expected $FF at $340C.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $C0 | FAIL |
| 20261217-02 | $C0 | FAIL |
| 20261217-03 | $C0 | FAIL |
| 20261217-04 | $C0 | FAIL |
| 20261217-05 | $C0 | FAIL |
| 20261217-06 | $C0 | FAIL |
| 20261218-01 | $FF | Pass |

<a id="check-146"></a>

### Write · 3 — Under-run after writing byte

Expected $3F at $340D.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $C0 | FAIL |
| 20261217-02 | $C0 | FAIL |
| 20261217-03 | $C0 | FAIL |
| 20261217-04 | $C0 | FAIL |
| 20261217-05 | $C0 | FAIL |
| 20261217-06 | $C0 | FAIL |
| 20261218-01 | $3F | Pass |

<a id="check-162"></a>

### Command 08 · 1 — Turn motor on - motor should report on

Expected $20 at $341D.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $20 | Pass |
| 20261217-02 | $20 | Pass |
| 20261217-03 | $20 | Pass |
| 20261217-04 | $20 | Pass |
| 20261217-05 | $20 | Pass |
| 20261217-06 | $20 | Pass |
| 20261218-01 | $20 | Pass |

<a id="check-163"></a>

### Command 08 · 2 — Turn ENABLE off - motor should report off

Expected $80 at $341E.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | FAIL |
| 20261217-02 | $00 | FAIL |
| 20261217-03 | $00 | FAIL |
| 20261217-04 | $00 | FAIL |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-164"></a>

### Command 08 · 3 — Turn ENABLE on - motor should report on

Expected $20 at $341F.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $20 | Pass |
| 20261217-02 | $20 | Pass |
| 20261217-03 | $20 | Pass |
| 20261217-04 | $20 | Pass |
| 20261217-05 | $20 | Pass |
| 20261217-06 | $20 | Pass |
| 20261218-01 | $20 | Pass |

<a id="check-165"></a>

### Command 08 · 4 — Select drive 2 - motor should report off

Expected $A0 at $3420.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $A0 | Pass |
| 20261217-02 | $A0 | Pass |
| 20261217-03 | $A0 | Pass |
| 20261217-04 | $A0 | Pass |
| 20261217-05 | $A0 | Pass |
| 20261217-06 | $A0 | Pass |
| 20261218-01 | $A0 | Pass |

<a id="check-166"></a>

### Command 08 · 5 — Select drive 1 - motor should report off

Expected $A0 at $3421.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $20 | FAIL |
| 20261217-02 | $20 | FAIL |
| 20261217-03 | $20 | FAIL |
| 20261217-04 | $20 | FAIL |
| 20261217-05 | $A0 | Pass |
| 20261217-06 | $A0 | Pass |
| 20261218-01 | $A0 | Pass |

<a id="check-167"></a>

### Command 08 · 6 — DISKREG bit 6 off with ENABLE off

Expected $80 at $3422.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $80 | Pass |
| 20261217-02 | $80 | Pass |
| 20261217-03 | $80 | Pass |
| 20261217-04 | $80 | Pass |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-168"></a>

### Command 08 · 7 — DISKREG bit 6 on with ENABLE off

Expected $80 at $3423.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $00 | FAIL |
| 20261217-02 | $00 | FAIL |
| 20261217-03 | $00 | FAIL |
| 20261217-04 | $00 | FAIL |
| 20261217-05 | $80 | Pass |
| 20261217-06 | $80 | Pass |
| 20261218-01 | $80 | Pass |

<a id="check-169"></a>

### Command 08 · 8 — DISKREG bit 6 off with ENABLE on

Expected $B0 at $3424.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $B0 | Pass |
| 20261217-02 | $B0 | Pass |
| 20261217-03 | $B0 | Pass |
| 20261217-04 | $B0 | Pass |
| 20261217-05 | $B0 | Pass |
| 20261217-06 | $B0 | Pass |
| 20261218-01 | $B0 | Pass |

<a id="check-170"></a>

### Command 08 · 9 — DISKREG bit 6 on with ENABLE on

Expected $A0 at $3425.

| Run | GSSquared | Result |
|---|---:|---|
| 20261217-01 | $20 | FAIL |
| 20261217-02 | $20 | FAIL |
| 20261217-03 | $20 | FAIL |
| 20261217-04 | $20 | FAIL |
| 20261217-05 | $A0 | Pass |
| 20261217-06 | $A0 | Pass |
| 20261218-01 | $A0 | Pass |
