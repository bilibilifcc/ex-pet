#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t storage_mount(void);
// 每个持续使用 FAT 的操作持有租约；关机或重启只有在全部租约释放后才能进行。
bool storage_acquire(void);
void storage_release(void);
bool storage_local_ready(void);
// No open files may remain; blocks new local leases until cancelled.
esp_err_t storage_begin_system_stop(void);
void storage_cancel_system_stop(void);
unsigned int storage_sector_count(void);
void *storage_load_font(const char *name, size_t *size);
#ifdef __cplusplus
}
#endif
