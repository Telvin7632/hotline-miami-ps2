/* rt.h — те, що mc_save.c бере з рантайму (справжній потребує згенерованих заголовків гри) */
const char *gm_vfs_get(const char *name, unsigned long *size);
void gm_vfs_put(const char *name, const char *data, unsigned long size);
void gm_vfs_drop(const char *name);
extern void (*gm_vfs_persist_hook)(const char *name, const char *data, unsigned long size, int deleted);
