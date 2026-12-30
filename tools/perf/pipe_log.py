#!/usr/bin/env python3
"""Конвеєр кадрів (D-92) за журналом консолі: python3 -I tools/perf/pipe_log.py ЖУРНАЛ [F0 F1]

На вікно з 60 кадрів: fps, ee_avg / ee_max (мс), ahead — показів, призначених наперед, miss — пропущених vsync, miss_at — у яких
кадрах вікна (номер mod 60; 99 — немає), isr_us — нерівномірність переривання vblank (має бути набагато менша за 1.4 мс гасіння), busy — найбільша робота EE між показами, мс (понад 14
вмикає конвеєр)."""
import re
import sys

if len(sys.argv) not in (2, 4):
    sys.exit(__doc__)
f0, f1 = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) == 4 else (0, 1 << 30)
a, g, e = {}, {}, {}
with open(sys.argv[1], errors="replace") as fh:
    for ln in fh:
        m = re.search(r"early f=(\d+) n=\d+ ahead=(\d+) miss=(-?\d+) wait_gs=(\d+) miss_at=(\S+) isr_us=(\d+)(?: busy_us=(\d+))?", ln)
        if m:
            a[int(m[1])] = m.groups()[1:]
        m = re.search(r"gs f=(\d+) fps10=(\d+)", ln)
        if m:
            g[int(m[1])] = int(m[2]) / 10
        m = re.search(r"stat f=(\d+) ee_avg=(\d+) ee_max=(\d+)", ln)
        if m:
            e[int(m[1])] = (int(m[2]) / 1000, int(m[3]) / 1000)
fs = [f for f in sorted(a) if f0 <= f <= f1 and g.get(f) and f in e]
if not fs:
    sys.exit("немає вікон із рядками [ps2] early / gs / stat")
for f in fs:
    print(f"{f:6d}: fps {g[f]:5.1f}  ee {e[f][0]:5.2f} / {e[f][1]:5.2f}  ahead {a[f][0]:>2}  miss {a[f][1]:>2} at {a[f][3]:<9} gs_late {a[f][2]:>2}  isr_us {a[f][4]:>2}  busy {int(a[f][5] or 0) / 1000:.1f}")
print(f"вікон {len(fs)}: fps {len(fs) / sum(1 / g[f] for f in fs):.2f} (найменше {min(g[f] for f in fs):.1f}); пропусків {sum(int(a[f][1]) for f in fs)}")
