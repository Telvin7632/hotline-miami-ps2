"""Друга половина make_dist.sh — під Python для Windows 3.14 (tarfile читає .zst): тулчейн без зайвого, .exe (PyInstaller), .zip.

Поточна тека — HM_BUILDER_DL: dl/ — завантажені архіви (бракує — завантажуються), stage/ — що складено, venv/ — PyInstaller і Pillow.
"""
import ast
import fnmatch
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

GH = "https://github.com/ps2dev/ps2dev/releases/download/v2.0.0/"
MSYS = "https://repo.msys2.org/mingw/mingw32/"
# (назва файла, адреса, sha256): ps2dev — той самий реліз, що й у WSL (GCC 15.2.0); DLL для його cc1.exe — MSYS2
PINNED = [
    ("ps2dev-windows-v2.0.0.tar.gz", GH + "ps2dev-windows-latest.tar.gz", "bab98ee210c62aa3bd98d9bdda2af3f92a628e6e3d63e4b52f243ae56e3eb4ce"),
    *[(n, MSYS + n, h) for n, h in (
        ("mingw-w64-i686-gmp-6.3.0-3-any.pkg.tar.zst", "6a2f81259f99f8f03542ac9ce87633e8c9afa501038f75618b94c3eb51c5ae90"),
        ("mingw-w64-i686-isl-0.28-2-any.pkg.tar.zst", "48cbbb606599a3ccdfe9e8694d3b845bca626c0faab49f5ee8a6a2d8dfbb4f33"),
        ("mingw-w64-i686-libgcc-16.2.0-9-any.pkg.tar.zst", "58d0473de2bf6e7a016719a1224558a5ab7422216b9cbefaf44c3e5ab5952863"),
        ("mingw-w64-i686-libiconv-1.19.1-1-any.pkg.tar.zst", "8a964a13dfef42c867e55706f70741b0bd392e12a3531399c7ede8754f3a8900"),
        ("mingw-w64-i686-libwinpthread-14.0.0.r861.g1ab7bf398-1-any.pkg.tar.zst", "25df7bacf595059c8c9c81f812a3c2eb39a78d6ac7b7e78623c56e23d1f2df2a"),
        ("mingw-w64-i686-mpc-1.4.1-1-any.pkg.tar.zst", "200e0a7612c2b667507a03d08b51f45e12db8bfc076fd5185f7c58f2c8a9acde"),
        ("mingw-w64-i686-mpfr-4.2.2-5-any.pkg.tar.zst", "64d1bd0624a452c8190d3dbe9b664661d0fe49b2baa96fda45d5c299853ac7b5"),
        ("mingw-w64-i686-zstd-1.6.0-1-any.pkg.tar.zst", "d88ba147b8bc9b5522510c279f44e9b7528fae4d657acd02562b2187cd799b28"))]]
DLLS = {"libgmp-10.dll", "libisl-23.dll", "libgcc_s_dw2-1.dll", "libiconv-2.dll", "libwinpthread-1.dll", "libmpc-3.dll", "libmpfr-6.dll", "libzstd.dll"}
T, V = "mips64r5900el-ps2-elf", "15.2.0"
LIBS = "{c,g,m,gcc,kernel,cglue,pthread,pthreadglue,pad,patches,mc,cdvd,z,gskit,dmakit}"
KEEP = [f"ee/bin/{T}-{{gcc,objcopy}}.exe", f"ee/{T}/bin/{{as,ld}}.exe", f"ee/libexec/gcc/{T}/{V}/{{cc1,collect2,lto1,lto-wrapper}}.exe",
        f"ee/libexec/gcc/{T}/{V}/liblto_plugin.dll", f"ee/lib/gcc/{T}/{V}/crt*.o", f"ee/lib/gcc/{T}/{V}/libgcc.a", f"ee/lib/gcc/{T}/{V}/include/*",
        f"ee/lib/gcc/{T}/{V}/include-fixed/*", f"ee/{T}/lib/crt0.o", f"ee/{T}/lib/ldscripts/*", f"ee/{T}/include/*", f"ee/{T}/lib/lib{LIBS}.a",
        f"ps2sdk/ee/lib/lib{LIBS}.a", "ps2sdk/ee/include/*", "ps2sdk/ee/startup/*", "ps2sdk/common/include/*", "ps2sdk/ports/lib/libz.a",
        "ps2sdk/ports/include/{zlib,zconf}.h", "ps2sdk/iop/irx/*.irx", "gsKit/include/*", f"gsKit/lib/lib{LIBS}.a", "ps2sdk/LICENSE",
        "ps2sdk/ports/share/doc/zlib/zlib/LICENSE"]
DROP = [f"ee/{T}/include/c++/*"]
HERE = os.path.dirname(os.path.abspath(__file__))


def expand(p):
    i = p.find("{")
    if i < 0:
        return [p]
    j = p.index("}")
    return [p[:i] + x + p[j + 1:] for x in p[i + 1:j].split(",")]


def fetch():
    os.makedirs("dl", exist_ok=True)
    for name, url, want in PINNED:
        p = os.path.join("dl", name)
        if not os.path.isfile(p):
            print("завантажую", url, flush=True)
            urllib.request.urlretrieve(url, p + ".part")
            os.replace(p + ".part", p)
        with open(p, "rb") as f:
            h = hashlib.file_digest(f, "sha256").hexdigest()
        if h != want:
            raise SystemExit(f"{name}: sha256 {h}, очікувалось {want}")


def toolchain(dst, lic):
    keep = [q for p in KEEP for q in expand(p)]
    n = size = 0
    with tarfile.open(os.path.join("dl", PINNED[0][0])) as t:
        for m in t:
            rel = m.name.removeprefix("ps2dev/")
            if not (m.isfile() or m.islnk()) or not any(fnmatch.fnmatchcase(rel, k) for k in keep) or any(fnmatch.fnmatchcase(rel, k) for k in DROP):
                continue
            p = os.path.join(dst, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                shutil.copyfileobj(t.extractfile(m), f)
            n += 1
            size += os.path.getsize(p)
    got = set()
    for name, _, _ in PINNED[1:]:
        with tarfile.open(os.path.join("dl", name)) as t:
            for m in t:
                b = os.path.basename(m.name)
                if b in DLLS:
                    got.add(b)
                    out = os.path.join(dst, "ee", "bin", b)
                elif "/licenses/" in m.name and m.isfile():
                    out = os.path.join(lic, name.split("-")[3] + "-" + b)
                else:
                    continue
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with open(out, "wb") as f:
                    shutil.copyfileobj(t.extractfile(m), f)
    if got != DLLS:
        raise SystemExit(f"немає DLL: {sorted(DLLS - got)}")
    print(f"тулчейн: {n} файлів, {size / 1e6:.0f} МБ")


def modules(engine):
    """Модулі стандартної бібліотеки й Pillow, які імпортують скрипти рушія: PyInstaller їх сам не бачить (скрипти — дані, --run)"""
    out = set()
    for d, _, names in os.walk(os.path.join(engine, "tools")):
        for n in names:
            if n.endswith(".py"):
                with open(os.path.join(d, n), encoding="utf-8") as f:
                    for x in ast.walk(ast.parse(f.read())):
                        if isinstance(x, ast.Import):
                            out |= {a.name for a in x.names}
                        elif isinstance(x, ast.ImportFrom) and not x.level:
                            out |= {x.module} | {f"{x.module}.{a.name}" for a in x.names if x.module == "PIL"}
    return sorted(m for m in out if m.split(".")[0] in sys.stdlib_module_names | {"PIL"} and m != "__future__")


SPEC = """
hidden = {hidden!r}
a = Analysis([{app!r}], pathex=[{path!r}], hiddenimports=hidden, excludes=["numpy", "setuptools", "pip"], noarchive=False)
pyz = PYZ(a.pure)
utf8 = [("X utf8", None, "OPTION")]
gui = EXE(pyz, a.scripts, utf8, exclude_binaries=True, name="HotlinePS2Builder", console=False, upx=False, icon={icon!r}, version={ver!r})
cli = EXE(pyz, a.scripts, utf8, exclude_binaries=True, name="HotlinePS2Builder-cli", console=True, upx=False, icon={icon!r}, version={ver!r})
coll = COLLECT(gui, cli, a.binaries, a.datas, upx=False, name="HotlinePS2Builder")
"""
VERSION = """VSVersionInfo(ffi=FixedFileInfo(filevers=({nums}), prodvers=({nums})), kids=[StringFileInfo([StringTable('040904B0', [
StringStruct('FileDescription', 'Hotline Miami PS2 builder'), StringStruct('FileVersion', '{ver}'), StringStruct('ProductName', 'HotlinePS2Builder'),
StringStruct('OriginalFilename', 'HotlinePS2Builder.exe')])]), VarFileInfo([VarStruct('Translation', [1033, 1200])])])"""


def version():
    with open(os.path.join(HERE, "core.py"), encoding="utf-8") as f:
        return re.search(r'^VERSION = "([\d.]+)"', f.read(), re.M)[1]


def freeze(stage):
    work = os.path.abspath(os.path.join("stage", "pyi"))
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    ver = os.path.join(work, "version.txt")
    with open(ver, "w", encoding="utf-8") as f:
        v = version()
        f.write(VERSION.replace("{nums}", ", ".join((v.split(".") + ["0"] * 4)[:4])).replace("{ver}", v))
    spec = os.path.join(work, "builder.spec")
    with open(spec, "w", encoding="utf-8") as f:
        f.write(SPEC.format(hidden=modules(os.path.join(stage, "engine")), app=os.path.join(HERE, "app.py"), path=os.path.dirname(HERE),
                            icon=os.path.join(stage, "engine", "bin", "builder.ico"), ver=ver))
    py = os.path.join("venv", "Scripts", "python.exe")
    if not os.path.isfile(py):
        subprocess.run([sys.executable, "-m", "venv", "venv"], check=True)
        subprocess.run([py, "-m", "pip", "install", "--disable-pip-version-check", "-q", "pyinstaller==6.22.3", "pillow==13.0.0"], check=True)
    subprocess.run([py, "-X", "utf8", "-m", "PyInstaller", "--noconfirm", "--log-level", "WARN", "--distpath", os.path.join(work, "dist"), "--workpath",
                    os.path.join(work, "build"), spec], check=True)
    out = os.path.join(work, "dist", "HotlinePS2Builder")
    for n in os.listdir(out):
        shutil.move(os.path.join(out, n), os.path.join(stage, n))


def icon(path):
    """Рожевий ромб на темному тлі; без малюнків гри: збирач поширюється, а вони — ні (маска Річарда на значку збереження — з копії гравця)"""
    code = f"""
from PIL import Image, ImageDraw
im = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle((4, 4, 252, 252), 44, fill=(24, 10, 40, 255))
d.polygon([(128, 34), (222, 128), (128, 222), (34, 128)], fill=(255, 40, 150, 255))
d.polygon([(128, 34), (222, 128), (128, 128)], fill=(255, 120, 200, 255))
d.polygon([(34, 128), (128, 222), (128, 128)], fill=(170, 10, 120, 255))
d.polygon([(128, 80), (176, 128), (128, 176), (80, 128)], fill=(0, 230, 240, 255))
im.save({path!r}, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
"""
    subprocess.run([os.path.join("venv", "Scripts", "python.exe"), "-X", "utf8", "-c", code], check=True)


def pack(stage):
    path = os.path.abspath("HotlinePS2Builder.zip")
    with zipfile.ZipFile(path + ".part", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for d, dirs, names in os.walk(stage):
            dirs.sort()
            for n in sorted(names):
                p = os.path.join(d, n)
                z.write(p, os.path.relpath(p, os.path.dirname(stage)))
    os.replace(path + ".part", path)
    return path


def main():
    stage = os.path.abspath(os.path.join("stage", "HotlinePS2Builder"))
    fetch()
    toolchain(os.path.join(stage, "toolchain"), os.path.join(stage, "licenses"))
    if "--stage" in sys.argv:
        return
    icon(os.path.join(stage, "engine", "bin", "builder.ico"))
    freeze(stage)
    shutil.copyfile(os.path.join(HERE, "README.txt"), os.path.join(stage, "README.txt"))
    path = pack(stage)
    print(f"{path}: {os.path.getsize(path) / 1e6:.0f} МБ")


if __name__ == "__main__":
    main()
