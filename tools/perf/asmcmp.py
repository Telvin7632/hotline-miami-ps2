#!/usr/bin/env python3
"""Які функції змінились між двома .s (tools/perf/rtasm.sh): python3 -I tools/perf/asmcmp.py СТАРИЙ.s НОВИЙ.s [нова=стара …]

Мітки нормалізуються, директиви й коментарі відкидаються. Обгортки закріплення вбудовування (runtime.c, GM_PIN)
зіставляються з назвами, які GCC давав сам; «нова=стара» додає свої пари. HOT — функція зі списку hot_funcs.txt.
Код виходу: 0 — гарячі функції ті самі, 1 — змінились.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WRAPPERS = {
    "bbox_dirty_call": "gm_bbox_dirty", "round_int_call": "gm_round_int", "iter_next_call": "gm_iter_next",
    "run_event_call": "gm_run_instance_event", "check_collision_call": "gm_check_collision",
    "run_key_events_call": "run_key_events", "unknown_var_call": "unknown_var",
    "runtime_error_print": "gm_runtime_error.part.0", "set_solid_add": "set_solid.part.0",
}


def functions(path, rename=None):
    """{функція: [нормалізовані рядки]}"""
    rx = re.compile(r"(?<![\w.])(" + "|".join(map(re.escape, sorted(rename, key=len, reverse=True))) + r")(?![\w])") \
        if rename else None
    out, cur = {}, None
    with open(path, encoding="utf-8", errors="replace") as f:
        for ln in f:
            if rx:
                ln = rx.sub(lambda m: rename[m[1]], ln)
            m = re.match(r"^([A-Za-z_][\w.$]*):\s*$", ln)
            if m:
                cur = m.group(1)
                out[cur] = []
                continue
            if cur is None:
                continue
            ln = re.sub(r"\$LC?\d+|\.LC?\d+", "L", ln)
            s = ln.strip()
            if s == "L:":
                out[cur].append("LBL")
            elif not s.startswith((".", "#")):
                out[cur].append(re.sub(r"\$LVL?\w*", "", ln).rstrip())
    return out


def hot_names():
    names = set()
    with open(os.path.join(ROOT, "src", "platform", "ps2", "hot_funcs.txt"), encoding="utf-8") as f:
        for ln in f:
            ln = ln.split("#", 1)[0].split()
            if ln and not ln[0].startswith("@"):
                names.add(ln[0])
    return names


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip())
        return 2
    rename = dict(WRAPPERS)
    rename.update(a.split("=", 1) for a in argv[3:])
    a, b = functions(argv[1]), functions(argv[2], rename)
    hot = hot_names()
    diff = []
    for k in sorted(set(a) | set(b)):
        if a.get(k) != b.get(k):
            diff.append((re.sub(r"\.(constprop|part|isra|cold)\.\d+$", "", k) in hot, k, len(a.get(k, [])), len(b.get(k, []))))
    nhot = sum(d[0] for d in diff)
    print(f"функцій {len(set(a) | set(b))}, змінилось {len(diff)}, з них гарячих {nhot}")
    for h, k, na, nb in sorted(diff, key=lambda d: (not d[0], d[1])):
        print(("HOT " if h else "    ") + f"{k}: {na} → {nb} рядків")
    return 1 if nhot else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
