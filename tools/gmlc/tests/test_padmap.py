"""Розкладка геймпада (src/gm/padmap_core.c, D-71): фізичні кнопки DualShock 2 → кнопки Xbox, яких чекає
код гри (GMXInput). EXE — тотожність за положенням; PS — як у версіях PlayStation (docs/UPDATED_PORT.md).

    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))

PROG = r"""
#include <stdio.h>
#include <string.h>
#include "gmpad.h"
static int bad;
static GMPad P(unsigned b, int lt, int rt) { GMPad p; memset(&p, 0, sizeof p); p.connected = 1; p.buttons = b; p.lt = lt; p.rt = rt; return p; }
static void chk(const char *what, int got, int want) { if (got != want) { bad++; printf("%s: %d != %d\n", what, got, want); } }
int main(void) {
    GMPad o, p;
    /* EXE: усе за положенням, фізичні біти L2/R2 гра не бачить */
    p = P(GM_PAD_A | GM_PAD_LB | GM_PAD_L2 | GM_PAD_START, 200, 7); p.lx = 123; p.ly = -5;
    gm_padmap_compute(&p, GM_LAYOUT_EXE, GM_PADCTX_GAME, 0, &o);
    chk("exe buttons", (int)o.buttons, (int)(GM_PAD_A | GM_PAD_LB | GM_PAD_START));
    chk("exe lt", o.lt, 200); chk("exe rt", o.rt, 7); chk("exe lx", o.lx, 123); chk("exe ly", o.ly, -5);
    /* PS, бій: L1 → LT (підняти), R1 → RT (атака), × лише A, L2 → LB (огляд), R2 → R3 (захоплення) */
    p = P(GM_PAD_LB, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("L1 lt", o.lt, 255); chk("L1 rt", o.rt, 0); chk("L1 no LB", (int)(o.buttons & GM_PAD_LB), 0);
    p = P(GM_PAD_RB, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("R1 rt", o.rt, 255); chk("R1 no RB", (int)(o.buttons & GM_PAD_RB), 0);
    p = P(GM_PAD_A, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("x combat A", (int)(o.buttons & GM_PAD_A), (int)GM_PAD_A); chk("x combat lt", o.lt, 0); chk("x combat rt", o.rt, 0);
    p = P(GM_PAD_L2, 255, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("L2 LB", (int)(o.buttons & GM_PAD_LB), (int)GM_PAD_LB); chk("L2 not LT", o.lt, 0);
    p = P(GM_PAD_R2, 0, 255); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("R2 R3", (int)(o.buttons & GM_PAD_RTHUMB), (int)GM_PAD_RTHUMB); chk("R2 not RT", o.rt, 0);
    p = P(GM_PAD_RTHUMB, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 1, &o);
    chk("R3 R3", (int)(o.buttons & GM_PAD_RTHUMB), (int)GM_PAD_RTHUMB);
    /* PS, взаємодія (поза бойовими скриптами): × — A і обидва тригери */
    p = P(GM_PAD_A, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 0, &o);
    chk("x interact lt", o.lt, 255); chk("x interact rt", o.rt, 255); chk("x interact A", (int)(o.buttons & GM_PAD_A), (int)GM_PAD_A);
    /* START / ○ за контекстом */
    p = P(GM_PAD_START, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 0, &o);
    chk("START game", (int)(o.buttons & (GM_PAD_START | GM_PAD_BACK)), (int)GM_PAD_BACK);
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_PAUSE, 0, &o);
    chk("START pause", (int)(o.buttons & (GM_PAD_START | GM_PAD_BACK)), (int)GM_PAD_BACK);
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 0, &o);
    chk("START menu", (int)(o.buttons & (GM_PAD_START | GM_PAD_BACK)), (int)GM_PAD_START);
    p = P(GM_PAD_B, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 0, &o);
    chk("O game", (int)o.buttons, 0);
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_PAUSE, 0, &o); chk("O pause", (int)o.buttons, (int)GM_PAD_BACK);
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 0, &o); chk("O menu", (int)o.buttons, (int)GM_PAD_BACK);
    p = P(GM_PAD_BACK, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 0, &o);
    chk("SELECT game", (int)o.buttons, 0);   /* паузу ставить лише START */
    gm_select_pauses = 1; gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 0, &o); chk("SELECT old rec", (int)o.buttons, (int)GM_PAD_BACK);
    gm_select_pauses = 0; gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_PAUSE, 0, &o); chk("SELECT pause", (int)o.buttons, (int)GM_PAD_BACK);
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_MENU, 0, &o); chk("SELECT menu", (int)o.buttons, (int)GM_PAD_BACK);
    /* хрестовина → лівий стік; аналогові тригери самі по собі нічого не роблять */
    p = P(GM_PAD_UP | GM_PAD_LEFT, 180, 180); p.lx = 100; p.ly = 100;
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 1, &o);
    chk("dpad lx", o.lx, -32767); chk("dpad ly", o.ly, 32767); chk("analog lt", o.lt, 0); chk("analog rt", o.rt, 0);
    p = P(0, 0, 0); p.lx = 2000; p.ly = -3000; p.rx = 11; p.ry = 12;
    gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 1, &o);
    chk("stick lx", o.lx, 2000); chk("stick ly", o.ly, -3000); chk("stick rx", o.rx, 11); chk("stick ry", o.ry, 12);
    /* ○ у бою: PS — B (покласти зброю, накладка Updated); exe — прибрано (оригінал B не читає) */
    p = P(GM_PAD_B, 0, 0); gm_padmap_compute(&p, GM_LAYOUT_PS, GM_PADCTX_GAME, 1, &o);
    chk("O combat ps", (int)o.buttons, (int)GM_PAD_B);
    gm_padmap_compute(&p, GM_LAYOUT_EXE, GM_PADCTX_GAME, 1, &o); chk("O combat exe", (int)o.buttons, 0);
    gm_padmap_compute(&p, GM_LAYOUT_EXE, GM_PADCTX_MENU, 0, &o); chk("O menu exe", (int)o.buttons, (int)GM_PAD_B);
    printf("bad=%d\n", bad);
    return 0;
}
"""


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestPadmap(unittest.TestCase):
    def test_layouts(self):
        tmp = tempfile.mkdtemp(prefix="gm_padmap_")
        try:
            src = os.path.join(tmp, "t.c")
            with open(src, "w") as f:
                f.write(PROG)
            exe = os.path.join(tmp, "t")
            r = subprocess.run(["gcc", "-std=c99", "-Wall", "-Werror", "-I", os.path.join(ROOT, "src", "gm"), src,
                                os.path.join(ROOT, "src", "gm", "padmap_core.c"), "-o", exe],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[:2000])
            out = subprocess.run([exe], capture_output=True, text=True, timeout=10).stdout
            self.assertEqual(out.strip().splitlines()[-1], "bad=0", out)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
