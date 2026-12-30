"""HotlinePS2Builder.exe — вікно збирача (R9.1); кроки — core.py.

    HotlinePS2Builder.exe                                   — вікно
    HotlinePS2Builder-cli.exe --cli [--game ТЕКА] [--iso ФАЙЛ] [--usb ТЕКА] [--jobs N]
    HotlinePS2Builder-cli.exe --run СКРИПТ [аргументи]      — внутрішнє: виконати скрипт рушія (замість python)
"""
import argparse
import locale
import os
import queue
import runpy
import sys
import threading
import traceback

if __package__ in (None, ""):
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from builder import core  # noqa: E402

FROZEN = getattr(sys, "frozen", False)
HOME = os.path.dirname(os.path.abspath(sys.executable)) if FROZEN else os.environ.get("HM_BUILDER_HOME", os.getcwd())
ISO_NAME = "HMPS_000.01.Hotline Miami.iso"   # назва для OPL: код гри на початку

TEXT = {
    "uk": {
        "title": "Hotline Miami для PlayStation 2 — збирач",
        "intro": "Збирає версію для PS2 з твоєї Steam-копії Hotline Miami. Файли гри нікуди не надсилаються.",
        "game": "Тека гри (Steam)", "browse": "Вибрати…", "out": "Що зробити",
        "iso": "Образ диска .iso — для OPL, PCSX2 або запису на DVD", "usb": "Тека HM на флешці — для uLaunchELF / wLaunchELF",
        "start": "Зібрати", "cancel": "Зупинити", "open": "Відкрити теку", "log": "Журнал",
        "found": "Гру знайдено.", "notfound": "Гру не знайдено. Установи Hotline Miami у Steam або вибери теку вручну.",
        "badfolder": "У цій теці немає " + core.EXE + ".",
        "pick_iso": "Куди зберегти образ", "pick_usb": "Вибери флешку або теку", "nothing": "Вибери, що зробити.",
        "check": "Перевіряю файли гри", "extract": "Дістаю дані гри", "generate": "Готую код і графіку", "audio": "Перекодовую звук і музику",
        "compile": "Компілюю", "link": "Складаю програму", "output": "Записую результат", "done": "Готово",
        "ok": "Готово:\n{}", "cancelled": "Зупинено.",
        "e_ascii": "Програма лежить у теці, шлях до якої має літери поза латиницею:\n{}\nПеренеси її, наприклад, у C:\\HotlinePS2Builder.",
        "e_no_game": "Немає файла гри:\n{}",
        "e_version": "Це інша версія гри, ніж та, для якої зроблено збирач. У Steam: Властивості → Встановлені файли → Перевірити цілісність.",
        "e_no_music": "У теці гри не всі файли музики (*.ogg). Перевір цілісність файлів гри у Steam.",
        "e_space": "Замало місця на диску: потрібно 4 ГБ.\n{}", "e_readonly": "У теку програми не можна записувати. Перенеси її в іншу теку.\n{}",
        "e_compile": "Помилка компіляції. Подробиці — у журналі.", "e_write": "Не вдалося записати результат.\n{}",
        "e_internal": "Внутрішня помилка. Подробиці — у журналі.", "logfile": "Журнал збережено: {}",
        "close": "Збірка ще триває. Зупинити й вийти?",
    },
    "en": {
        "title": "Hotline Miami for PlayStation 2 — builder",
        "intro": "Builds the PS2 version from your own Steam copy of Hotline Miami. Your game files are not sent anywhere.",
        "game": "Game folder (Steam)", "browse": "Browse…", "out": "What to make",
        "iso": "Disc image (.iso) for OPL, PCSX2 or a DVD", "usb": "HM folder on a USB stick for uLaunchELF / wLaunchELF",
        "start": "Build", "cancel": "Stop", "open": "Open folder", "log": "Log",
        "found": "Game found.", "notfound": "Game not found. Install Hotline Miami in Steam or pick the folder yourself.",
        "badfolder": "There is no " + core.EXE + " in this folder.",
        "pick_iso": "Save the disc image as", "pick_usb": "Pick a USB stick or a folder", "nothing": "Pick what to make.",
        "check": "Checking the game files", "extract": "Extracting game data", "generate": "Preparing code and graphics", "audio": "Converting sound and music",
        "compile": "Compiling", "link": "Linking", "output": "Writing the result", "done": "Done",
        "ok": "Done:\n{}", "cancelled": "Stopped.",
        "e_ascii": "The path to this program has non-Latin letters:\n{}\nMove it, for example, to C:\\HotlinePS2Builder.",
        "e_no_game": "A game file is missing:\n{}",
        "e_version": "This is not the game version the builder was made for. In Steam: Properties → Installed Files → Verify integrity.",
        "e_no_music": "Some music files (*.ogg) are missing from the game folder. Verify the game files in Steam.",
        "e_space": "Not enough disk space: 4 GB needed.\n{}", "e_readonly": "The program folder is read-only. Move it to another folder.\n{}",
        "e_compile": "Compilation failed. See the log for details.", "e_write": "Could not write the result.\n{}",
        "e_internal": "Internal error. See the log for details.", "logfile": "Log saved: {}",
        "close": "The build is still running. Stop it and quit?",
    },
}


def language():
    if core.WINDOWS:
        import ctypes
        return "uk" if ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3FF == 0x22 else "en"
    return "uk" if (locale.getlocale()[0] or "").startswith("uk") else "en"


def message(t, e):
    if isinstance(e, core.Cancelled):
        return t["cancelled"]
    if isinstance(e, core.BuildError):
        return t["e_" + e.code].format(e.detail.split("\n")[0])
    return t["e_internal"]


class LogFile:
    """Журнал поруч із програмою (або в тимчасовій теці, якщо туди не можна писати)"""
    def __init__(self):
        import tempfile
        for d in (HOME, tempfile.gettempdir()):
            try:
                self.path = os.path.join(d, "HotlinePS2Builder.log")
                self.f = open(self.path, "w", encoding="utf-8")
                return
            except OSError:
                continue
        self.path, self.f = "", None

    def __call__(self, line):
        if self.f:
            self.f.write(line + "\n")
            self.f.flush()


def make_builder(game, log, progress, jobs=0):
    # у вікна без консолі немає stdout — скрипти виконує консольний двійник із тієї самої теки
    python = [os.path.join(HOME, "HotlinePS2Builder-cli.exe"), "--run"] if FROZEN else [sys.executable, "-X", "utf8", "-I"]
    return core.Builder(HOME, game, log, progress, jobs, python)


def cli(argv):
    ap = argparse.ArgumentParser(prog="HotlinePS2Builder --cli")
    ap.add_argument("--game", default="")
    ap.add_argument("--iso")
    ap.add_argument("--usb")
    ap.add_argument("--jobs", type=int, default=0)
    a = ap.parse_args(argv)
    t, log, last = TEXT[language()], LogFile(), [None]

    def progress(phase, part, whole):
        if phase != last[0]:
            last[0] = phase
            print(f"[{whole * 100:3.0f} %] {t[phase]}", flush=True)
    try:
        out = make_builder(a.game or core.find_game(), log, progress, a.jobs).build(a.iso and os.path.abspath(a.iso), a.usb and os.path.abspath(a.usb))
        print(t["ok"].format("\n".join(out)))
        return 0
    except Exception as e:
        log(traceback.format_exc())
        print(message(t, e), "\n" + t["logfile"].format(log.path), file=sys.stderr)
        return 1


def gui():
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
    t = TEXT[language()]
    if core.WINDOWS:
        import ctypes
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except (AttributeError, OSError):
            pass
    root = tk.Tk()
    root.title(t["title"])
    ico = os.path.join(HOME, "engine", "bin", "builder.ico")
    if core.WINDOWS and os.path.isfile(ico):
        root.iconbitmap(ico)
    q, state = queue.Queue(), {"b": None, "out": []}
    f = ttk.Frame(root, padding=16)
    f.grid(sticky="nsew")
    root.columnconfigure(0, weight=1)
    root.rowconfigure(0, weight=1)
    f.columnconfigure(0, weight=1)
    ttk.Label(f, text=t["intro"], wraplength=640, justify="left").grid(row=0, column=0, columnspan=2, sticky="w", pady=(0, 12))
    ttk.Label(f, text=t["game"]).grid(row=1, column=0, sticky="w")
    game = tk.StringVar(value=core.find_game())
    entry = ttk.Entry(f, textvariable=game, width=80)
    entry.grid(row=2, column=0, sticky="ew", padx=(0, 8))
    note = ttk.Label(f)
    note.grid(row=3, column=0, columnspan=2, sticky="w", pady=(2, 12))

    def has_game():
        return os.path.isfile(os.path.join(game.get(), core.EXE))

    def refresh(*_):
        note.config(text=t["found"] if has_game() else t["badfolder"] if game.get() else t["notfound"])
        start.config(state="normal" if has_game() or state["b"] else "disabled")

    def browse():
        d = filedialog.askdirectory(initialdir=game.get() or None, title=t["game"])
        if d:
            game.set(os.path.normpath(d))
    pick = ttk.Button(f, text=t["browse"], command=browse)
    pick.grid(row=2, column=1, sticky="e")
    ttk.Label(f, text=t["out"]).grid(row=4, column=0, sticky="w")
    iso, usb = tk.BooleanVar(value=True), tk.BooleanVar(value=False)
    c1 = ttk.Checkbutton(f, text=t["iso"], variable=iso)
    c2 = ttk.Checkbutton(f, text=t["usb"], variable=usb)
    c1.grid(row=5, column=0, columnspan=2, sticky="w")
    c2.grid(row=6, column=0, columnspan=2, sticky="w", pady=(0, 12))
    bar = ttk.Progressbar(f, maximum=1000)
    bar.grid(row=7, column=0, columnspan=2, sticky="ew")
    status = ttk.Label(f, text="")
    status.grid(row=8, column=0, columnspan=2, sticky="w", pady=(4, 8))
    box = tk.Text(f, height=10, width=80, state="disabled", wrap="none", font=("Consolas", 9))
    box.grid(row=9, column=0, columnspan=2, sticky="nsew")
    f.rowconfigure(9, weight=1)
    row = ttk.Frame(f)
    row.grid(row=10, column=0, columnspan=2, sticky="e", pady=(12, 0))
    show = ttk.Button(row, text=t["open"], state="disabled", command=lambda: os.startfile(os.path.dirname(state["out"][0]) if os.path.isfile(state["out"][0]) else state["out"][0]))
    show.grid(row=0, column=0, padx=(0, 8))

    def work(b, p_iso, p_usb, log):
        try:
            q.put(("end", b.build(p_iso, p_usb), None, log.path))
        except BaseException as e:
            log(traceback.format_exc())
            q.put(("end", None, e, log.path))

    def on_start():
        if state["b"]:
            state["b"].cancel()
            start.config(state="disabled")
            return
        if not (iso.get() or usb.get()):
            messagebox.showinfo(t["title"], t["nothing"])
            return
        p_iso = p_usb = None
        if iso.get():
            p_iso = filedialog.asksaveasfilename(title=t["pick_iso"], initialfile=ISO_NAME, defaultextension=".iso", filetypes=[("ISO", "*.iso")])
            if not p_iso:
                return
        if usb.get():
            p_usb = filedialog.askdirectory(title=t["pick_usb"])
            if not p_usb:
                return
            p_usb = os.path.join(p_usb, "HM")
        log = LogFile()

        def both(line):
            log(line)
            q.put(("log", line))
        b = make_builder(game.get(), both, lambda *a: q.put(("progress", *a)))
        state["b"] = b
        for w in (entry, pick, c1, c2, show):
            w.config(state="disabled")
        start.config(text=t["cancel"])
        threading.Thread(target=work, args=(b, p_iso and os.path.normpath(p_iso), p_usb and os.path.normpath(p_usb), log), daemon=True).start()
    start = ttk.Button(row, text=t["start"], command=on_start)
    start.grid(row=0, column=1)

    def finish(out, err, path):
        state["b"] = None
        for w in (entry, pick, c1, c2):
            w.config(state="normal")
        start.config(text=t["start"])
        refresh()
        if out:
            state["out"] = out
            show.config(state="normal")
            messagebox.showinfo(t["title"], t["ok"].format("\n".join(out)))
        else:
            bar.config(value=0)
            status.config(text=message(t, err).split("\n")[0])
            if not isinstance(err, core.Cancelled):
                messagebox.showerror(t["title"], message(t, err) + ("\n\n" + t["logfile"].format(path) if path else ""))

    def poll():
        lines = []
        while True:
            try:
                m = q.get_nowait()
            except queue.Empty:
                break
            if m[0] == "log":
                lines.append(m[1])
            elif m[0] == "progress":
                bar.config(value=int(m[3] * 1000))
                status.config(text=t[m[1]] + ("…" if m[1] != "done" else ""))
            else:
                finish(*m[1:])
        if lines:
            box.config(state="normal")
            box.insert("end", "\n".join(lines) + "\n")
            if int(box.index("end-1c").split(".")[0]) > 2000:
                box.delete("1.0", "1000.0")
            box.see("end")
            box.config(state="disabled")
        root.after(80, poll)

    def on_close():
        if state["b"]:
            if not messagebox.askyesno(t["title"], t["close"]):
                return
            state["b"].cancel()
        root.destroy()
    root.protocol("WM_DELETE_WINDOW", on_close)
    game.trace_add("write", refresh)
    refresh()
    poll()
    root.minsize(600, 420)
    root.mainloop()
    return 0


def main():
    for s in (sys.stdout, sys.stderr):
        if s is not None:
            s.reconfigure(encoding="utf-8", errors="replace")
    a = sys.argv[1:]
    if a[:1] == ["--run"]:
        sys.argv = a[1:]
        sys.path[0:0] = [os.path.dirname(os.path.abspath(a[1]))]
        runpy.run_path(a[1], run_name="__main__")
        return 0
    if a[:1] == ["--cli"]:
        return cli(a[1:])
    return gui()


if __name__ == "__main__":
    sys.exit(main())
