"""Звук (R7): конвертер tools/audio/hm_audio.c і логіка IOP (src/platform/snd/snd_core.c) над моделлю SPU2 (audio_pc.c) —
на синтетичних сигналах, без даних гри.

Рівні й ефекти оригіналу — вимір справжнього DirectMusic (docs/GM7_RUNNER.md, розділ 12): моно −7.10 дБ, стерео −4.10 дБ на канал;
накладання спектра 15 кГц → 7.05 кГц без послаблення; затримки chorus / flanger.
"""

import array
import ctypes
import math
import os
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CC = os.environ.get("CC", "cc")
OGG = os.path.join(ROOT, "raw_dump", "music", "TurfIntro.ogg")
PLAY, LOOP, STOP, M_PLAY, M_STOP, M_PAUSE, M_RESUME, M_VOL, MONO = range(1, 10)
HEAD = 20 * math.log10(0.5)   # SND_HEADROOM
SFX = 1882 / (22050 * 4096 / 48000)   # округлення кроку голосу SPU2: тон трохи вищий
SONG_N = 147 * 601            # відліків 44.1 кГц на прохід пісні: 601 період 300 Гц
SONG_OUT = 376 * 256          # те саме на 48 кГц: ціле число блоків (96 160 → 96 256)
MUS = SONG_N * 48000 / (44100 * SONG_OUT)   # тож тон нижчий на 0.1 %; у справжніх пісень — до 0.004 %


def wav(path, ch, rate, x):
    d = array.array("h", (max(-32768, min(32767, round(v))) for v in x)).tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(d)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, ch, rate, rate * 2 * ch, 2 * ch, 16))
        f.write(b"data" + struct.pack("<I", len(d)) + d)


def sine(f, rate, n, a=16384.0):
    return [a * math.sin(2 * math.pi * f * i / rate) for i in range(n)]


def level(x, f, rate=48000, ref=16384.0):
    """амплітуда тону f, дБ відносно ref"""
    w = 2 * math.pi * f / rate
    c = sum(v * math.cos(w * i) for i, v in enumerate(x))
    s = sum(v * math.sin(w * i) for i, v in enumerate(x))
    return 20 * math.log10(max(2 * math.hypot(c, s) / len(x), 1e-9) / ref)


class Stats(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ("plays", "steals", "missing", "songs", "song_errors", "underruns", "chunks", "voices", "voices_peak")] + [("song", ctypes.c_int), ("pump_gap", ctypes.c_uint)]


class AudioTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cls.tool = os.path.join(cls.tmp, "hm_audio")
        subprocess.run([CC, "-O2", "-Wall", "-Werror", "-o", cls.tool, os.path.join(ROOT, "tools/audio/hm_audio.c"), "-lm"], check=True)
        stub = os.path.join(cls.tmp, "stub.c")
        with open(stub, "w") as f:
            f.write("unsigned long gm_sleep_us_total;\n")
        so = os.path.join(cls.tmp, "audio.so")
        subprocess.run([CC, "-O2", "-std=gnu99", "-Wall", "-Werror", "-shared", "-fPIC", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                        "-I" + os.path.join(ROOT, "src/gm"), "-I" + os.path.join(ROOT, "build/game"),
                        "-o", so, os.path.join(ROOT, "src/platform/pc/audio_pc.c"), os.path.join(ROOT, "src/platform/snd/snd_core.c"), stub, "-lm"], check=True)
        cls.lib = ctypes.CDLL(so)
        cls.lib.au_hook.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_char_p]
        cls.stats = Stats.in_dll(cls.lib, "snd_stats")
        d = cls.tmp
        N = 44100
        wav(f"{d}/m1k.wav", 1, 44100, sine(1000, 44100, N))
        wav(f"{d}/m6k.wav", 1, 44100, sine(6000, 44100, N))
        wav(f"{d}/m15k.wav", 1, 44100, sine(15000, 44100, N))
        wav(f"{d}/low.wav", 1, 22050, sine(1000, 22050, N // 2))
        a, b = sine(1000, 44100, N), sine(1500, 44100, N)
        wav(f"{d}/st.wav", 2, 44100, [v for p in zip(a, b) for v in p])
        wav(f"{d}/lp.wav", 1, 44100, sine(1050, 44100, 8400))   # 200 періодів — цикл без стику
        wav(f"{d}/short.wav", 1, 44100, sine(1000, 44100, 441))
        # індекс мБ ефекти разово цикл файл
        rows = [(0, 0, 0, 1, 0, "m1k"), (1, -1248, 0, 1, 0, "m1k"), (2, 0, 0, 1, 0, "st"), (3, 0, 0, 1, 0, "m6k"), (4, 0, 0, 1, 0, "m15k"), (5, 0, 0, 1, 0, "low"),
                (6, 0, 0, 1, 1, "lp"), (7, 0, 0, 1, 0, "short")]
        with open(f"{d}/l", "w") as f:
            f.writelines(f"{i} {mb} {fx} {o} {lp} {d}/{n}.wav\n" for i, mb, fx, o, lp, n in rows)
        subprocess.run([cls.tool, "sfx", f"{d}/l", f"{d}/sfx.bin"], check=True, capture_output=True)
        os.mkdir(f"{d}/upd")   # той самий список, модель Updated; гучність 0.79 → −205 (лінійна)
        with open(f"{d}/l", "w") as f:
            f.writelines(f"{i} {-205 if mb else 0} 0 {o} {lp} {d}/{n}.wav\n" for i, mb, fx, o, lp, n in rows)
        subprocess.run([cls.tool, "sfx-updated", f"{d}/l", f"{d}/upd/sfx.bin"], check=True, capture_output=True)
        os.mkdir(f"{d}/music")
        cls.song_n = SONG_N
        p = sine(300, 44100, cls.song_n)
        # «s» — різні канали (300 і 600 Гц); «x» — гучна яскрава: 4.2 + 9.3 + 13.2 кГц, пік 30000
        bright = [10000 * (math.sin(2 * math.pi * 4200 * i / 44100) + math.sin(2 * math.pi * 9300 * i / 44100) + math.sin(2 * math.pi * 13200 * i / 44100))
                  for i in range(88200)]   # 2 с — рівно 375 блоків: частоти без зсуву
        for name, data, right in (("a", p, p), ("b", [0.5 * v for v in p], None), ("s", p, sine(600, 44100, cls.song_n)), ("x", bright, None)):
            pcm = array.array("h", (round(v) for q in zip(data, right or data) for v in q)).tobytes()
            subprocess.run([cls.tool, "song", f"{d}/music/{name}.hms"], input=pcm, check=True, capture_output=True)
        with open(f"{d}/music/a.hms", "rb") as f:
            whole = f.read()
        with open(f"{d}/music/cut.hms", "wb") as f:
            f.write(whole[:2048 + 150000])

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        self.assertEqual(self.lib.au_init(self.tmp.encode()), 1)

    def cmd(self, op, i=0, val=0, f=b""):
        self.lib.au_hook(op, i, val, f)

    def mix(self, n):
        self.lib.au_commit()
        b = (ctypes.c_short * (2 * n))()
        self.lib.au_mix(b, n)
        a = list(b)
        return a[0::2], a[1::2]

    # ---- конвертер + модель SPU2: рівні оригіналу
    def test_sfx_levels_match_directmusic(self):
        for i, f, want_l, want_r in ((0, 1000, -7.10, -7.10), (1, 1000, -7.10 - 12.48, -7.10 - 12.48), (3, 6000, -7.10, -7.10), (4, 7050, -7.10, -7.10), (5, 1000, -7.10, -7.10)):
            self.cmd(PLAY, i)
            l, r = self.mix(38400)
            for x, want in ((l, want_l), (r, want_r)):
                self.assertAlmostEqual(level(x[9600:28800], f * SFX), want + HEAD, delta=0.15, msg=(i, f))
            self.mix(19200)

    def test_sfx_levels_match_updated(self):
        # D-88, вимір OpenAL (tools/audio/win/openal_level.cs): моно −3.01, моно 0.79 — −5.06, стерео 0.00 дБ
        self.assertEqual(self.lib.au_init(f"{self.tmp}/upd".encode()), 1)
        for i, want in ((0, -3.01), (1, -5.06), (2, 0.0)):
            self.cmd(PLAY, i)
            l, _ = self.mix(38400)
            self.assertAlmostEqual(level(l[9600:28800], 1000 * SFX), want + HEAD, delta=0.15, msg=i)
            self.cmd(STOP, i)
            self.mix(48000)

    def test_updated_repeat_restarts_sound(self):
        # один source на звук (0x428260: alSourceStop, alSourcePlay): повтор не накладається, інші звуки не чіпає
        self.assertEqual(self.lib.au_init(f"{self.tmp}/upd".encode()), 1)
        self.cmd(PLAY, 0)
        self.cmd(PLAY, 2)
        one, _ = self.mix(9600)
        self.assertEqual(self.stats.voices, 3)
        self.cmd(PLAY, 0)
        self.cmd(PLAY, 0)
        two, _ = self.mix(9600)
        self.assertEqual(self.stats.voices, 3)
        self.cmd(STOP, 2)
        self.mix(4800)
        three, _ = self.mix(9600)
        self.assertEqual(self.stats.voices, 1)
        self.assertAlmostEqual(level(three, 1000 * SFX), -3.01 + HEAD, delta=0.15)

    def test_stereo(self):
        self.cmd(PLAY, 2)
        l, r = self.mix(38400)
        self.assertAlmostEqual(level(l[9600:28800], 1000 * SFX), -4.10 + HEAD, delta=0.15)
        self.assertAlmostEqual(level(r[9600:28800], 1500 * SFX), -4.10 + HEAD, delta=0.15)
        self.assertLess(level(l[9600:28800], 1500 * SFX), -60)

    def test_effects_match_dmo_impulse(self):
        # відлуння імпульсу: положення з виходу DMO Windows (chorus, flanger), 22050 Гц
        wav(f"{self.tmp}/imp.wav", 2, 22050, [16000, 16000] + [0, 0] * 4000)
        for fx, want in ((1, {0: (0, 8000), 356: (0, 1888), 357: (0, 6156), 712: (0, 592), 713: (0, 1418), 372: (1, 5443), 373: (1, 2550), 726: (1, 1968)}),
                         (4, {2: (0, 8000), 46: (0, 6625), 47: (0, 1388), 92: (0, -3023), 93: (0, -983), 138: (1, 1367), 139: (1, 636)})):
            subprocess.run([self.tool, "render", f"{self.tmp}/imp.wav", str(fx), f"{self.tmp}/o.raw"], check=True)
            a = array.array("h")
            with open(f"{self.tmp}/o.raw", "rb") as f:
                a.frombytes(f.read())
            for k, (c, v) in want.items():
                self.assertAlmostEqual(a[2 * k + c], v, delta=35, msg=(fx, k))

    def test_interpolator_compensation(self):
        out = subprocess.run([self.tool, "fir"], check=True, capture_output=True, text=True).stdout
        for ln in out.splitlines():
            nu, raw, total = map(float, ln.split())
            if nu <= 0.30:
                self.assertLess(abs(total), 0.05, ln)

    # ---- голоси
    def test_overlap_and_stop(self):
        self.cmd(PLAY, 0)
        one, _ = self.mix(9600)
        self.cmd(PLAY, 2)   # інший звук не обриває перший
        self.mix(4800)
        self.assertEqual(self.stats.voices, 3)
        self.cmd(STOP, 0)
        l, _ = self.mix(9600)
        self.assertEqual(self.stats.voices, 2)
        self.assertAlmostEqual(level(l, 1000 * SFX), -4.10 + HEAD, delta=0.2)
        self.setUp()
        self.cmd(PLAY, 0)
        self.cmd(PLAY, 0)   # той самий двічі в кадрі — удвічі гучніше
        two, _ = self.mix(9600)
        self.assertAlmostEqual(level(two[4800:], 1000 * SFX) - level(one[4800:], 1000 * SFX), 6.02, delta=0.1)

    def test_voices_freed_at_end(self):
        for _ in range(100):
            self.cmd(PLAY, 7)
            self.mix(1600)   # звук — 480 відліків
        self.lib.au_commit()
        self.assertEqual((self.stats.plays, self.stats.steals, self.stats.voices), (100, 0, 0))

    def test_loop_and_steal(self):
        self.cmd(LOOP, 6)
        l, _ = self.mix(96000)   # 10.5 проходів циклу
        for k in (0, 40000, 80000):
            self.assertAlmostEqual(level(l[k + 4800:k + 14400], 1050 * SFX), -7.10 + HEAD, delta=0.15)
        for _ in range(60):
            self.cmd(PLAY, 0)
        self.mix(800)
        self.assertEqual((self.stats.steals, self.stats.voices), (13, 48))   # 48 голосів, один — цикл: його не витісняють
        self.cmd(STOP, 0)
        l, _ = self.mix(9600)
        self.assertAlmostEqual(level(l, 1050 * SFX), -7.10 + HEAD, delta=0.2)
        self.cmd(STOP, 6)
        l, _ = self.mix(800)
        self.assertEqual(max(map(abs, l[8:])), 0)

    def test_missing_sound(self):
        self.cmd(PLAY, 50)
        self.cmd(LOOP, 0)   # варіанта з циклом немає
        self.mix(800)
        self.assertEqual((self.stats.missing, self.stats.plays), (2, 0))

    # ---- музика
    def song(self, name=b"a", i=1, loop=1):
        self.cmd(M_PLAY, i, loop, b"C:\\hm\\" + name + b".ogg")

    @unittest.skipUnless(shutil.which("ffmpeg") and os.path.isfile(OGG), "немає ffmpeg або raw_dump/music")
    def test_ogg_decoder_matches_ffmpeg(self):
        out = os.path.join(self.tmp, "o.raw")
        with open(OGG, "rb") as f:
            subprocess.run([self.tool, "pcm", out], stdin=f, check=True)
        ref = subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-i", OGG, "-f", "s16le", "-ac", "2", "-ar", "44100", "-"], check=True, capture_output=True).stdout
        with open(out, "rb") as f:
            a, b = array.array("h", f.read()), array.array("h", ref)
        self.assertEqual(len(a), len(b))
        self.assertLessEqual(max(abs(x - y) for x, y in zip(a, b)), 1)   # лише заокруглення

    def test_broken_ogg_is_refused(self):
        r = subprocess.run([self.tool, "pcm", os.path.join(self.tmp, "bad.raw")], input=b"OggS" + b"\0" * 500, capture_output=True)
        self.assertNotEqual(r.returncode, 0)

    def test_song_level_and_volume(self):
        self.song()
        l, r = self.mix(48000)
        self.assertEqual(l, r)
        self.assertAlmostEqual(level(l[9600:], 300 * MUS), HEAD, delta=0.12)
        self.cmd(M_VOL, 1, 25)
        l, _ = self.mix(48000)
        self.assertAlmostEqual(level(l[9600:], 300 * MUS), HEAD + 20 * math.log10(0.25), delta=0.12)
        self.cmd(M_VOL, 1, 0)
        l, _ = self.mix(4800)
        self.assertEqual(max(map(abs, l[8:])), 0)

    def test_song_loop_and_buffer_are_seamless(self):
        # 10 с: ≈ 5 проходів пісні, 58 половин буфера. Синус без розривів: кожен відлік передбачається двома попередніми; похибка —
        # лише округлення до цілих (≤ 1 + c + 1 ≈ 4 одиниці й добуток гучності), однакова на стиках і всюди
        self.song()
        l, _ = self.mix(480000)
        c = 2 * math.cos(2 * math.pi * 300 / 48000 * MUS)
        start = next(i for i, v in enumerate(l) if v) + 8
        self.assertLess(start, 2 * 8192)   # перша половина буфера — тиша, пісня — з наступної
        self.assertLess(max(abs(l[i] - c * l[i - 1] + l[i - 2]) for i in range(start, len(l))), 6)
        self.assertGreater(max(map(abs, l)), 8150)
        self.assertGreaterEqual(self.stats.chunks, 57)
        self.assertEqual(self.stats.underruns, 0)

    def test_bright_song_is_exact(self):
        # музика — без стиснення: гучні верхи точні до округлення. ADPCM на 44.1 кГц мав тут −19 дБ у найгіршу мілісекунду (тріск)
        self.song(b"x")
        l, _ = self.mix(67200)
        x = l[19200:67200]
        n = len(x)
        res = [float(v) for v in x]
        for f in (4200, 9300, 13200):
            w = 2 * math.pi * f / 48000
            c, s = (2 / n * sum(v * t(w * i) for i, v in enumerate(x)) for t in (math.cos, math.sin))
            self.assertAlmostEqual(20 * math.log10(math.hypot(c, s) / 5000), 0, delta=0.01, msg=f)
            res = [v - c * math.cos(w * i) - s * math.sin(w * i) for i, v in enumerate(res)]
        rms = math.sqrt(sum(v * v for v in x) / n)
        worst = max(math.sqrt(sum(v * v for v in res[k:k + 48]) / 48) for k in range(0, n, 48))
        self.assertLess(20 * math.log10(worst / rms), -70)

    # ---- моно (D-86): обидва канали — (L + R) / 2
    def test_mono(self):
        tone = lambda x, f, k: level(x, f * k)
        self.song(b"s")
        self.cmd(PLAY, 2)
        l, r = self.mix(38400)
        self.assertLess(tone(l[9600:28800], 600, MUS), -50)
        self.cmd(MONO, 0, 1)   # під час гри: ефекти — одразу, музика — щойно дограє буфер (до 0.34 с)
        self.mix(17000)
        self.cmd(PLAY, 2)
        l, r = self.mix(38400)
        self.assertEqual(l, r)
        for f, k, want in ((300, MUS, HEAD), (600, MUS, HEAD), (1000, SFX, -4.10 + HEAD), (1500, SFX, -4.10 + HEAD)):
            self.assertAlmostEqual(tone(l[9600:28800], f, k), want - 6.02, delta=0.2, msg=f)
        self.cmd(M_VOL, 1, 50)
        l, r = self.mix(38400)
        self.assertEqual(l, r)
        self.assertAlmostEqual(tone(l[19200:], 300, MUS), HEAD - 12.04, delta=0.2)
        self.cmd(MONO, 0, 0)
        self.mix(17000)
        l, r = self.mix(19200)
        self.assertAlmostEqual(tone(l, 300, MUS), HEAD - 6.02, delta=0.2)
        self.assertLess(tone(l, 600, MUS), -50)

    def test_mono_keeps_mono_sounds(self):
        self.cmd(PLAY, 0)
        a = self.mix(24000)
        self.setUp()
        self.cmd(MONO, 0, 1)
        self.cmd(PLAY, 0)
        self.assertEqual(a, self.mix(24000))

    def test_song_switch_ignores_stale_commands(self):
        self.song(b"a", 1)
        self.mix(48000)
        # порядок sxeasy_play: стоп старої, нова, гучність нової, вивантаження старої
        self.cmd(M_STOP, 1)
        self.song(b"b", 2)
        self.cmd(M_VOL, 2, 100)
        self.cmd(M_STOP, 1)
        self.cmd(M_VOL, 1, 0)
        l, _ = self.mix(48000)
        self.assertAlmostEqual(level(l[9600:], 300 * MUS), HEAD - 6.02, delta=0.12)
        self.assertEqual((self.stats.song, self.stats.songs), (2, 2))
        self.cmd(M_STOP, 2)
        l, _ = self.mix(9600)
        self.assertEqual((max(map(abs, l[8:])), self.stats.song), (0, 0))

    def test_play_arrives_while_the_old_song_is_closing(self):
        # play26, кадр 8813: читач закривав файл після «стоп», тим часом прийшла «грай» — він відкривав порожню назву з іншого місця
        V, I, P, S = None, ctypes.c_int, ctypes.c_void_p, ctypes.c_char_p
        lib, opened, late = self.lib, [], []

        def close():
            if late:
                lib.snd_cmd(M_PLAY, 2, 1, late.pop())
        fn = lambda res, *a: ctypes.CFUNCTYPE(res, *a)
        cb = [fn(V, I)(lambda *a: None)] * 4 + [fn(V, P)(lambda *a: None), fn(V, I)(lambda *a: None), fn(V, P, I)(lambda *a: None), fn(I)(lambda: 0),
              fn(V, I, I)(lambda *a: None), fn(I, S)(lambda p: opened.append(p) or 0), fn(I, P, I)(lambda d, n: self.song_header(d, n)), fn(V, I)(lambda *a: None), fn(V)(close)]
        hw = (ctypes.c_void_p * len(cb))(*[ctypes.cast(c, ctypes.c_void_p).value for c in cb])
        mem = ctypes.create_string_buffer(1 << 20)
        lib.snd_cmd.argtypes = [I, I, I, S]
        lib.snd_init(hw, None, 0, mem)
        lib.snd_cmd(M_PLAY, 1, 1, b"old")
        lib.snd_reader()
        lib.snd_cmd(M_STOP, 1, 0, None)
        late.append(b"new")
        for _ in range(4):
            lib.snd_reader()
        self.assertEqual(opened, [b"old", b"new"])
        self.assertEqual(self.stats.song_errors, 0)

    def song_header(self, dst, n):
        with open(f"{self.tmp}/music/a.hms", "rb") as f:
            d = f.read(n)
        ctypes.memmove(dst, d, len(d))
        return len(d)

    def test_song_pause(self):
        self.song()
        self.mix(48000)
        self.cmd(M_PAUSE, 1)
        l, _ = self.mix(48000)
        self.assertEqual(max(map(abs, l)), 0)
        self.cmd(M_RESUME, 1)
        l, _ = self.mix(48000)
        self.assertAlmostEqual(level(l[19200:], 300 * MUS), HEAD, delta=0.12)   # у буфері ще до двох половин тиші

    def test_song_without_loop_ends(self):
        self.song(loop=0)
        l, _ = self.mix(192000)   # пісня — 2 с
        self.assertEqual(max(map(abs, l[150000:])), 0)
        self.assertEqual(self.stats.song, 0)

    def test_missing_and_truncated_song(self):
        self.song(b"none")
        l, _ = self.mix(9600)
        self.assertEqual((max(map(abs, l)), self.stats.song_errors), (0, 1))
        self.song(b"cut", 2)   # 150000 Б (0.78 с) з 385 тис.: те, що прочитано, дограє; далі — тиша, а не зациклений буфер
        l, _ = self.mix(192000)
        self.assertAlmostEqual(level(l[19200:28800], 300 * MUS), HEAD, delta=0.2)
        self.assertEqual((max(map(abs, l[8192 + 37500 + 600:])), self.stats.song_errors, self.stats.song), (0, 2, 0))
        self.song(b"a", 3)
        l, _ = self.mix(48000)
        self.assertAlmostEqual(level(l[9600:], 300 * MUS), HEAD, delta=0.12)


if __name__ == "__main__":
    unittest.main()
