/* libmc.h — модель Memory Card для tools/tests/test_mc_save.py: ті самі імена й числа, що в PS2SDK (libmc.h, libmc-common.h). */
#ifndef FAKE_LIBMC_H
#define FAKE_LIBMC_H
#define MC_WAIT 0
#define MC_NOWAIT 1
#define sceMcFileAttrReadable 0x01
#define sceMcFileAttrWriteable 0x02
#define sceMcFileCreateFile 0x0200
#define sceMcTypePS2 2
#define sceMcResNoEntry (-4)
int mcGetInfo(int port, int slot, int *type, int *free, int *format);
int mcOpen(int port, int slot, const char *name, int mode);
int mcClose(int fd);
int mcRead(int fd, void *buffer, int size);
int mcWrite(int fd, const void *buffer, int size);
int mcMkDir(int port, int slot, const char *name);
int mcSync(int mode, int *cmd, int *result);
#endif
