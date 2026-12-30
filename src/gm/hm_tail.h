#ifndef HM_TAIL_H
#define HM_TAIL_H
/* Новий код / змінні, що не мають зсувати решту (R1.9.2: зсув констант .rodata платформи на 32 байти коштував бою +0.12 мс):
 * функція — у кінці .text (tools/ps2_linkfile.py), змінна — у проміжку вирівнювання після .sdata (у .bss вона зсунула б початок купи). На ПК — звичайне розміщення. */
#ifdef _EE
#define HM_TAIL2(n) __attribute__((noinline, noclone, section(".text_tail." #n)))
#define HM_TAIL1(n) HM_TAIL2(n)
#define HM_TAIL HM_TAIL1(__LINE__)
#define HM_BSS_TAIL __attribute__((section(".sdata.hm_tail")))
#else
#define HM_TAIL __attribute__((noinline))
#define HM_BSS_TAIL
#endif
#endif
