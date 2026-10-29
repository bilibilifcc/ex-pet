#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t storage_mount(void);
esp_err_t storage_export_usb(void);
// 每个持续使用 FAT 的操作持有租约；USB 交接只有在全部租约释放后才能进行。
bool storage_acquire(void);
void storage_release(void);
bool storage_local_ready(void);
bool storage_usb_ready(void);
unsigned int storage_sector_count(void);
unsigned int storage_sector_size(void);
esp_err_t storage_read_sectors(void *buffer, unsigned int sector, unsigned int count);
esp_err_t storage_write_sectors(const void *buffer, unsigned int sector, unsigned int count);
void *storage_load_font(const char *name, size_t *size);
#ifdef __cplusplus
}
#endif
