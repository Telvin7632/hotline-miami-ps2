"""Звук у рантаймі (R7): sound.c — за вимірами DirectMusic (docs/GM7_RUNNER.md, розділ 12), external.c — bgm.dll, а також послідовність команд на
справжньому коді гри (hm_headless --snd-log). Потрібні build/game і build/pc/hm_headless."""

import os
import re
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")

CHECK = r'''
#include "rt.h"
#include "gm_data.h"
#include <stdio.h>
GMState gm_state;
int gm_pad_layout;
const char *const gm_sound_names[] = { "a", 0, "c", "d" };
const int gm_sound_count = 4;
static int errs;
void gm_runtime_error(const char *m) { (void)m; errs++; }
gm_real gm_round(gm_real r) { return (gm_real)(int)r; }
static int ops, last;
static void hook(int op, int id, int val, const char *f) { (void)val; (void)f; ops++; last = op * 100 + id; }
GMValue gmb_sound_play(GMCtx *, int, const GMValue *), gmb_sound_loop(GMCtx *, int, const GMValue *), gmb_sound_stop(GMCtx *, int, const GMValue *);
GMValue gmb_sound_isplaying(GMCtx *, int, const GMValue *), gmb_sound_exists(GMCtx *, int, const GMValue *), gmb_sound_get_name(GMCtx *, int, const GMValue *);
static const GMValue *arg(int i) { static GMValue v[16]; static int k; k = (k + 1) % 16; v[k] = gm_num((gm_real)i); return &v[k]; }
#define C(fn, i) gmb_sound_##fn(0, 1, arg(i))
static void span(const char *t, int id, long to) {   /* проміжки, коли sound_isplaying = 1 */
    int was = 0; printf("%s", t);
    for (; gm_state.frame < to; gm_state.frame++) { int p = C(isplaying, id).r != 0; if (p != was) printf(" %ld", gm_state.frame); was = p; }
    printf(was ? " ...\n" : "\n");
}
int main(void) {
    gm_audio_hook = hook;
    gm_state.frame = 100; C(play, 0); span("once", 0, 300);
    gm_state.frame = 1000; C(play, 0); gm_state.frame = 1010; C(play, 0); gm_state.frame = 1010; span("overlap", 0, 1200);
    gm_state.frame = 2000; C(loop, 0); gm_state.frame = 2500; span("loop", 0, 2600); C(stop, 0); span("stopped", 0, 2700);
    gm_state.frame = 3000; C(play, 2); C(play, 2); span("short", 2, 3100);   /* 0.1 с: коротший за затримку */
    gm_state.frame = 3200; C(play, 2); span("gap a", 2, 3206); C(play, 2); span("gap b", 2, 3220); C(play, 2); span("gap c", 2, 3300);
    gm_state.frame = 4000; C(play, 0); C(stop, 0); span("stop at once", 0, 4200);
    gm_sound_timing = 0; gm_state.frame = 5000; C(play, 0); span("old recording", 0, 5200); gm_sound_timing = 1;
    printf("ops %d last %d errs %d\n", ops, last, errs);
    C(play, 1); C(stop, -1); C(loop, 4);
    printf("errs %d ops %d exists %d%d%d%d names %s %s\n", errs, ops, (int)C(exists, 0).r, (int)C(exists, 1).r, (int)C(exists, 4).r, (int)C(exists, -1).r, C(get_name, 2).s, C(get_name, 1).s);
    return 0;
}
'''


class SoundRuntimeTest(unittest.TestCase):
    def test_isplaying_follows_directmusic(self):
        with tempfile.TemporaryDirectory() as tmp:
            # 1 с на 44100; відсутній; 0.1 с на 22050; відсутній у таблиці довжин — нульовий
            with open(os.path.join(tmp, "gm_sounds.inc"), "w") as f:
                f.write("{ 44100, 44100, 0 }, { 0, 0, 0 }, { 2205, 22050, -384 }, { 0, 0, 0 },\n")
            with open(os.path.join(tmp, "check.c"), "w") as f:
                f.write(CHECK)
            exe = os.path.join(tmp, "check")
            subprocess.run([os.environ.get("CC", "cc"), "-std=gnu99", "-Wall", "-I" + tmp, "-I" + os.path.join(ROOT, "src/gm"), "-I" + os.path.join(ROOT, "build/game"),
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-o", exe, os.path.join(tmp, "check.c"), os.path.join(ROOT, "src/gm/sound.c"), "-lm"],
                           check=True)
            out = subprocess.run([exe], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(out, [
            "once 107 167",               # вимір: чути через ≈ 110 мс (7 кадрів) упродовж довжини файлу
            "overlap 1010 1077",          # другий запуск подовжує, а не обриває
            "loop 2500 ...",
            "stopped 2600 2607",          # після StopEx — ще ≈ 110 мс
            "short 3007 3013",
            "gap a", "gap b 3207 3219", "gap c 3227 3233",   # між запусками — справжня пауза
            "stop at once",
            "old recording",              # запис до HMREC 6: завжди 0
            "ops 13 last 100 errs 0",
            "errs 3 ops 13 exists 1000 names c <undefined>",
        ])


def run(*args):
    return subprocess.run([EXE, *args, "--quiet", "--snd-log"], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout


def log(out):
    return [(int(f), op, int(i), int(v), name) for f, op, i, v, name in re.findall(r"\[snd\] f=(\d+) ([\w-]+) (-?\d+) (-?\d+) (.*)", out)]


@unittest.skipUnless(os.path.exists(EXE), "немає build/pc/hm_headless (make -f Makefile.pc)")
class GameSoundTest(unittest.TestCase):
    def test_splash_menu_and_fade(self):
        ev = log(run("700", "--press", "A@600"))
        self.assertEqual([(op, n) for _, op, _, _, n in ev if op == "play"][:4],
                         [("play", "sndSplashFace"), ("play", "sndSplashAmmo"), ("play", "sndSplashWave"), ("play", "sndSplashLogo")])
        play = [e for e in ev if e[1] == "music-play"]
        self.assertEqual([(i, v, n) for _, _, i, v, n in play], [(1, 1, "\\HorseSteppin.ogg"), (2, 1, "\\Static.ogg")])
        # вихід з меню: objTitle зводить гучність до 0 (c_amount / 180), atoi рядка — цілі 0…100
        vol = [v for f, op, i, v, _ in ev if op == "music-vol" and i == 1 and 600 <= f < play[1][0]]
        self.assertGreater(len(vol), 10)
        self.assertEqual(vol, sorted(vol, reverse=True))
        self.assertEqual(vol[-1], 0)
        # нова пісня — на повній гучності, а вивантаження старої йде після її запуску і стосується старого номера
        after = [(op, i, v) for f, op, i, v, _ in ev if f == play[1][0] and op != "play"]
        k = after.index(("music-play", 2, 1))
        self.assertEqual(after[k + 1:], [("music-vol", 2, 100), ("music-stop", 1, 0)])

    def test_restart_closes_music(self):
        # game_restart: гра починається з заставки, а музика меню запускається знову (bgm_Init після перезапуску)
        ev = log(run("1100", "--restart-at", "500"))
        self.assertEqual([n for _, op, _, _, n in ev if op == "music-play"], ["\\HorseSteppin.ogg"] * 2)

    # OPTIONS → VOLUME: «MUSIC», «SOUND STEREO / MONO» (D-86, D-89); OLD — те саме в меню exe і записів до версії 10
    VOLUME = "DOWN@480,DOWN@500,DOWN@520,A@540,DOWN@570,A@620"
    OLD = "DOWN@500,DOWN@520,A@540,DOWN@570,DOWN@590,A@620"

    def menu(self, press, *extra, layout="ps"):
        out = run("800", "--layout", layout, "--press", (self.VOLUME if layout == "ps" else self.OLD) + press, *extra)
        self.assertIn("runtime errors 0", out)
        return [(f, v) for f, op, _, v, _ in log(out) if op == "mono" and f > 400], [v for _, op, _, v, _ in log(out) if op == "music-vol"]

    def test_mono_option(self):
        with tempfile.TemporaryDirectory() as tmp:
            sav = os.path.join(tmp, "a.dat")
            # × і ліво / право перемикають; гучність музики від цього не міняється
            mono, vol = self.menu(",DOWN@660,A@690,A@710,RIGHT@730", "--save", sav)
            self.assertEqual(([v for _, v in mono], set(vol)), ([1, 0, 1], {100}))
            with open(sav + ".vol") as f:
                self.assertEqual(f.read().split()[:3], ["100", "100", "1"])   # далі — роздільність і мова, якщо є переклад
            # наступний запуск: стан відновлено ще до меню, перше натискання вимикає
            out = run("800", "--layout", "ps", "--press", self.VOLUME + ",DOWN@660,LEFT@690", "--save", sav)
            self.assertEqual([v for _, op, _, v, _ in log(out) if op == "mono"][0], 1)
            self.assertEqual([v for f, op, _, v, _ in log(out) if op == "mono" and f > 400], [0])
            with open(sav + ".vol") as f:
                self.assertEqual(f.read().split()[2], "0")

    def test_volume_menu_wraps_over_two_items(self):
        # вгору від MUSIC — на SOUND; вдруге — знову MUSIC: × повертає в OPTIONS, і «ліво» там нічого не міняє
        self.assertEqual([v for _, v in self.menu(",UP@660,A@690")[0]], [1])
        self.assertEqual(self.menu(",UP@660,UP@680,A@700,LEFT@730")[0], [])

    def test_held_stick_changes_volume_but_flips_mono_once(self):
        # порт викликає «ліво / право» щокадру (темп — wait=2, крок раз на 2 кадри): 40 кадрів — 20 кроків по 1 %; «моно» — раз на нахил
        vol = self.menu(",LX=-32767@660-700")[1]
        self.assertEqual(vol[-20:], list(range(99, 79, -1)))
        self.assertEqual([v for _, v in self.menu(",DOWN@640,LX=-32767@660-700")[0]], [1])

    def test_exe_layout_has_no_mono(self):
        with tempfile.TemporaryDirectory() as tmp:
            sav = os.path.join(tmp, "a.dat")
            for press in (",DOWN@660,A@690", ",DOWN@660,RIGHT@690"):
                self.assertEqual(self.menu(press, "--save", sav, layout="exe")[0], [])
            if os.path.exists(sav + ".vol"):
                with open(sav + ".vol") as f:
                    self.assertEqual(len(f.read().split()), 2)

    def test_old_recording_has_two_volume_items(self):
        # запис версії 6: «вниз, ×» — це BACK, як було під час запису; версії 7 — перемикач
        with tempfile.TemporaryDirectory() as tmp:
            rec = os.path.join(tmp, "a.rec")
            run("800", "--layout", "ps", "--press", self.OLD + ",DOWN@660,A@690", "--record", rec)
            with open(rec) as f:
                text = f.read()
            self.assertTrue(text.startswith("HMREC 22"))
            for ver, want in ((9, [1]), (7, [1]), (6, [])):
                with open(rec, "w") as f:
                    f.write(text.replace("HMREC 22", f"HMREC {ver}", 1))
                out = run("800", "--layout", "ps", "--replay", rec)
                self.assertEqual([v for f, op, _, v, _ in log(out) if op == "mono" and f > 400], want, ver)

    def test_old_recording_ignores_sound_timing(self):
        # той самий ввід: запис версії 5 відтворюється без часу звуків, версії 6 — з ним; без скла різниці в стані немає
        with tempfile.TemporaryDirectory() as tmp:
            rec = os.path.join(tmp, "a.rec")
            base = ["900", "--goto", "340:rmTrainstationEntrance", "--hash", "0-890"]
            want = re.search(r"state-hash \S+ \S+ (\w+)", run(*base, "--autoA", "20", "--record", rec)).group(1)
            with open(rec) as f:
                text = f.read()
            got = {}
            for ver in (5, 6, 10, 11, 12, 18, 19):
                with open(rec, "w") as f:
                    f.write(text.replace("HMREC 22", f"HMREC {ver}", 1))
                got[ver] = re.search(r"state-hash \S+ \S+ (\w+)", run(*base, "--replay", rec)).group(1)
            self.assertEqual(got[19], want)
            self.assertEqual((got[11], got[12]), (got[18], got[18]))
            self.assertNotEqual(got[18], want)   # від версії 19 — порядок списків і «fudge» раннера (GM_RUN7)
            # від версії 11 check / myx / myy до оголошення globalvar — змінні інстанса (runtime.c), тож хеш стану інший
            self.assertEqual((got[5], got[6]), (got[10], got[10]))
            self.assertNotEqual(got[10], got[11])


if __name__ == "__main__":
    unittest.main()
