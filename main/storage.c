#include "storage.h"
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "ff.h"
#include <stdio.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"

static const char *TAG = "storage";
static sdmmc_card_t card_data;
static sdmmc_card_t *card;
static sd_pwr_ctrl_handle_t power;
static BYTE drive = FF_DRV_NOT_USED;
static char drive_path[8];
static atomic_bool fs_mounted;
static unsigned leases;
static bool system_stopping;
static portMUX_TYPE ownership = portMUX_INITIALIZER_UNLOCKED;

bool storage_acquire(void) {
    portENTER_CRITICAL(&ownership);
    bool ok = fs_mounted && !system_stopping;
    if (ok) ++leases;
    portEXIT_CRITICAL(&ownership);
    return ok;
}
void storage_release(void) {
    portENTER_CRITICAL(&ownership);
    if (leases) --leases;
    portEXIT_CRITICAL(&ownership);
}
bool storage_local_ready(void) {
    portENTER_CRITICAL(&ownership);
    bool ok = fs_mounted && !system_stopping;
    portEXIT_CRITICAL(&ownership);
    return ok;
}

esp_err_t storage_mount(void)
{
    // origin/main：SD 卡 Slot 0 与 C5 Slot 1 共用 Host，先初始化 Hosted。
    sd_pwr_ctrl_ldo_config_t ldo = {.ldo_chan_id = 4};
    esp_err_t ret = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &power);
    if (ret != ESP_OK) return ret;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    host.pwr_ctrl_handle = power;
    host.flags |= SDMMC_HOST_FLAG_DEINIT_ARG;
    host.deinit_p = sdmmc_host_deinit_slot;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = 43; slot.cmd = 44;
    slot.d0 = 39; slot.d1 = 40; slot.d2 = 41; slot.d3 = 42;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    bool host_started = false;
    ret = host.init();
    if (ret != ESP_OK) goto fail;
    host_started = true;
    ret = sdmmc_host_init_slot(host.slot, &slot);
    if (ret != ESP_OK) goto fail;
    ret = sdmmc_card_init(&host, &card_data);
    if (ret != ESP_OK) goto fail;
    card = &card_data;
    // 先初始化原始块设备，再挂文件系统。
    ret = ff_diskio_get_drive(&drive);
    if (ret != ESP_OK) return ret;
    snprintf(drive_path, sizeof(drive_path), "%u:", (unsigned)drive);
    ff_diskio_register_sdmmc(drive, card);
    FATFS *fs = NULL;
    esp_vfs_fat_conf_t cfg = {.base_path = "/sdcard", .fat_drive = drive_path, .max_files = 5};
    ret = esp_vfs_fat_register_cfg(&cfg, &fs);
    if (ret != ESP_OK) {
        ff_diskio_unregister(drive);
        drive = FF_DRV_NOT_USED;
        return ret;
    }
    FRESULT result = f_mount(fs, drive_path, 1);
    if (result != FR_OK) {
        f_mount(NULL, drive_path, 0);
        esp_vfs_fat_unregister_path("/sdcard");
        ff_diskio_unregister(drive);
        drive = FF_DRV_NOT_USED;
        ESP_LOGW(TAG, "内存卡文件系统不可读（FAT 返回 %d），保留原始数据，不自动格式化", result);
        return ESP_FAIL;
    }
    fs_mounted = true;
    ESP_LOGI(TAG, "内存卡已挂载，Slot 0，20MHz，4位总线");
    return ESP_OK;
fail:
    if (host_started) sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_0);
    sd_pwr_ctrl_del_on_chip_ldo(power);
    power = NULL;
    ESP_LOGE(TAG, "内存卡初始化失败：%s", esp_err_to_name(ret));
    return ret;
}

esp_err_t storage_begin_system_stop(void) {
    portENTER_CRITICAL(&ownership);
    esp_err_t ret = leases ? ESP_ERR_NOT_FINISHED : system_stopping ? ESP_ERR_INVALID_STATE : ESP_OK;
    if (ret == ESP_OK) system_stopping = true;
    portEXIT_CRITICAL(&ownership);
    return ret;
}
void storage_cancel_system_stop(void) {
    portENTER_CRITICAL(&ownership);
    system_stopping = false;
    portEXIT_CRITICAL(&ownership);
}
unsigned int storage_sector_count(void) { return card ? card->csd.capacity : 0; }
void *storage_load_font(const char *name, size_t *size)
{
    if (!fs_mounted) return NULL;
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/fonts/%s", name);
    FILE *file = fopen(path, "rb");
    if (!file) { ESP_LOGE(TAG, "无法打开字体：%s", path); return NULL; }
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    long length = ftell(file);
    if (length < 12 || length > 12 * 1024 * 1024 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file); return NULL;
    }
    void *data = heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!data || fread(data, 1, length, file) != (size_t)length) {
        heap_caps_free(data); fclose(file);
        ESP_LOGE(TAG, "字体读取或 PSRAM 分配失败：%s", path);
        return NULL;
    }
    fclose(file);
    *size = length;
    ESP_LOGI(TAG, "字体已从内存卡载入 PSRAM：%s，%ld 字节", name, length);
    return data;
}
