/*
 * alloc_log.h — єдиний журнал відмов розподілу пам'яті (R1.9.3) для рантайму й платформ.
 * Модуль автономний (лише stdio), тож його лінкують і тестові обв'язки окремих модулів.
 *
 * Виклик — у кожному місці, де malloc / calloc / realloc / memalign повернув NULL і код іде далі
 * (пропускає дію, повертає помилку, звільняє кеш і повторює — тоді лише якщо й повтор не вдався).
 * Журнал: «[mem] alloc fail #N: що (байтів)» у stderr — перші 16 відмов, далі кожна 256-та;
 * лічильник і останнє місце — для рядка stat PS2 і підсумку hm_headless.
 */
#ifndef HM_ALLOC_LOG_H
#define HM_ALLOC_LOG_H

void gm_alloc_fail(const char *what, unsigned long bytes);
unsigned long gm_alloc_fail_count(void);
const char *gm_alloc_fail_last(void);   /* "-" — відмов не було */

#endif
