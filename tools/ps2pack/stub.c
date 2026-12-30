/*
 * stub.c — розпакувальник гри на PS2 (tools/pack_elf.py): ELF, що складається з цього коду й стиснутого (deflate) образу пам'яті гри.
 *
 * Лежить вище за гру (stub.ld), розпаковує її на місце й переходить на її точку входу з тими самими регістрами a0 і sp, які отримав сам, —
 * гра не відрізняє такого запуску від звичайного. Без ExecPS2 (так робить ps2-packer): після PS2Link той знищує потік PS2Link на EE, і консоль
 * доводиться перезапускати руками (docs/PITFALLS.md).
 */
#include <stddef.h>
#include <zlib.h>

typedef unsigned int u32;
extern const unsigned char pk_data[];
extern const u32 pk_info[4];   /* довжина стиснутого, куди, розмір образу, точка входу (pack_elf.py) */

static unsigned char s_heap[65536] __attribute__((aligned(16)));   /* стан inflate ≈ 10 КБ і вікно 32 КБ */
static u32 s_at;
static voidpf z_alloc(voidpf o, uInt n, uInt size) {
    u32 at = s_at;
    (void)o;
    s_at = (at + n * size + 15u) & ~15u;
    return s_at <= sizeof s_heap ? s_heap + at : 0;
}
static void z_free(voidpf o, voidpf p) { (void)o; (void)p; }

/* zutil.o посилається на них у типових виділеннях, яких тут немає; справжні потягли б усю newlib */
void *malloc(size_t n) { (void)n; return 0; }
void free(void *p) { (void)p; }

static void flush_cache(int op) {   /* системний виклик 0x64: 0 — D-кеш у пам'ять, 2 — I-кеш недійсний */
    register int a0 __asm__ ("$4") = op;
    register int v1 __asm__ ("$3") = 0x64;
    __asm__ volatile ("syscall" : "+r"(a0), "+r"(v1) : : "$2", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "memory");
}

/* → точка входу гри; 0 — образ зіпсований */
u32 pk_unpack(void) {
    static z_stream z;
    int r;
    s_at = 0;
    z.next_in = (Bytef *)pk_data; z.avail_in = pk_info[0];
    z.next_out = (Bytef *)pk_info[1]; z.avail_out = pk_info[2];
    z.zalloc = z_alloc; z.zfree = z_free;
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return 0;
    r = inflate(&z, Z_FINISH);
    flush_cache(0);
    flush_cache(2);
    return r == Z_STREAM_END && !z.avail_out ? pk_info[3] : 0;
}
