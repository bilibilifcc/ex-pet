#include "battery.h"
#include "app_ui.h"
#include "battery_state.h"
#include "board_i2c.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "nvs.h"
#include <mutex>
#include "esp_heap_caps.h"

namespace {
const char *TAG = "battery";
// P4 原理图：AXP_SDA/SCL -> I2C_SDA1/SCL1 -> GPIO28/29。
// 电量计独立挂接到板级总线，无需等待触摸芯片响应。
constexpr uint8_t address = 0x34;
constexpr int timeout_ms = 100;
i2c_master_dev_handle_t device;
bool started;
QueueHandle_t requests;
std::mutex state_lock;
BatteryState view;

int charge_code(int milliamps) {
    for (unsigned i = 0; i < sizeof(battery_charge_steps) / sizeof(int); ++i)
        if (battery_charge_steps[i] == milliamps) return int(i) + 4;
    return -1;
}
int decode_charge(uint8_t value) {
    const int code = value & 0x1F;
    if (code == 0) return 0;
    if (code < 4) return -1; // 保留编码不解释为可用档位。
    if (code <= 8) return code * 25;
    return code <= 21 ? 200 + (code - 8) * 100 : -1;
}
esp_err_t save_charge(int milliamps) {
    nvs_handle_t handle;
    esp_err_t ret = nvs_open("tick_battery", NVS_READWRITE, &handle);
    if (ret != ESP_OK) return ret;
    ret = nvs_set_u16(handle, "charge_ma", uint16_t(milliamps));
    if (ret == ESP_OK) ret = nvs_commit(handle);
    nvs_close(handle);
    return ret;
}

esp_err_t read_register(uint8_t reg, uint8_t *data, size_t size) {
    return i2c_master_transmit_receive(device, &reg, 1, data, size, timeout_ms);
}

esp_err_t apply_charge(int milliamps) {
    const int code = charge_code(milliamps);
    if (code < 0) return ESP_ERR_INVALID_ARG;
    uint8_t old, actual;
    esp_err_t ret = read_register(0x62, &old, 1);
    if (ret != ESP_OK) return ret;
    // 只修改ICC低5位；不动充电电压、输入限流、温度保护或供电轨。
    uint8_t bytes[] = {0x62, uint8_t((old & 0xE0) | code)};
    ret = i2c_master_transmit(device, bytes, sizeof(bytes), timeout_ms);
    if (ret == ESP_OK) ret = read_register(0x62, &actual, 1);
    if (ret == ESP_OK && actual != bytes[1]) ret = ESP_ERR_INVALID_RESPONSE;
    return ret;
}

esp_err_t enable_bit(uint8_t reg, uint8_t bit) {
    uint8_t value;
    esp_err_t ret = read_register(reg, &value, 1);
    if (ret != ESP_OK || (value & bit)) return ret;
    uint8_t bytes[] = {reg, static_cast<uint8_t>(value | bit)};
    return i2c_master_transmit(device, bytes, sizeof(bytes), timeout_ms);
}

esp_err_t prepare() {
    if (!device) {
        i2c_master_bus_handle_t bus;
        esp_err_t ret = board_i2c_get(&bus);
        if (ret != ESP_OK) return ret;
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = address;
        config.scl_speed_hz = 100000;
        ret = i2c_master_bus_add_device(bus, &config, &device);
        if (ret != ESP_OK) return ret;
    }
    uint8_t id;
    esp_err_t ret = read_register(0x03, &id, 1);
    if (ret != ESP_OK) return ret;
    if (id != 0x4A && id != 0x47) return ESP_ERR_NOT_SUPPORTED;
    // 仅使能电池检测、VBAT ADC 和电量计，保留其余位。
    // 启动不改 DCDC/LDO、BATFET、IRQ、关机阈值或电池模型；仅恢复用户保存的电流档位。
    ret = enable_bit(0x68, 1U << 0);
    if (ret == ESP_OK) ret = enable_bit(0x30, 1U << 0);
    if (ret == ESP_OK) ret = enable_bit(0x18, 1U << 3);
    return ret;
}

esp_err_t sample(BatteryState &state) {
    uint8_t status[2];
    esp_err_t ret = read_register(0x00, status, sizeof(status));
    if (ret != ESP_OK) return ret;
    state.available = true;
    state.present = status[0] & (1U << 3);
    state.usb_power = (status[0] & (1U << 5)) && !(status[1] & (1U << 3));
    state.discharging = ((status[1] >> 5) & 3) == 2;
    state.thermal_limited = status[0] & (1U << 1);
    state.input_limited = status[0] & 1U;
    state.charge_stage = status[1] & 7;
    uint8_t charge, input;
    ret = read_register(0x62, &charge, 1);
    if (ret == ESP_OK) ret = read_register(0x16, &input, 1);
    if (ret != ESP_OK) return ret;
    state.charge_milliamps = decode_charge(charge);
    constexpr int limits[] = {100, 500, 900, 1000, 1500, 2000};
    if ((input & 7) < 6) state.input_limit_milliamps = limits[input & 7];
    if (!state.present) return ESP_OK;
    state.charging = ((status[1] >> 5) & 3) == 1;
    state.charged = state.usb_power && (status[1] & 7) == 4;
    uint8_t percent, voltage[2];
    ret = read_register(0xA4, &percent, 1);
    // VBAT 高字节先读，低字节后读；13位，1mV/LSB。
    if (ret == ESP_OK) ret = read_register(0x34, voltage, sizeof(voltage));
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
    bool first_sample = true;
    esp_err_t last_error = ESP_OK;
    int restored = -1;
    nvs_handle_t handle;
    if (nvs_open("tick_battery", NVS_READONLY, &handle) == ESP_OK) {
        uint16_t value;
        if (nvs_get_u16(handle, "charge_ma", &value) == ESP_OK && charge_code(value) >= 0) restored = value;
        nvs_close(handle);
    }
    int command = -1;
    std::string message;
    while (true) {
        BatteryState state;
        esp_err_t ret = ready ? ESP_OK : prepare();
        if (ret == ESP_OK) {
            if (!ready) {
                ESP_LOGI(TAG, "AXP2101 电池管理就绪，地址=0x34，充电档位上限1000mA");
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            ret = sample(state);
        }
        ready = ret == ESP_OK;
        bool manual = command >= 0;
        int target = manual ? command : restored;
        if (target >= 0 && ready && state.present) {
            ret = apply_charge(target);
            if (ret == ESP_OK) {
                ESP_LOGI(TAG, "充电恒流设定已读回确认：%dmA（非实测电流）", target);
                message = manual && save_charge(target) != ESP_OK ? "档位已生效，但保存失败" : "";
            } else message = "充电档位设置失败，请重试";
            restored = -1; // 写失败不循环自动重试，留给用户明确操作。
            BatteryState updated;
            esp_err_t sampled = sample(updated);
            ready = sampled == ESP_OK;
            if (ready) state = updated;
            else ret = sampled;
        } else if (manual) message = "电池不可用，未修改充电档位";
        command = -1;
        if (!ready) {
            state = {};
            if (ret != last_error) ESP_LOGW(TAG, "电池读取不可用：%s", esp_err_to_name(ret));
        }
        last_error = ret;
        state.message = message;
        {
            std::lock_guard<std::mutex> guard(state_lock);
            state.applying = !manual && view.applying;
            view = state;
        }
        if (ready && first_sample) {
            ESP_LOGI(TAG, "首次采样：电池=%d，电量=%d%%，外电=%d", state.present, state.percent, state.usb_power);
            first_sample = false;
        }
        publish(state); // 释放快照锁后才进入LVGL，避免锁顺序倒置。
        xQueueReceive(requests, &command, pdMS_TO_TICKS(ready ? 2000 : 10000));
    }
}
} // namespace

esp_err_t battery_start() {
    if (started) return ESP_ERR_INVALID_STATE;
    requests = xQueueCreate(1, sizeof(int));
    if (!requests) return ESP_ERR_NO_MEM;
    if (xTaskCreateWithCaps(worker, "battery", 6144, nullptr, 2, nullptr,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vQueueDelete(requests); requests = nullptr; return ESP_ERR_NO_MEM;
    }
    started = true;
    return ESP_OK;
}
bool battery_snapshot(BatteryState &state) {
    std::lock_guard<std::mutex> guard(state_lock);
    state = view;
    return true;
}
bool battery_configure(int milliamps) {
    std::lock_guard<std::mutex> guard(state_lock);
    if (!view.available || !view.present || view.applying || !requests || charge_code(milliamps) < 0) return false;
    if (xQueueSend(requests, &milliamps, 0) != pdTRUE) return false;
    view.applying = true;
    view.message.clear();
    return true;
}

esp_err_t battery_power_off() {
    {
        std::lock_guard<std::mutex> guard(state_lock);
        if (!view.available || !device) return ESP_ERR_INVALID_STATE;
    }
    // AXP2101 datasheet 6.5.4.3: REG10H[0] requests software power-off.
    // Read/modify/write preserves reset, PWRON and discharge configuration.
    uint8_t value;
    esp_err_t ret = read_register(0x10, &value, 1);
    if (ret != ESP_OK) return ret;
    uint8_t bytes[] = {0x10, uint8_t(value | 1U)};
    ESP_LOGI(TAG, "用户请求 AXP2101 软件关机");
    return i2c_master_transmit(device, bytes, sizeof(bytes), timeout_ms);
}
