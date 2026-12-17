"""Regenerate the per-check history from Brumby's v1.0 captures."""
import csv
from pathlib import Path

root = Path(__file__).resolve().parent
names = (root / 'checks.txt').read_text().splitlines()
runs = sorted(p.parent for p in (root / 'history').glob('*/results.bin'))
tables = (runs[0] / 'tables.bin').read_bytes()
valid, low, high = tables[:180], tables[180:360], tables[360:]
indices = [i for i, x in enumerate(valid) if x]
assert len(high) == 180 and len(names) == len(indices) == 67
groups = [f'Status {x:02X}' for x in range(16)] + ['Write', 'Read', 'Command 08', 'Command 0D']
lines = ['# IWMTest v1.0 · Apple IIgs', '',
         'Each check uses the inclusive limits from the running program. Values are hexadecimal.',
         'Timing measurements use the suite’s own counters. A failure means the byte fell outside the limits.',
         '', '[Run instructions](README.md) · [CSV](results.csv)', '',
         '## Baseline · 2026-12-17 · ROM 01', '',
         'All 67 verdicts match the results screen. Three groups account for 21 of the 34 failures.',
         'Each of these 21 measurements returned $FF.', '',
         '| Check | Failures | Expected |', '|---|---:|---|',
         '| Status 04 · Step timing | 9/9 | $01–$04 |',
         '| Status 0E · Tachometer with motor running | 8/8 | Track-dependent ranges below |',
         '| Status 08 · Motor-off timer | 4/4 | $66 or $1D depending on mode |',
         '', 'The other 13 failures cover track zero, readiness, ejection reset, drive sensing, writing and Command 08.',
         'All three write checks failed. Each of the four Command 08 mismatches differs by bit 7 alone.',
         '', '## Run history', '', '| Run | Passed | Failed | Evidence |', '|---|---:|---:|---|']
history = {i: [] for i in indices}
with (root / 'results.csv').open('w', newline='') as f:
    writer = csv.writer(f, lineterminator='\n')
    writer.writerow(['run','check','description','address','low','high','actual','result'])
    for run in runs:
        assert (run / 'tables.bin').read_bytes() == tables
        data = (run / 'results.bin').read_bytes()
        assert len(data) == 180
        screen = (run / 'complete.txt').read_text().splitlines()
        for i in range(180):
            group, column = divmod(i, 9)
            mark = screen[10 + group % 10][19 + 40 * (group // 10) + 2 * column]
            allowed = ' ' if not valid[i] else ('DE' if low[i] <= data[i] <= high[i] else 'X\x18')
            if mark not in allowed:
                raise ValueError(f'{run.name} screen differs at slot {i}')
        passed = 0
        for i, desc in zip(indices, names):
            ok = low[i] <= data[i] <= high[i]
            passed += ok
            verdict = 'Pass' if ok else 'FAIL'
            label = f'{groups[i//9]} · {i%9+1}'
            writer.writerow([run.name,label,desc,*[f'${n:02X}' for n in (0x337b+i,low[i],high[i],data[i])],verdict])
            history[i].append(f'| {run.name} | ${data[i]:02X} | {verdict} |')
        path = 'history/' + run.name
        lines.append(f'| {run.name} | {passed} | {67-passed} | [Screen]({path}/complete.txt) · [Array]({path}/results.bin) · [Build]({path}/build.txt) |')
lines += ['', '## Latest failures', '']
for i, desc in zip(indices,names):
    if not low[i] <= data[i] <= high[i]:
        lines.append(f'- [{groups[i//9]} · {i%9+1}](#check-{i}) — {desc}')
for i, desc in zip(indices,names):
    expected = f'${low[i]:02X}' + (f'–${high[i]:02X}' if low[i]!=high[i] else '')
    lines += ['', f'<a id="check-{i}"></a>', '', f'### {groups[i//9]} · {i%9+1} — {desc}', '',
              f'Expected {expected} at ${0x337b+i:04X}.', '', '| Run | GSSquared | Result |', '|---|---:|---|', *history[i]]
(root/'Report.md').write_text('\n'.join(lines)+'\n')
