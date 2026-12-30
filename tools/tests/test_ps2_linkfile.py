"""Тести tools/ps2_linkfile.py: холодний порядок runtime.o (R1.9.2). Запуск:
python3 -I -m unittest discover -s tools/tests"""
import os
import re
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import ps2_linkfile as lf  # noqa: E402

LINKFILE = "SECTIONS {\n\t.text 0x00100000: {\n\t\t_ftext = . ;\n\t\t*(.text)\n\t\t*(.text.*)\n\t\tQUAD(0)\n\t} :text\n}\n"


def elf32(sections):
    """Мінімальний ELF32 LE з секціями [(ім'я, розмір)] (лише заголовки, без вмісту)"""
    names = [""] + [n for n, _ in sections] + [".shstrtab"]
    strtab = b""
    offs = []
    for n in names:
        offs.append(len(strtab))
        strtab += n.encode() + b"\0"
    shoff = 0x34 + len(strtab)
    hdr = bytearray(b"\x7fELF\x01\x01\x01" + b"\0" * 9)
    hdr += struct.pack("<HHIIIIIHHHHHH", 1, 8, 1, 0, 0, shoff, 0, 0x34, 0, 0, 40, len(names), len(names) - 1)
    sh = b""
    for k, n in enumerate(names):
        size = 0 if k == 0 else (len(strtab) if n == ".shstrtab" else sections[k - 1][1])
        off = 0x34 if n == ".shstrtab" else 0
        sh += struct.pack("<IIIIIIIIII", offs[k], 3 if n == ".shstrtab" else (1 if k else 0), 0, 0, off, size, 0, 0, 4, 0)
    return bytes(hdr) + strtab + sh


class ColdTests(unittest.TestCase):
    def test_text_sections(self):
        with tempfile.NamedTemporaryFile(suffix=".o", delete=False) as f:
            f.write(elf32([(".text.a", 0x10), (".text.b.constprop.0", 0x24), (".data", 8)]))
        try:
            self.assertEqual(lf.text_sections(f.name), {"a": 0x10, "b.constprop.0": 0x24})
        finally:
            os.unlink(f.name)

    def test_read_cold(self):
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
            f.write("# коментар\na 0x10/0x8\nb.part.0 0x20\n")
        try:
            self.assertEqual(lf.read_cold(f.name, debug=True), [("a", 0x10), ("b.part.0", 0x20)])
            self.assertEqual(lf.read_cold(f.name, debug=False), [("a", 0x8), ("b.part.0", 0x20)])
        finally:
            os.unlink(f.name)

    def test_make_cold(self):
        cold = [("a", 0x10), ("big", 0x8), ("gone", 0x18), ("c", 0x20)]
        secs = {"a": 0xc, "big": 0x10, "c": 0x20, "extra": 4, "hotf": 8, "hotf.part.0": 4}
        text, warn = lf.make_cold(LINKFILE, cold, secs, "runtime.o", ["alloc_log.o", "value.o"], {"hotf"})
        body = text[text.index("*(.text)"):text.index("QUAD")]
        order = re.findall(r"\*(\w+\.o)\(\.text\.\*\)|\*runtime\.o\(\.text\.([\w.]+)\)|\. = \. \+ (0x\w+)|"
                           r"\. = _hm_c\d+ \+ (0x\w+)", body)
        flat = [next(x for x in t if x) for t in order]
        # перед блоком — об'єкти до runtime.o; a — з резервом; big і gone — дірки свого розміру; c — на місці
        self.assertEqual(flat, ["alloc_log.o", "value.o", "a", "0x10", "0x8", "0x18", "c", "0x20"])
        self.assertIn("*(EXCLUDE_FILE(*runtime.o) .text.*)", body)
        # наприкінці — решта runtime.o, а за нею функції HM_TAIL (.text_tail.*), щоб вони нічого не зсували
        end = [s.strip() for s in body.rstrip().splitlines()[-2:]]
        self.assertEqual(end[0], "*(.text.*)   /* решта runtime.o — у кінці */")
        self.assertTrue(end[1].startswith("*(.text_tail.*)"))
        joined = "\n".join(warn)
        self.assertIn("big 0x10 > резерв 0x8", joined)
        self.assertIn("gone немає в runtime.o", joined)
        self.assertIn("extra (0x4) немає в списку", joined)
        self.assertNotIn("hotf", joined)   # гарячі (і їхні клони) — не попередження

    def test_make_cold_tail(self):
        text, _ = lf.make_cold(LINKFILE, [("a", 0x10)], {"a": 8}, "runtime.o", ["value.o"], (), ("objgrid.o",))
        self.assertIn("*(EXCLUDE_FILE(*runtime.o *objgrid.o) .text.*)", text)
        self.assertIn("/* решта runtime.o і objgrid.o — у кінці */", text)

    def test_read_hot_offset_per_build(self):
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
            f.write("a\n_hole_b 0x20/0x18\n@0x1a00/0x0bd0\nb\n@0x40\nc\n")
        try:
            self.assertEqual(lf.read_hot(f.name, debug=True), [("a", None), ("_hole_b", 0x20), ("@", 0x1a00),
                                                              ("b", None), ("@", 0x40), ("c", None)])
            self.assertEqual(lf.read_hot(f.name, debug=False)[2], ("@", 0xbd0))
        finally:
            os.unlink(f.name)

    def test_read_hot_clone_names(self):
        """Клони компілятора (ім'я.constprop.0) — окремими рядками, щоб закріпити їхній порядок; без резерву."""
        for text, ok in (("f.constprop.1\nf.constprop.0\nf\n", True), ("f.constprop.1 0x20\n", False), ("f..x\n", False)):
            with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
                f.write(text)
            try:
                if ok:
                    self.assertEqual([n for n, _ in lf.read_hot(f.name)], ["f.constprop.1", "f.constprop.0", "f"])
                else:
                    with self.assertRaises(SystemExit):
                        lf.read_hot(f.name)
            finally:
                os.unlink(f.name)

    def test_make_pins(self):
        base = ("SECTIONS {\n\t.text : {\n\t\t*(.text)\n\t\t*(.text.*)\n\t\tQUAD(0)\n\t} :text\n"
                "\t.rodata ALIGN(128): {\n\t\t*(.rodata)\n\t\t*(.rodata.*)\n\t}\n\t.sbss ALIGN(128) : {\n\t}\n}\n")
        text, _ = lf.make_cold(base, [("a", 0x10)], {"a": 8}, "runtime.o", ["value.o"], (), ("objgrid.o",))
        out = lf.make_pins(text, {"lib": 0xa28, "pad.o": 0xbc8, "rodata": 0xf80, "bss": 0xa00},
                           ["value.o", "runtime.o", "draw.o", "objgrid.o"], ["plat_gs.o", "pad.o"], ("objgrid.o",))
        pos = [out.index(s) for s in (
            "*/build/game/*.o(.text)", "((0xa28 - .) & 0x1FFF)", "\t\t*(.text)\n", "_hm_cold_end", "*/draw.o(.text.*)",
            "*/plat_gs.o(.text.*)", "((0xbc8 - .) & 0x1FFF)", "*/pad.o(.text.*)", "EXCLUDE_FILE(*runtime.o *objgrid.o)",
            ".rodata (ALIGN(0x1000) + 0xf80):", "*/plat_gs.o(.rodata.hm_cst)", "*/value.o(.rodata .rodata.*)", "\t\t*(.rodata)\n",
            ".sbss (ALIGN(0x1000) + 0xa00) :")]
        self.assertEqual(pos, sorted(pos))   # гра → закріплена фаза → решта; константи рушія — перед даними гри
        self.assertNotIn("*/objgrid.o(.text.*)", out)
        tabs = lf.make_pins(text, {"lib": 0, "rodata": 0xf80, "bss": 0, "tab1": 0xe90, "tab2": 0x158}, ["value.o", "runtime.o"], [])
        a, b, c = (tabs.index(x) for x in (". + ((0xf10 - .) & 0xFFF); *(.rodata.hm_tab1)", ". + ((0x1d8 - .) & 0xFFF); *(.rodata.hm_tab2)", "\t\t*(.rodata)\n"))
        self.assertTrue(a < b < c)   # таблиці гри — до решти її даних
        out = lf.make_pins(text, {"lib": 0xa28, "rodata": 0xf80, "bss": 0xa00}, ["value.o", "runtime.o"], [], (),
                           ("libz.a:deflate.c.o",))   # --lib-tail: нова залежність бібліотек — у кінець .text
        self.assertNotIn("\t\t*(.text)\n", out)
        self.assertLess(out.index("*(EXCLUDE_FILE(*libz.a:deflate.c.o) .text)"), out.index("*(.text_tail.*)"))
        self.assertLess(out.index("*(.text_tail.*)"), out.index("*libz.a:deflate.c.o(.text)"))
        ends = text[:text.rindex("}")] + "\t_end_bss = .;\n\n\t_end = . ;\n}\n"   # «heap»: початок купи
        out = lf.make_pins(ends, {"lib": 0, "rodata": 0, "bss": 0, "heap": 0x720}, ["value.o", "runtime.o"], [])
        self.assertIn("\t_end_bss = .;\n\n\t. = . + ((0x720 - .) & 0xFFF);\n\t_end = . ;\n", out)
        with self.assertRaises(SystemExit):
            lf.make_pins(text, {"lib": 0, "none.o": 0, "rodata": 0, "bss": 0}, ["value.o", "runtime.o"], [])

    def test_make_cold_needs_marker(self):
        with self.assertRaises(SystemExit):
            lf.make_cold("SECTIONS { }", [], {}, "runtime.o", [])


if __name__ == "__main__":
    unittest.main()
