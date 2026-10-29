#include "usb_msc.h"
#include "storage.h"
#include "msc_blocks.h"
#include "esp_private/usb_phy.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tusb.h"
#include <string.h>

static usb_phy_handle_t phy;
static bool ejected;
static bool exit_requested;
static portMUX_TYPE mode_lock = portMUX_INITIALIZER_UNLOCKED;
// MSC 回调只在 TinyUSB 任务中执行。独立 DMA 缓冲同时覆盖未对齐和部分扇区请求。
static DMA_ATTR uint8_t sector_buffer[4096];

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor[8], uint8_t product[16], uint8_t revision[4]) {
    (void)lun;
    memcpy(vendor, "LYRICSP4", 8);
    memcpy(product, "SD Card Storage ", 16);
    memcpy(revision, "1.00", 4);
}
bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    portENTER_CRITICAL(&mode_lock);
    bool accessible = !ejected && !exit_requested;
    portEXIT_CRITICAL(&mode_lock);
    if (accessible && storage_usb_ready()) return true;
    tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0);
    return false;
}
void tud_msc_capacity_cb(uint8_t lun, uint32_t *count, uint16_t *size) {
    (void)lun;
    *count = storage_sector_count();
    *size = storage_sector_size();
}
bool tud_msc_is_writable_cb(uint8_t lun) { return tud_msc_test_unit_ready_cb(lun); }

static int32_t transfer(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t length, bool write) {
    if (!tud_msc_test_unit_ready_cb(lun)) return -1;
    int32_t result = msc_blocks_transfer(storage_sector_size(), storage_sector_count(), lba, offset,
        buffer, length, write, sector_buffer, sizeof(sector_buffer), storage_read_sectors, storage_write_sectors);
    if (result < 0) {
        ESP_LOGE("usb_msc", "内存卡%s失败：扇区=%lu，偏移=%lu，长度=%lu", write ? "写入" : "读取",
                 (unsigned long)lba, (unsigned long)offset, (unsigned long)length);
        tud_msc_set_sense(lun, SCSI_SENSE_MEDIUM_ERROR, write ? 0x0c : 0x11, 0);
    }
    return result;
}
int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t size) {
    return transfer(lun, lba, offset, buffer, size, false);
}
int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t size) {
    return transfer(lun, lba, offset, buffer, size, true);
}
bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power, bool start, bool load_eject) {
    (void)lun; (void)power;
    portENTER_CRITICAL(&mode_lock);
    if (exit_requested) { portEXIT_CRITICAL(&mode_lock); return false; }
    if (load_eject) {
        ejected = !start;
    }
    bool now_ejected = ejected;
    portEXIT_CRITICAL(&mode_lock);
    if (load_eject && now_ejected) ESP_LOGI("usb_msc", "电脑已安全弹出，可在设置中退出 USB 文件模式");
    return true;
}
esp_err_t usb_msc_request_exit(void) {
    if (!storage_usb_ready()) return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&mode_lock);
    // 与主机重新装入介质的回调互斥；退出获准后不再接受新的块读写。
    bool allowed = ejected;
    if (allowed) exit_requested = true;
    portEXIT_CRITICAL(&mode_lock);
    return allowed ? ESP_OK : ESP_ERR_NOT_FINISHED;
}
int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t command[16], void *buffer, uint16_t size) {
    (void)buffer; (void)size;
    // sdmmc_write_sectors 同步完成实际写入，本工程没有额外写缓存。
    if (command[0] == 0x35 || command[0] == 0x1e) return 0; // SYNCHRONIZE CACHE / PREVENT ALLOW REMOVAL
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0);
    return -1;
}
static void usb_task(void *arg) {
    (void)arg;
    while (true) {
        tud_task_ext(10, false);
        portENTER_CRITICAL(&mode_lock);
        bool leaving = exit_requested;
        portEXIT_CRITICAL(&mode_lock);
        if (leaving) {
            // 在全部同步块传输回调结束后，于 TinyUSB 所属任务中断开设备。
            ESP_LOGI("usb_msc", "退出 USB 文件模式，重启恢复本地 SD 卡与音乐播放");
            tud_disconnect();
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        }
        vTaskDelay(1);
    }
}
esp_err_t usb_msc_start(void) {
    // 默认保留本地 FAT 给音乐播放。设置中的显式交接才将介质呈现给电脑。
    esp_err_t ret;
    // 依据板级 USB 副屏实现，IDF 5.5.4 的 UTMI PHY 对应独立 HS OTG 接口。
    // 不占用 GPIO26/27 的 FS PHY（这两个引脚已用于 LCD 复位和触摸）。
    usb_phy_config_t cfg = {.controller = USB_PHY_CTRL_OTG, .target = USB_PHY_TARGET_UTMI,
                           .otg_mode = USB_OTG_MODE_DEVICE, .otg_speed = USB_PHY_SPEED_HIGH};
    ret = usb_new_phy(&cfg, &phy);
    if (ret != ESP_OK) return ret;
    if (!tusb_init()) { usb_del_phy(phy); phy = NULL; return ESP_FAIL; }
    if (xTaskCreate(usb_task, "sd_usb_msc", 6144, NULL, 4, NULL) != pdPASS) {
        tud_deinit(1); usb_del_phy(phy); phy = NULL; return ESP_ERR_NO_MEM;
    }
    ESP_LOGI("usb_msc", "USB OTG 内存卡 U 盘已启动，请连接板载 OTG 接口");
    return ESP_OK;
}
