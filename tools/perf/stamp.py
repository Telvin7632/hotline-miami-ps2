#!/usr/bin/env python3
"""Коли з'явились рядки журналу консолі: python3 -I tools/perf/stamp.py ЖУРНАЛ СЕКУНД [ШАБЛОН] — запустити поруч із run_ps2link.sh --log ЖУРНАЛ.

Секунди — від «Loaded» (ELF у пам'яті), точність ≈ 0.05 с; кінець — рядок першої кімнати або тайм-аут. Для часу запуску: розпакування, самоперевірки.
"""
import re
import sys
import time


def main(path, limit, pattern=r"Loaded|\[ps2\] |\[boot\]|\[snd\] init|\[res\]"):
    t0, pos, buf, loaded = time.monotonic(), 0, b"", None
    while time.monotonic() - t0 < float(limit):
        try:
            with open(path, "rb") as f:
                f.seek(pos)
                d = f.read()
        except FileNotFoundError:
            d = b""
        now = time.monotonic()
        pos += len(d)
        *lines, buf = (buf + d).split(b"\n")
        for ln in (x.decode(errors="replace").strip() for x in lines):
            if ln.startswith("Loaded"):
                loaded = now
            if loaded and re.match(pattern, ln):
                print(f"{now - loaded:7.3f}  {ln[:100]}", flush=True)
                if "room frame=0 " in ln:
                    return 0
        time.sleep(0.005)
    return 1


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__.strip())
    sys.exit(main(*sys.argv[1:4]))
