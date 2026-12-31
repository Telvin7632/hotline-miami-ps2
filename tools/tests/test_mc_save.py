"""Збереження на Memory Card (D-91): src/platform/ps2/mc_save.c над моделлю карти (mc_fake) — без даних гри й без консолі.

Головне: вимкнення живлення на будь-якій команді запису лишає старе або нове збереження, а чуже не псується.
"""

import ctypes
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FAKE = os.path.join(ROOT, "tools", "tests", "mc_fake")
CC = os.environ.get("CC", "cc")
DIR = b"/HOTLINE_PS2"
SAVES, VOLUME, ACH = b"saves.dat", b"volume.dat", b"achievements.dat"
PS2, PS1 = 2, 1


@unittest.skipUnless(shutil.which(CC), "немає компілятора C")
class McSave(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cls.so = os.path.join(cls.tmp, "mc.so")
        r = subprocess.run([CC, "-std=gnu99", "-O1", "-g", "-DHM_DEBUG", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", "-Wl,-Bsymbolic", "-I", FAKE,
                            "-I", os.path.join(ROOT, "src", "gm"), "-I", os.path.join(ROOT, "src", "platform", "ps2"), "-o", cls.so,
                            os.path.join(ROOT, "src", "platform", "ps2", "mc_save.c"), os.path.join(FAKE, "mc_fake.c"), "-lz"],
                           capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stderr)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp)

    def setUp(self):
        path = os.path.join(self.tmp, self.id() + ".so")   # своя копія: статичні змінні з нуля
        shutil.copy(self.so, path)
        self.c = ctypes.CDLL(path)
        self.c.fk_data.restype = ctypes.POINTER(ctypes.c_ubyte)
        z = struct.pack("<I", 5000) + zlib.compress(bytes(5000), 9)
        self.assertLessEqual(len(z), 64)
        (ctypes.c_ubyte * 64).in_dll(self.c, "hm_mc_icon")[:len(z)] = z
        self.c.fk_power()

    # --- допоміжне
    def var(self, n):
        return ctypes.c_int.in_dll(self.c, n)

    def card(self, port=0, kb=8000, kind=PS2, formatted=1, blank=1):
        self.c.fk_insert(port, kind, formatted, kb, blank)

    def boot(self):
        self.c.fk_power()
        return self.c.mc_save_load()

    def vfs(self):
        n = self.var("fk_vfs_n").value
        names = (ctypes.c_char * 32 * 8).in_dll(self.c, "fk_vfs_name")
        sizes = (ctypes.c_uint * 8).in_dll(self.c, "fk_vfs_size")
        data = (ctypes.c_char * 1024 * 8).in_dll(self.c, "fk_vfs_data")
        return {names[k].value: data[k].raw[:sizes[k]] for k in range(n)}

    def write(self, name, data, ticks=400):
        self.c.fk_write(name, data, len(data))
        self.c.fk_ticks(ticks)

    def file(self, port, name):
        n = self.c.fk_size(port, DIR + b"/" + name)
        return bytes(self.c.fk_data(port, DIR + b"/" + name)[:n]) if n >= 0 else None

    def saved(self, data=b"111\r\n222"):
        """карта з одним збереженням"""
        self.card()
        self.boot()
        self.write(SAVES, data)
        self.assertIsNotNone(self.file(0, b"save.0"))

    def tearDown(self):
        self.assertEqual(self.var("fk_overlap").value, 0, "дві команди libmc одночасно")

    # --- тести
    def test_new_card(self):
        self.card()
        self.assertEqual(self.boot(), 0)
        self.assertEqual(self.vfs(), {})
        self.assertEqual(self.c.fk_files(0), 0)   # доки гра нічого не зберегла, карту не змінено
        self.write(SAVES, b"100\r\n100")
        self.assertEqual(len(self.file(0, b"icon.sys")), 964)
        self.assertEqual(len(self.file(0, b"icon.icn")), 5000)
        self.write(VOLUME, b"50.00\r\n100.00\r\n1\r\n1")
        self.write(ACH, b"01")
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs(), {SAVES: b"100\r\n100", VOLUME: b"50.00\r\n100.00\r\n1\r\n1", ACH: b"01"})

    def test_format(self):
        self.saved(b"abc")
        d = self.file(0, b"save.0")
        self.assertEqual(len(d), 2048)
        magic, seq, n, crc = struct.unpack_from("<4sIII", d)
        self.assertEqual((magic, seq), (b"HMS1", 1))
        self.assertEqual(d[16:16 + n], b"\x09saves.dat\x03\x00abc" + b"\x08icon.ver\x01\x004")
        self.assertEqual(crc, zlib.crc32(d[4:12] + d[16:16 + n]))

    def test_copies_alternate(self):
        self.saved(b"A")
        first = self.file(0, b"save.0")
        self.write(SAVES, b"B")
        self.assertEqual(self.file(0, b"save.0"), first)
        self.write(SAVES, b"C")
        self.assertNotEqual(self.file(0, b"save.0"), first)
        self.assertEqual([struct.unpack_from("<I", self.file(0, b"save.%d" % k), 4)[0] for k in (0, 1)], [3, 2])
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"C")

    def test_same_content_not_written(self):
        self.saved(b"A")
        n = self.var("fk_writes").value
        self.write(SAVES, b"A")
        self.write(b"mask.nfo", b"3")
        self.assertEqual(self.var("fk_writes").value, n)

    def test_several_files_one_write(self):
        self.saved(b"A")
        n = self.var("fk_writes").value
        self.write(SAVES, b"B", 5)
        self.write(ACH, b"1", 400)
        self.assertEqual(self.var("fk_writes").value, n + 1)
        self.boot()
        self.assertEqual(self.vfs(), {SAVES: b"B", ACH: b"1"})

    def test_change_during_write(self):
        self.saved(b"A")
        for t in range(30, 60):   # друга зміна — у будь-який момент першого запису
            old, new = b"x%d" % t, b"y%d" % t
            self.write(SAVES, old, t)
            self.write(SAVES, new)
            self.boot()
            self.assertEqual(self.vfs()[SAVES], new)

    def test_power_cut(self):
        """Вимкнення на кожній команді й після різної кількості записаних байтів"""
        for start in (1, 2, 3):   # скільки збережень уже було
            cut = 0
            while True:
                done = False
                for nbytes in (0, 1, 15, 17, 100, 512, 2047):
                    self.card()
                    self.boot()
                    for k in range(start):
                        self.write(SAVES, b"old%d" % k)
                    self.var("fk_cut_at").value = self.var("fk_cmds").value + cut
                    self.var("fk_cut_bytes").value = nbytes
                    self.write(SAVES, b"new" * 60)
                    done = not self.var("fk_dead").value
                    self.assertEqual(self.boot(), 1, (start, cut, nbytes))
                    got = self.vfs()[SAVES]
                    self.assertIn(got, (b"old%d" % (start - 1), b"new" * 60), (start, cut, nbytes))
                    if done:
                        self.assertEqual(got, b"new" * 60)
                    self.write(SAVES, b"after")   # далі збереження працює
                    self.boot()
                    self.assertEqual(self.vfs()[SAVES], b"after")
                if done:
                    break
                cut += 1
            self.assertGreaterEqual(cut, 4)

    def test_power_cut_first_save(self):
        """Перший запис обірвано: гра починається заново, а наступне збереження вдається"""
        for cut in range(14):
            self.card()
            self.boot()
            self.var("fk_cut_at").value = cut + self.var("fk_cmds").value
            self.var("fk_cut_bytes").value = 700
            self.write(SAVES, b"first")
            self.assertIn(self.boot(), (0, 1))
            self.write(SAVES, b"second")
            self.assertEqual(self.boot(), 1, cut)
            self.assertEqual(self.vfs()[SAVES], b"second")
            self.assertEqual(len(self.file(0, b"icon.icn")), 5000)

    def old_icon(self):
        """збереження без «icon.ver» — значок попередньої версії"""
        self.saved(b"A")
        d = bytearray(self.file(0, b"save.0"))
        n = struct.unpack_from("<I", d, 8)[0] - 13
        struct.pack_into("<II", d, 8, n, zlib.crc32(bytes(d[4:8]) + struct.pack("<I", n) + bytes(d[16:16 + n])))
        p = self.c.fk_data(0, DIR + b"/save.0")
        for k, v in enumerate(d):
            p[k] = v
        ic = self.c.fk_data(0, DIR + b"/icon.icn")
        ic[0] = 0x55

    def test_old_icon_stays_on_a_full_card(self):
        """Застарів лише значок, а місця на новий немає: гра все одно зберігається, значок лишається старий"""
        self.old_icon()
        self.card(kb=18, blank=0)
        self.assertEqual(self.boot(), 1)
        self.write(SAVES, b"B")
        self.assertEqual(self.file(0, b"icon.icn")[0], 0x55)
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"B")

    def test_old_icon_replaced(self):
        """Значок попередньої версії переписується з першим збереженням, лише раз"""
        self.old_icon()
        self.assertEqual(self.boot(), 1)
        n = self.var("fk_writes").value
        self.write(SAVES, b"B")
        self.assertEqual(self.file(0, b"icon.icn"), bytes(5000))
        self.assertEqual(self.var("fk_writes").value, n + 3)
        self.write(SAVES, b"C")
        self.assertEqual(self.var("fk_writes").value, n + 4)

    def test_damaged_copy(self):
        self.saved(b"A")
        self.write(SAVES, b"B")
        p = self.c.fk_data(0, DIR + b"/save.1")
        p[28] ^= 4   # байт вмісту: 16 заголовка + «\x09saves.dat» + довжина + «B»
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"A")
        self.write(SAVES, b"C")   # замінює пошкоджену
        self.boot()
        self.assertEqual(self.vfs()[SAVES], b"C")

    def test_no_card(self):
        self.assertEqual(self.boot(), -1)
        self.write(SAVES, b"A", 3000)
        self.card()   # вставлено пізніше: наступна зміна вже зберігається
        self.write(SAVES, b"A")
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"A")

    def test_second_port(self):
        self.saved(b"A")
        self.c.fk_swap()
        self.card(1, blank=0)
        self.card(0)
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"A")
        self.write(SAVES, b"B")
        self.assertEqual(self.c.fk_files(0), 0)
        self.boot()
        self.assertEqual(self.vfs()[SAVES], b"B")

    def test_foreign_cards_untouched(self):
        for kind, formatted in ((PS1, 1), (PS2, 0)):
            self.card(0, kind=kind, formatted=formatted)
            self.assertEqual(self.boot(), -1)
            self.write(SAVES, b"A", 3000)
            self.assertEqual(self.c.fk_files(0), 0)

    def test_full_card(self):
        self.card(kb=12)
        self.assertEqual(self.boot(), -1)
        self.write(SAVES, b"A", 3000)
        self.assertEqual(self.c.fk_files(0), 0)

    def test_detect_glitch(self):
        self.saved(b"A")
        self.c.fk_power()
        self.var("fk_glitch").value = 2
        self.assertEqual(self.c.mc_save_load(), 1)

    def copies(self):
        return [self.file(0, b"save.%d" % k) for k in (0, 1)]

    def seqs(self):
        return [struct.unpack_from("<I", d, 4)[0] if d else None for d in self.copies()]

    def bad(self, *names):
        """карта не віддає файл (код відмови), доки його не перезаписано"""
        b = (ctypes.c_char * 64 * 2).in_dll(self.c, "fk_bad")
        for k in range(2):
            b[k].value = DIR + b"/" + names[k] if k < len(names) else b""

    def test_read_glitch(self):
        """Поодинокі відмови відкриття чи читання на старті: завантажується найновіша копія, нічого не губиться"""
        for what in ("fk_open_glitch", "fk_read_glitch"):
            for n in (1, 2):
                self.card()
                self.boot()
                for k in range(5):
                    self.write(SAVES, b"old%d" % k)
                self.c.fk_power()
                self.var(what).value = n
                self.assertEqual(self.c.mc_save_load(), 1, (what, n))
                self.assertEqual(self.vfs()[SAVES], b"old4", (what, n))
                self.write(SAVES, b"new")
                self.assertEqual(self.seqs(), [5, 6])
                self.boot()
                self.assertEqual(self.vfs()[SAVES], b"new")

    def test_unreadable_save_not_overwritten(self):
        """Карта на старті не читається зовсім: гра починається без збереження, але наявного не перезаписує — ні поки карта
        не читається, ні коли знову читається"""
        for what in ("fk_open_glitch", "fk_read_glitch"):
            self.card()
            self.boot()
            for k in range(5):
                self.write(SAVES, b"old%d" % k)
            before = self.copies()
            self.c.fk_power()
            self.var(what).value = 1 << 30
            self.assertEqual(self.c.mc_save_load(), 0)
            self.assertEqual(self.vfs(), {})
            self.write(SAVES, b"100", 3000)
            self.assertEqual(self.copies(), before, what)
            self.var(what).value = 0
            self.write(SAVES, b"101", 3000)
            self.c.fk_finish()
            self.assertEqual(self.copies(), before, what)
            self.assertEqual(self.boot(), 1)
            self.assertEqual(self.vfs()[SAVES], b"old4")

    def test_unreadable_during_game(self):
        """Карту вийняли й вставили, перше читання не вдалося: це не «порожня карта» — номер копії не починається з 1"""
        for what in ("fk_open_glitch", "fk_read_glitch"):
            for n in (1, 7, 40):
                self.card()
                self.boot()
                for k in range(5):
                    self.write(SAVES, b"old%d" % k)
                self.c.fk_remove(0)
                self.c.fk_ticks(5)
                self.card(blank=0)
                self.var(what).value = n
                self.write(SAVES, b"x", 3000)
                self.var(what).value = 0
                self.assertIn(self.seqs(), ([5, 6], [5, 4]), (what, n))
                self.write(SAVES, b"new", 3000)
                self.assertGreater(max(self.seqs()), 5)
                self.assertEqual(self.boot(), 1)
                self.assertEqual(self.vfs()[SAVES], b"new", (what, n))

    def test_broken_copy_replaced(self):
        """Одну копію карта не віддає: гра йде з другої, наступний запис замінює ту, що не читається"""
        for broken, left in ((0, b"B"), (1, b"C")):
            self.card()
            self.boot()
            for v in (b"A", b"B", b"C"):   # save.0 — C, save.1 — B
                self.write(SAVES, v)
            self.bad(b"save.%d" % broken)
            self.assertEqual(self.boot(), 1)
            self.assertEqual(self.vfs()[SAVES], left)
            good = self.copies()[1 - broken]
            self.write(SAVES, b"new")
            self.assertEqual(self.copies()[1 - broken], good)
            self.assertEqual(self.boot(), 1)
            self.assertEqual(self.vfs()[SAVES], b"new")

    def test_broken_first_save(self):
        """На карті лише save.0, і карта його не віддає: не чіпаємо й поруч не пишемо — інакше старіше сховалося б за новим"""
        self.saved(b"A")
        before = self.copies()
        self.bad(b"save.0")
        self.assertEqual(self.boot(), 0)
        self.write(SAVES, b"B", 3000)
        self.assertEqual(self.copies(), before)
        self.bad()                               # знову читається
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"A")

    def test_both_copies_damaged(self):
        """Обидві копії читаються, але вміст зіпсований: зберігати нічого — карта працює далі, як порожня"""
        self.saved(b"A")
        self.write(SAVES, b"B")
        for k in (0, 1):
            self.c.fk_data(0, DIR + b"/save.%d" % k)[28] ^= 4
        self.assertEqual(self.boot(), 0)
        self.write(SAVES, b"new")
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"new")

    def test_both_copies_broken(self):
        """Обидві копії не читаються: не перезаписуємо жодної"""
        self.saved(b"A")
        self.write(SAVES, b"B")
        before = self.copies()
        self.bad(b"save.0", b"save.1")
        self.assertEqual(self.boot(), 0)
        self.write(SAVES, b"new", 3000)
        self.assertEqual(self.copies(), before)

    def test_card_removed_and_back(self):
        self.saved(b"A")
        self.c.fk_remove(0)
        self.write(SAVES, b"B", 200)
        self.card(blank=0)
        self.c.fk_ticks(1000)
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"B")

    def test_card_back_after_give_up(self):
        self.saved(b"A")
        self.c.fk_remove(0)
        self.write(SAVES, b"B", 5000)
        self.card(blank=0)
        self.c.fk_finish()   # EXIT GAME
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"B")

    def test_other_save_not_overwritten(self):
        self.saved(b"theirs")
        self.c.fk_swap()     # у порту 2 — чужа карта
        self.c.fk_remove(1)
        self.saved(b"mine")
        self.c.fk_swap()
        before = [self.file(0, b"save.%d" % k) for k in (0, 1)]
        self.write(SAVES, b"mine2", 3000)
        self.c.fk_finish()
        self.assertEqual([self.file(0, b"save.%d" % k) for k in (0, 1)], before)

    def test_replaced_by_blank_card(self):
        self.saved(b"A")
        self.card()   # інша, порожня
        self.write(SAVES, b"B")
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"B")

    def test_import_from_file(self):
        """--save разом із --mc на порожній карті: файл з ПК переноситься на неї, далі гра пише в обидва місця"""
        self.card()
        self.c.fk_power()
        self.c.fk_next(1)
        self.c.gm_vfs_put(SAVES, b"fromPC", ctypes.c_ulong(6))
        self.c.mc_save_load()
        self.assertEqual(self.vfs(), {SAVES: b"fromPC"})
        self.c.fk_ticks(400)
        self.assertEqual(self.c.fk_next(0), 0)   # у файл ПК — лише записи гри
        self.write(VOLUME, b"50")
        self.assertEqual(self.c.fk_next(0), 1)
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs(), {SAVES: b"fromPC", VOLUME: b"50"})

    def test_save_on_the_card_beats_the_file(self):
        """--save разом із --mc, а на карті вже є збереження (play29): карту не змінено, гра починає з неї, файл на ПК оновлено"""
        self.saved(b"card")
        self.write(ACH, b"1")
        before = [self.file(0, n) for n in (b"save.0", b"save.1")]
        self.c.fk_power()
        self.c.fk_next(1)
        self.c.gm_vfs_put(SAVES, b"old file", ctypes.c_ulong(8))
        self.c.gm_vfs_put(VOLUME, b"77", ctypes.c_ulong(2))   # на карті такого файла немає
        self.assertEqual(self.c.mc_save_load(), 1)
        self.assertEqual(self.vfs(), {SAVES: b"card", ACH: b"1"})
        self.assertEqual(self.c.fk_next(0), 2)                # обидва файли карти — на ПК
        self.c.fk_ticks(400)
        self.assertEqual([self.file(0, n) for n in (b"save.0", b"save.1")], before)
        self.write(SAVES, b"card+1")
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs(), {SAVES: b"card+1", ACH: b"1"})

    # --- вибір карти (D-96)
    NONE, BAD, FULL, FREE, SAVE, UNREAD = range(6)
    ASK_NO, ASK_SLOT, ASK_SAVE, ASK_NOWHERE, ASK_FAILED = range(5)
    USE, LOAD, OVERWRITE = range(3)
    E_GONE, E_FULL, E_OTHER = 1, 2, 3
    LEVELS7 = b"1" + b"0" * 25 + b"\r\n" + b"1" * 7 + b"0" * 13 + b"\r\nrest"

    def slots(self):
        """екран карт: [(стан, рівнів, наше)], куди пише гра"""
        self.c.mc_save_open(1)
        self.c.fk_ticks(400)
        out, cur, need = (ctypes.c_int * 8)(), ctypes.c_int(), ctypes.c_int()
        self.assertEqual(self.c.mc_save_slots(out, ctypes.byref(cur), ctypes.byref(need)), 1)
        self.assertGreater(need.value, 5)
        return [(out[k], out[k + 2], out[k + 3]) for k in (0, 4)], cur.value

    def swap(self):
        """карти поміняно місцями, обидві вставлено"""
        self.c.fk_swap()
        self.card(0, blank=0); self.card(1, blank=0)

    def two_cards(self, a, b):
        """два збереження: a — у слоті 1, b — у слоті 2"""
        self.saved(b)
        self.c.fk_swap()
        self.c.fk_remove(1)
        self.saved(a)
        self.card(1, blank=0)

    def two_saves(self):
        self.two_cards(self.LEVELS7, b"FIRST")
        self.assertEqual(self.boot(), 1)

    def test_ask_two_free_cards(self):
        self.card(0); self.card(1)
        self.assertEqual(self.boot(), 0)
        self.assertEqual(self.c.mc_save_ask(), self.ASK_SLOT)
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NO)   # питання — одне на запуск
        self.assertEqual([k[0] for k in self.slots()[0]], [self.FREE, self.FREE])
        self.c.mc_save_pick(1, self.USE)
        self.c.mc_save_open(0)
        self.write(SAVES, b"X")
        self.assertIsNone(self.file(0, b"save.0"))
        self.assertIsNotNone(self.file(1, b"save.0"))
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NO)   # далі збереження знаходиться саме

    def test_nothing_written_before_the_answer(self):
        """Меню пише нове збереження ще до відповіді гравця (scrLoadUnlocked): карта, якої він не вибрав, лишається чистою."""
        self.card(0); self.card(1)
        self.boot()
        self.c.mc_save_ask()
        self.write(SAVES, b"X", 1000)
        self.assertEqual((self.c.fk_files(0), self.c.fk_files(1), self.c.mc_save_busy()), (0, 0, 0))
        self.assertEqual(self.slots()[1], -1)
        self.c.mc_save_pick(1, self.USE)
        self.assertEqual(self.c.mc_save_busy(), 1)
        self.c.mc_save_open(0)
        self.c.fk_ticks(300)
        self.assertEqual(self.c.fk_files(0), 0)
        self.assertIn(b"X", self.file(1, b"save.0"))

    def test_no_question_when_clear(self):
        self.card(1)
        self.boot()
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NO)   # одна карта з місцем
        self.saved()
        self.card(1)
        self.boot()
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NO)   # одне збереження

    def test_two_saves(self):
        self.two_saves()
        self.assertEqual(self.vfs()[SAVES], self.LEVELS7)     # до відповіді — слот 1
        self.assertEqual(self.c.mc_save_ask(), self.ASK_SAVE)
        self.assertEqual(self.slots(), ([(self.SAVE, 7, 1), (self.SAVE, 0, 0)], -1))   # до відповіді — нікуди
        other = self.file(0, b"save.0")
        self.assertEqual(self.c.mc_save_pick(1, self.LOAD), 1)
        self.assertEqual(self.vfs(), {SAVES: b"FIRST"})
        self.assertEqual(self.slots()[1], 1)
        self.c.mc_save_open(0)
        self.write(SAVES, b"MORE")
        self.assertEqual(self.file(0, b"save.0"), other)      # перша карта не змінилась
        self.assertIn(b"MORE", self.file(1, b"save.1"))

    def test_load_drops_missing_files(self):
        self.saved(b"ONLY")
        self.swap()
        self.card(0)
        self.boot()
        self.c.mc_save_pick(0, self.USE)
        self.write(ACH, b"01")
        self.assertEqual(self.c.mc_save_pick(1, self.LOAD), 1)
        self.assertEqual(self.vfs(), {SAVES: b"ONLY"})        # досягнень тієї карти немає — старі не лишаються

    def test_overwrite(self):
        self.two_saves()
        seq = struct.unpack_from("<I", self.file(1, b"save.0"), 4)[0]
        self.slots()
        self.assertEqual(self.c.mc_save_pick(1, self.OVERWRITE), 0)
        self.c.mc_save_open(0)
        self.c.fk_ticks(200)
        self.assertIn(b"FIRST", self.file(1, b"save.0"))      # попередня копія лишається до наступного запису
        d = self.file(1, b"save.1")
        self.assertIn(self.LEVELS7, d)
        self.assertEqual(struct.unpack_from("<I", d, 4)[0], seq + 1)

    def test_no_place(self):
        self.card(0, kb=5)
        self.boot()
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NOWHERE)
        self.assertEqual([k[0] for k in self.slots()[0]], [self.FULL, self.NONE])
        self.card(1)                                          # карту вставлено, поки екран відкрито
        self.assertEqual([k[0] for k in self.slots()[0]], [self.FULL, self.FREE])
        self.c.mc_save_pick(1, self.USE)
        self.write(SAVES, b"X")
        self.assertIsNotNone(self.file(1, b"save.0"))
        self.card(1, kind=PS1)
        self.card(0, formatted=0)
        self.assertEqual([k[0] for k in self.slots()[0]], [self.BAD, self.BAD])

    def test_play_without_saving(self):
        self.card(0); self.card(1)
        self.boot()
        self.c.mc_save_pick(-1, self.USE)
        self.write(SAVES, b"X")
        self.assertEqual((self.c.fk_files(0), self.c.fk_files(1), self.c.mc_save_busy()), (0, 0, 0))
        self.assertEqual(self.c.mc_save_ask(), self.ASK_SLOT)
        self.assertEqual(self.slots()[1], -1)
        self.c.mc_save_pick(0, self.USE)                      # передумав: зберігається все, що вже є
        self.c.fk_ticks(300)
        self.assertIn(b"X", self.file(0, b"save.0"))

    def test_resume_same_card(self):
        self.saved(b"A")
        self.c.mc_save_pick(-1, self.USE)
        self.write(SAVES, b"B")
        self.assertEqual(self.slots(), ([(self.SAVE, 0, 1), (self.NONE, 0, 0)], -1))
        self.c.mc_save_pick(0, self.USE)
        self.c.fk_ticks(300)
        self.assertIn(b"B", self.file(0, b"save.1"))
        self.assertIn(b"A", self.file(0, b"save.0"))

    def failed(self):
        slot = ctypes.c_int()
        return self.c.mc_save_failed(ctypes.byref(slot)), slot.value

    def test_failure_is_reported(self):
        self.saved(b"A")
        self.c.mc_save_ask()
        self.assertEqual(self.failed()[0], 0)
        self.c.fk_remove(0)
        self.c.fk_write(SAVES, b"B", 1)
        self.assertEqual(self.c.mc_save_busy(), 1)            # значок — уже з чекання
        self.c.fk_ticks(60)
        self.assertEqual(self.failed(), (self.E_GONE, 0))
        self.assertEqual(self.c.mc_save_busy(), 0)
        self.assertEqual(self.c.mc_save_ask(), self.ASK_NO)   # ще пробує
        self.c.fk_ticks(2000)
        self.assertEqual(self.failed()[0], 0)                 # повідомлення сховалось
        self.assertEqual(self.c.mc_save_ask(), self.ASK_FAILED)
        self.card(1)
        self.slots()
        self.c.mc_save_pick(1, self.USE)
        self.c.mc_save_open(0)
        self.c.fk_ticks(300)
        self.assertIn(b"B", self.file(1, b"save.0"))
        self.assertEqual((self.c.mc_save_ask(), self.failed()[0], self.c.mc_save_busy()), (self.ASK_NO, 0, 0))

    def test_failure_full_and_other(self):
        self.card(0, kb=5)
        self.boot()
        self.c.fk_write(SAVES, b"B", 1)
        self.c.fk_ticks(60)
        self.assertEqual(self.failed(), (self.E_FULL, -1))
        self.two_cards(b"MINE", b"OTHER+")
        self.assertEqual(self.boot(), 1)
        self.swap()                                           # карти поміняно місцями під час гри
        self.write(SAVES, b"NEW", 100)
        self.assertEqual(self.failed(), (self.E_OTHER, 0))
        self.assertEqual(self.c.mc_save_ask(), self.ASK_FAILED)
        self.assertEqual([k[0::2] for k in self.slots()[0]], [(self.SAVE, 0), (self.SAVE, 0)])

    def test_select_returns_480i(self):
        for v, want in ((b"50.00\r\n100.00\r\n1\r\n1", b"50.00\r\n100.00\r\n1\r\n0"), (b"100.00\r\n100.00", b"100.00\r\n100.00")):
            self.card()
            self.boot()
            self.write(VOLUME, v)
            self.boot()
            self.c.mc_save_480i()
            self.assertEqual(self.vfs()[VOLUME], want)
            self.c.fk_ticks(400)
            self.boot()
            self.assertEqual(self.vfs()[VOLUME], want)

    def test_finish_flushes(self):
        self.saved(b"A")
        self.write(SAVES, b"B", 1)
        self.c.fk_finish()
        self.assertEqual(self.boot(), 1)
        self.assertEqual(self.vfs()[SAVES], b"B")


class McIcon(unittest.TestCase):
    """Генератор значка (tools/gmlc/pack_mc_icon.py)"""

    def setUp(self):
        sys.path.insert(0, os.path.join(ROOT, "tools"))
        from gmlc import pack_mc_icon
        self.m = pack_mc_icon
        self.pic = [[(255, 16 * (x - 4), 8 * y, 255) if 4 <= x < 12 and 5 <= y < 15 and not (x > 8 and y < 8) else (0, 0, 0, 0)
                     for x in range(20)] for y in range(20)]

    @unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "extracted", "sprites", "sprMasksBig")), "немає build/extracted")
    def test_richard(self):
        """Маска Річарда з копії гри: вміщується в текстуру й не важча за звичайні значки карт"""
        pic = self.m.richard()
        self.assertLessEqual(max(len(pic), len(pic[0])), self.m.TEX)
        for line in (pic[0], pic[-1], [r[0] for r in pic], [r[-1] for r in pic]):   # без порожніх полів
            self.assertTrue(any(p[3] for p in line))
        self.assertLess(len(self.m.icon(pic)), 64 << 10)

    def test_icon_sys(self):
        d = self.m.icon_sys("HOTLINE MIAMI", "icon.icn")
        self.assertEqual((len(d), d[:4]), (964, b"PS2D"))
        self.assertEqual(d[192:218].decode("shift_jis"), "ＨＯＴＬＩＮＥ　ＭＩＡＭＩ")
        self.assertEqual(struct.unpack_from("<H", d, 6)[0], 26)
        for at in (260, 324, 388):
            self.assertEqual(d[at:at + 64].rstrip(b"\0"), b"icon.icn")

    def test_icon(self):
        d = self.m.icon(self.pic)
        magic, shapes, kind, one, n = struct.unpack_from("<IIIfI", d)
        self.assertEqual((magic, shapes, kind, one, n % 3), (0x10000, 1, 0x0F, 1.0, 0))
        v = [struct.unpack_from("<4h4h2h4B", d, 20 + 24 * k) for k in range(n)]
        # площа передньої грані = кількість непрозорих пікселів
        k = self.m.HEIGHT * 4096 / 10
        area = 0.0
        for t in range(0, n, 3):
            a, b, c = v[t:t + 3]
            if a[6] == 4096:
                area += abs((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])) / 2
        self.assertAlmostEqual(area / k / k, 8 * 10 - 3 * 3, places=1)
        self.assertEqual((min(p[1] for p in v), max(p[1] for p in v)), (round(-self.m.HEIGHT * 4096), 0))
        # анімація й текстура
        at = 20 + 24 * n + 20 + 16
        size, = struct.unpack_from("<I", d, at)
        self.assertEqual(at + 4 + size, len(d))
        w, tex, k = struct.unpack_from("<%dH" % (size // 2), d, at + 4), [], 0
        while k < len(w):
            if w[k] & 0x8000:
                c = 0x10000 - w[k]
                tex += w[k + 1:k + 1 + c]
                k += 1 + c
            else:
                tex += [w[k + 1]] * w[k]
                k += 2
        self.assertEqual(len(tex), 128 * 128)
        self.assertEqual(tex[10 * 128 + 6], 0x8000 | (80 >> 3) << 10 | (32 >> 3) << 5 | 31)


if __name__ == "__main__":
    unittest.main()
