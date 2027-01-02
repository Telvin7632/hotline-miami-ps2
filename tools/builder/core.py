"""Збирач для Windows (R9.1): з власної копії гри (Steam або GOG) — образ диска або тека для флешки. Без Python, WSL і командного рядка.

Лише кроки; вікно й командний рядок — app.py. Рушій (tools, src, lang, рецепт, готові hm_audio і hmsnd.irx) лежить у теці engine, компілятор —
у toolchain поруч; усе похідне від гри — у engine/build. Скрипти з tools виконуються окремими процесами тієї самої програми (--run).
"""
import concurrent.futures
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

VERSION = "1.0.1"   # випуск порту: заголовок вікна, журнал, властивості .exe (make_dist.py)
EXE = "HotlineMiami_Original.exe"
WAD = "HotlineMiami_GL.wad"
# Видання, з яких збирач уміє збирати: різницю між ними знімає tools/gm7dec/editions.py. Обидва файли — з одного видання
EDITIONS = {"Steam": {EXE: "252b78b10d42e657255a2320879cd6fb24bee0cac1c25d691471c23e644e8399",
                      WAD: "a88f69054258c82d00868086fe3ab69ddb6231de6e766914feebb207f8d73b63"},
            "GOG": {EXE: "7ab75c3a72245cda4e0a09cba6296622391408c1c623770e528afd3a73514f48",
                    WAD: "5001f28936a13a43b3934f74fa3e1ab377837ae64f05c551e4bc3a9f94bf6085"}}
GOG_KEY = r"SOFTWARE\GOG.com\Games\1207659118"
SONGS = 23
ISO_NAME = "HMPS_000.01.Hotline Miami.iso"   # назва для OPL: код гри на початку
GAME_DIR = os.path.join("steamapps", "common", "hotline_miami")
JOB_RAM = 700 << 20   # одна компіляція займає до ≈ 400 МБ (objects_0.c)
WINDOWS = os.name == "nt"
FREE_NEED = 4 << 30   # музика 1.1 ГБ, образ 1.1 ГБ, решта — проміжне

# частки смуги поступу — за часом на ПК із 16 потоками
PHASES = (("check", 2), ("extract", 6), ("generate", 14), ("audio", 20), ("compile", 40), ("link", 8), ("output", 10))


class BuildError(Exception):
    """code — ключ тексту в app.py; detail — подробиці для журналу"""
    def __init__(self, code, detail=""):
        super().__init__(f"{code}: {detail}" if detail else code)
        self.code, self.detail = code, detail


class Cancelled(Exception):
    pass


# ---------------- де гра ----------------

def steam_dirs():
    """Тека клієнта й усі бібліотеки Steam"""
    out = []
    if WINDOWS:
        import winreg
        for root, key, val in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath"),
                               (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath")):
            try:
                with winreg.OpenKey(root, key) as k:
                    out.append(os.path.normpath(winreg.QueryValueEx(k, val)[0]))
            except OSError:
                pass
    for d in list(out):
        out += libraries(os.path.join(d, "steamapps", "libraryfolders.vdf"))
    seen, uniq = set(), []
    for d in out:
        if os.path.normcase(d) not in seen:
            seen.add(os.path.normcase(d))
            uniq.append(d)
    return uniq


def libraries(vdf):
    try:
        with open(vdf, encoding="utf-8", errors="replace") as f:
            return [os.path.normpath(m.replace("\\\\", "\\")) for m in re.findall(r'"path"\s+"([^"]+)"', f.read())]
    except OSError:
        return []


def gog_dirs():
    """Тека гри, встановленої з GOG: Galaxy і звичайний інсталятор пишуть той самий ключ"""
    out = []
    if WINDOWS:
        import winreg
        for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
            try:
                with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, GOG_KEY, 0, winreg.KEY_READ | view) as k:
                    out.append(os.path.normpath(winreg.QueryValueEx(k, "path")[0]))
            except OSError:
                pass
    return out


def find_game():
    """Спершу Steam: у виданні GOG немає японської"""
    for p in [os.path.join(d, GAME_DIR) for d in steam_dirs()] + gog_dirs():
        if os.path.isfile(os.path.join(p, EXE)):
            return p
    return ""


def find_steam_client(game, cache=os.path.join("achievementscache", "219150")):
    """Тека Steam із кешем значків досягнень або картинок бібліотеки (не обов'язкова)"""
    for d in steam_dirs() + [os.path.dirname(os.path.dirname(os.path.dirname(game)))]:
        if os.path.isdir(os.path.join(d, "appcache", cache)):
            return d
    return ""


def sha256(path, step=lambda n: None):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            d = f.read(1 << 20)
            if not d:
                return h.hexdigest()
            h.update(d)
            step(len(d))


def free_ram():
    if not WINDOWS:
        return 1 << 40
    import ctypes

    class Status(ctypes.Structure):
        _fields_ = [("n", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [(k, ctypes.c_ulonglong) for k in ("total", "avail", "tp", "ap", "tv", "av", "xv")]
    s = Status()
    s.n = ctypes.sizeof(s)
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s))
    return s.avail


# ---------------- збірка ----------------

class Builder:
    def __init__(self, home, game, log=print, progress=lambda phase, part, whole: None, jobs=0, python=None):
        """home — тека програми (engine, toolchain); python — чим виконувати скрипти, коли програма не запакована (тести)"""
        self.home, self.game = os.path.abspath(home), game
        self.root = os.path.join(self.home, "engine")
        self.log, self.progress = log, progress
        self.jobs = jobs or max(1, min(os.cpu_count() or 1, int(free_ram() // JOB_RAM)))
        self.python = python or [sys.executable, "--run"]
        self._stop = threading.Event()
        self._procs, self._lock = set(), threading.Lock()
        self.warnings = []   # ключі текстів app.py: гру зібрано, але не вийшло щось додаткове
        tc = os.path.join(self.home, "toolchain")
        self.tc = os.path.relpath(tc, self.root).replace("\\", "/")   # відносний: пробіли в шляху не потрапляють у команди
        self.env = dict(os.environ, PS2DEV=tc, PS2SDK=os.path.join(tc, "ps2sdk"), PATH=os.path.join(tc, "ee", "bin") + os.pathsep + os.environ.get("PATH", ""),
                        HM_AUDIO=os.path.join(self.root, "bin", "hm_audio" + (".exe" if WINDOWS else "")),
                        TMP=self.path("build", "tmp"), TEMP=self.path("build", "tmp"), TMPDIR=self.path("build", "tmp"), PYTHONUTF8="1")

    def path(self, *p):
        return os.path.join(self.root, *p)

    def cancel(self):
        self._stop.set()
        with self._lock:
            for p in self._procs:
                try:
                    p.kill()
                except OSError:
                    pass

    def _phase(self, name, part=0.0):
        if self._stop.is_set():
            raise Cancelled
        done = 0
        for n, w in PHASES:
            if n == name:
                self.progress(name, part, (done + w * min(1.0, part)) / sum(x for _, x in PHASES))
                return
            done += w

    def run(self, argv, code, on_line=None):
        """Команда в теці рушія; вивід — у журнал"""
        if self._stop.is_set():
            raise Cancelled
        kw = {"creationflags": 0x08000000} if WINDOWS else {}   # CREATE_NO_WINDOW
        try:
            with self._lock:
                p = subprocess.Popen(argv, cwd=self.root, env=self.env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **kw)
                self._procs.add(p)
        except OSError as e:
            raise BuildError(code, f"{argv[0]}: {e}") from e
        out = []
        try:
            for raw in p.stdout:
                line = raw.decode("utf-8", "replace").rstrip()
                out.append(line)
                self.log(line)
                if on_line:
                    on_line(line)
            rc = p.wait()
        finally:
            with self._lock:
                self._procs.discard(p)
        if self._stop.is_set():
            raise Cancelled
        if rc:
            raise BuildError(code, f"{' '.join(argv)[:300]}\n" + "\n".join(out[-30:]))
        return out

    def script(self, name, *args, code="internal", on_line=None):
        return self.run([*self.python, name, *args], code, on_line)

    def tool(self, argv):
        """Команда рецепта: {TC} → тулчейн, назва програми → її файл"""
        a = [x.replace("{TC}", self.tc) for x in argv]
        if a[0] == "python3":
            return [*self.python, *a[2:]]
        a[0] = self.path(self.tc, "ee", "bin", a[0] + (".exe" if WINDOWS else ""))
        a[0] = os.path.normpath(a[0])
        return a

    # --- кроки

    def check(self):
        self._phase("check")
        if not self.root.isascii():   # GCC для Windows не знаходить своїх файлів за шляхом з літерами поза ASCII
            raise BuildError("ascii", self.root)
        files = {n: os.path.join(self.game, n) for n in (EXE, WAD)}
        for n, p in files.items():
            if not os.path.isfile(p):
                raise BuildError("no_game", p)
        try:
            os.makedirs(self.path("build", "tmp"), exist_ok=True)
        except OSError as e:
            raise BuildError("readonly", str(e)) from e
        if shutil.disk_usage(self.root).free < FREE_NEED:
            raise BuildError("space", self.root)
        total, done = sum(map(os.path.getsize, files.values())), 0

        def step(n):
            nonlocal done
            done += n
            self._phase("check", done / total)
        got = {}
        for n, p in files.items():
            got[n] = sha256(p, step)
            self.log(f"{n}: sha256 {got[n]}")
        self.edition = next((e for e, h in EDITIONS.items() if h == got), None)
        if not self.edition:
            raise BuildError("version", f"{self.game}: " + ", ".join(f"{n} {h}" for n, h in got.items()))
        self.log(f"видання гри: {self.edition}")

    def extract(self):
        self._phase("extract")
        for d in ("extracted", "ps2"):
            shutil.rmtree(self.path("build", d), ignore_errors=True)
        for p in glob.glob(self.path("build", "game", "*.*")):   # тека music лишається: пісні не перекодовуються вдруге
            os.remove(p)
        client = find_steam_client(self.game)
        try:
            self.script("tools/gm7dec/steam_icons.py", *(["--steam", client] if client else []), "--fetch")
        except BuildError as e:   # немає мережі — досягнення без малюнків
            self.log("значків досягнень немає: " + e.detail[-300:])
            self.warnings.append("w_icons")
        self._phase("extract", 0.2)
        self.script("tools/gm7dec/extract_all.py", os.path.join(self.game, EXE), "--wad", os.path.join(self.game, WAD))

    def generate(self):
        for k, s in enumerate(("codegen_c", "pack_data", "pack_mc_icon")):
            self._phase("generate", k / 3)
            self.script(f"tools/gmlc/{s}.py")

    def audio(self):
        self._phase("audio")
        songs = glob.glob(os.path.join(self.game, "*.ogg"))
        if len(songs) != SONGS:
            raise BuildError("no_music", f"{self.game}: *.ogg — {len(songs)}")
        n = 0

        def line(s):
            nonlocal n
            if ".hms" in s:
                n += 1
                self._phase("audio", n / SONGS)
        self.script("tools/gmlc/pack_audio.py", "--music", self.game, "--jobs", str(self.jobs), on_line=line)

    def compile(self):
        self._phase("compile")
        with open(self.path("recipe.json"), encoding="utf-8") as f:
            rec = json.load(f)
        for d in rec["dirs"]:
            os.makedirs(self.path(d), exist_ok=True)
        os.makedirs(self.path("build", "ps2_iop"), exist_ok=True)
        shutil.copyfile(self.path("bin", "hmsnd.irx"), self.path("build", "ps2_iop", "hmsnd.irx"))
        # найбільші файли — першими, щоб останнім не лишився один довгий
        jobs = sorted(rec["compile"], key=lambda c: -self._source_size(c[0]))
        done = 0
        with concurrent.futures.ThreadPoolExecutor(self.jobs) as ex:
            fs = [ex.submit(lambda c=c: [self.run(self.tool(a), "compile") for a in c]) for c in jobs]
            try:
                for f in concurrent.futures.as_completed(fs):
                    f.result()
                    done += 1
                    self._phase("compile", done / len(fs))
            except BaseException:
                for f in fs:
                    f.cancel()
                raise
        for k, a in enumerate(rec["link"]):
            self._phase("link", k / len(rec["link"]))
            self.run(self.tool(a), "compile")
        self.out = self.path(rec["out"])

    def _source_size(self, a):
        p = self.path(a[a.index("-c") + 1]) if "-c" in a else ""
        return os.path.getsize(p) if os.path.isfile(p) else 0

    def files(self):
        g = self.path("build", "game")
        return [(os.path.join(self.out, "hm_packed.elf"), "hm_engine.elf"), (os.path.join(g, "sfx.bin"), "sfx.bin"), (os.path.join(g, "art.bin"), "art.bin")] + \
               [(p, "music/" + os.path.basename(p)) for p in sorted(glob.glob(os.path.join(g, "music", "*.hms")))]

    def iso(self, path):
        self._phase("output")
        try:
            os.makedirs(os.path.dirname(path), exist_ok=True)
        except OSError as e:
            raise BuildError("write", str(e)) from e
        self.script("tools/make_iso.py", "--elf", os.path.join(self.out, "hm_packed.elf"), "--game", self.path("build", "game"), "--out", path, code="write")
        return path

    def usb(self, folder):
        """Тека HM для uLaunchELF; незмінені файли не копіюються вдруге"""
        self._phase("output")
        files = self.files()
        total, done = sum(os.path.getsize(a) for a, _ in files), 0
        try:
            for src, rel in files:
                dst = os.path.join(folder, *rel.split("/"))
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if not (rel.startswith("music/") and same(src, dst)):
                    copy(src, dst + ".tmp", lambda n: self._phase("output", (done + n) / total))
                    os.replace(dst + ".tmp", dst)
                done += os.path.getsize(src)
        except OSError as e:
            raise BuildError("write", str(e)) from e
        return folder

    def art(self, opl=None, cover=None):
        """Обкладинка, фон і опис для Open PS2 Loader (opl — корінь флешки), обкладинка для друку (cover — PDF). Не вийшло — образ однаково готовий"""
        client, logos = find_steam_client(self.game, "librarycache"), os.path.join(self.home, "logos")
        try:
            self.script("tools/opl_art.py", *(["--steam", client] if client else []), "--fetch", *(["--logos", logos] if os.path.isdir(logos) else []),
                        *(["--opl", opl] if opl else []), *(["--print", cover] if cover else []))
        except BuildError as e:
            self.log("обкладинки немає: " + e.detail[-300:])
            self.warnings.append("w_art")
            return []
        return [os.path.join(opl, d) for d in ("ART", "CFG") if opl] + ([cover] if cover else [])

    def build(self, iso=None, usb=None, opl=None, cover=None):
        """iso — файл образу; opl — корінь флешки для Open PS2 Loader: образ стає в DVD, поруч ART і CFG; cover — PDF для друку"""
        t = time.time()
        self.warnings = []
        self.log(f"HotlinePS2Builder {VERSION}")
        for f in (self.check, self.extract, self.generate, self.audio, self.compile):
            f()
        out = [f(p) for f, p in ((self.iso, iso), (self.iso, opl and os.path.join(opl, "DVD", ISO_NAME)), (self.usb, usb)) if p]
        if opl or cover:
            out += self.art(opl, cover)
        self.log(f"готово за {time.time() - t:.0f} с: {', '.join(out)}")
        self.progress("done", 1.0, 1.0)
        return out


def same(a, b):
    """Той самий розмір і той самий вміст"""
    try:
        if os.path.getsize(a) != os.path.getsize(b):
            return False
        with open(a, "rb") as f, open(b, "rb") as g:
            while True:
                x, y = f.read(1 << 20), g.read(1 << 20)
                if x != y:
                    return False
                if not x:
                    return True
    except OSError:
        return False


def copy(src, dst, step):
    n = 0
    with open(src, "rb") as f, open(dst, "wb") as g:
        while True:
            d = f.read(1 << 20)
            if not d:
                break
            g.write(d)
            n += len(d)
            step(n)
