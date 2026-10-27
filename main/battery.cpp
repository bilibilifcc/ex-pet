#include "battery.h"
#include "app_ui.h"
#include "battery_state.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
const char *TAG = "battery";
// P4 原理图：AXP_SDA/SCL -> I2C_SDA1/SCL1 -> GPIO28/29。
// 现有触摸驱动已将这组引脚注册为 IDF I2C_NUM_0，复用同一个 bus。
constexpr uint8_t address = 0x34;
constexpr int timeout_ms = 100;
i2c_master_dev_handle_t device;
bool started;

esp_err_t read(uint8_t reg, uint8_t *data, size_t size) {
    return i2c_master_transmit_receive(device, &reg, 1, data, size, timeout_ms);
}

esp_err_t enable_bit(uint8_t reg, uint8_t bit) {
    uint8_t value;
    esp_err_t ret = read(reg, &value, 1);
    if (ret != ESP_OK || (value & bit)) return ret;
    uint8_t bytes[] = {reg, static_cast<uint8_t>(value | bit)};
    return i2c_master_transmit(device, bytes, sizeof(bytes), timeout_ms);
}

esp_err_t prepare() {
    if (!device) {
        i2c_master_bus_handle_t bus;
        esp_err_t ret = i2c_master_get_bus_handle(I2C_NUM_0, &bus);
        if (ret != ESP_OK) return ret;
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = address;
        config.scl_speed_hz = 100000;
        ret = i2c_master_bus_add_device(bus, &config, &device);
        if (ret != ESP_OK) return ret;
    }
    uint8_t id;
    esp_err_t ret = read(0x03, &id, 1);
    if (ret != ESP_OK) return ret;
    if (id != 0x4A && id != 0x47) return ESP_ERR_NOT_SUPPORTED;
    // 仅使能电池检测、VBAT ADC 和电量计，保留其余位。
    // 不改 DCDC/LDO、BATFET、充电参数、IRQ、关机阈值或电池模型。
    ret = enable_bit(0x68, 1U << 0);
    if (ret == ESP_OK) ret = enable_bit(0x30, 1U << 0);
    if (ret == ESP_OK) ret = enable_bit(0x18, 1U << 3);
    return ret;
}

esp_err_t sample(BatteryState &state) {
    uint8_t status[2];
    esp_err_t ret = read(0x00, status, sizeof(status));
    if (ret != ESP_OK) return ret;
    state.available = true;
    state.present = status[0] & (1U << 3);
    state.usb_power = (status[0] & (1U << 5)) && !(status[1] & (1U << 3));
    if (!state.present) return ESP_OK;
    state.charging = ((status[1] >> 5) & 3) == 1;
    state.charged = state.usb_power && (status[1] & 7) == 4;
    uint8_t percent, voltage[2];
    ret = read(0xA4, &percent, 1);
    // VBAT 高字节先读，低字节后读；13位，1mV/LSB。
    if (ret == ESP_OK) ret = read(0x34, voltage, sizeof(voltage));
    if (ret != ESP_OK) return ret;
    if (percent <= 100) state.percent = percent;
    int mv = ((voltage[0] & 0x1F) << 8) | voltage[1];
    if (mv >= 2000 && mv <= 5000) state.millivolts = mv;
    return ESP_OK;
}

void publish(const BatteryState &state) {
    // 总线访问结束后才获取 LVGL 锁，避免阻塞触摸显示。
    if (lvgl_port_lock(1000)) {
        app_ui_update_battery(state);
        lvgl_port_unlock();
    }
}

void worker(void *) {
    bool ready = false;
    esp_err_t last_error = ESP_OK;
    while (true) {
        BatteryState state;
        esp_err_t ret = ready ? ESP_OK : prepare();
        if (ret == ESP_OK) {
            if (!ready) {
                ESP_LOGI(TAG, "AXP2101 电量采样就绪，复用触摸 I2C 总线，地址=0x34");
                // 等待电池检测和 ADC 获得首个读数。
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            ret = sample(state);
        }
        ready = ret == ESP_OK;
        if (!ready) {
            state = {};
            if (ret != last_error) ESP_LOGW(TAG, "电量读取不可用：%s", esp_err_to_name(ret));
        }
        last_error = ret;
        publish(state);
        vTaskDelay(pdMS_TO_TICKS(ready ? 2000 : 10000));
    }
}
} // namespace

esp_err_t battery_start() {
    if (started) return ESP_ERR_INVALID_STATE;
    if (xTaskCreate(worker, "battery", 4096, nullptr, 2, nullptr) != pdPASS) return ESP_ERR_NO_MEM;
    started = true;
    return ESP_OK;
}
