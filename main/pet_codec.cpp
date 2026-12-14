#include "pet_codec.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"

namespace {
i2c_master_bus_handle_t bus;
i2s_chan_handle_t tx;
esp_codec_dev_handle_t output;
bool opened;
}
esp_err_t pet_codec_prepare() {
    if (output) return ESP_OK;
    // P4 原理图：独立音频 I2C0 网络 GPIO7/8，IDF 控制器1；触摸仍为控制器0。
    if (!bus) {
        i2c_master_bus_config_t cfg = {};
        cfg.i2c_port = I2C_NUM_1;
        cfg.sda_io_num = GPIO_NUM_7; cfg.scl_io_num = GPIO_NUM_8;
        cfg.clk_source = I2C_CLK_SRC_DEFAULT; cfg.glitch_ignore_cnt = 7;
        cfg.flags.enable_internal_pullup = true;
        esp_err_t ret = i2c_new_master_bus(&cfg, &bus);
        if (ret != ESP_OK) return ret;
    }
    // ES8389 默认地址0x20是8位地址，IDF probe 使用7位0x10。
    esp_err_t ret = i2c_master_probe(bus, ES8389_CODEC_DEFAULT_ADDR >> 1, 200);
    if (ret != ESP_OK) { ESP_LOGE("pet_codec", "ES8389 未响应：%s", esp_err_to_name(ret)); return ret; }
    if (!tx) {
        i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
        channel.dma_desc_num = 8; channel.dma_frame_num = 256; channel.auto_clear = true;
        ret = i2s_new_channel(&channel, &tx, nullptr);
        if (ret != ESP_OK) return ret;
        i2s_std_config_t cfg = {};
        cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000);
        cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
        cfg.gpio_cfg.mclk = GPIO_NUM_13; cfg.gpio_cfg.bclk = GPIO_NUM_12;
        cfg.gpio_cfg.ws = GPIO_NUM_10; cfg.gpio_cfg.dout = GPIO_NUM_9; cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
        ret = i2s_channel_init_std_mode(tx, &cfg);
        if (ret != ESP_OK) { i2s_del_channel(tx); tx = nullptr; return ret; }
    }
    audio_codec_i2c_cfg_t ctrl_cfg = {};
    ctrl_cfg.port = I2C_NUM_1; ctrl_cfg.addr = ES8389_CODEC_DEFAULT_ADDR; ctrl_cfg.bus_handle = bus;
    auto *ctrl = audio_codec_new_i2c_ctrl(&ctrl_cfg);
    auto *gpio = audio_codec_new_gpio();
    es8389_codec_cfg_t cfg = {};
    cfg.ctrl_if = ctrl; cfg.gpio_if = gpio; cfg.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    cfg.pa_pin = GPIO_NUM_31; cfg.use_mclk = true;
    const auto *codec = ctrl && gpio ? es8389_codec_new(&cfg) : nullptr;
    audio_codec_i2s_cfg_t data_cfg = {};
    data_cfg.port = I2S_NUM_0; data_cfg.tx_handle = tx;
    auto *data = codec ? audio_codec_new_i2s_data(&data_cfg) : nullptr;
    esp_codec_dev_cfg_t dev = {};
    dev.dev_type = ESP_CODEC_DEV_TYPE_OUT; dev.codec_if = codec; dev.data_if = data;
    output = data ? esp_codec_dev_new(&dev) : nullptr;
    if (!output) {
        if (data) audio_codec_delete_data_if(data);
        if (codec) audio_codec_delete_codec_if(codec);
        if (gpio) audio_codec_delete_gpio_if(gpio);
        if (ctrl) audio_codec_delete_ctrl_if(ctrl);
        return ESP_FAIL;
    }
    return ESP_OK;
}
esp_err_t pet_codec_set_volume(int volume) {
    if (!opened) return ESP_ERR_INVALID_STATE;
    if (volume == 0) return esp_codec_dev_set_out_mute(output, true);
    // Set the level before unmuting to avoid a burst at the previous level.
    int ret = esp_codec_dev_set_out_vol(output, volume);
    return ret == ESP_OK ? esp_codec_dev_set_out_mute(output, false) : ret;
}
esp_err_t pet_codec_open(uint32_t rate, int volume) {
    esp_err_t ret = pet_codec_prepare();
    if (ret != ESP_OK) return ret;
    pet_codec_close();
    esp_codec_dev_sample_info_t info = {};
    info.sample_rate = rate; info.bits_per_sample = 16; info.channel = 2;
    // The codec driver disables TX before reconfiguring the sample format on every open.
    // A freshly initialized or previously closed channel is in READY, not RUNNING.
    ret = i2s_channel_enable(tx);
    if (ret != ESP_OK) return ret;
    ret = esp_codec_dev_open(output, &info);
    if (ret != ESP_OK) esp_codec_dev_close(output);
    opened = ret == ESP_OK;
    if (opened) {
        ret = pet_codec_set_volume(volume);
        if (ret != ESP_OK) pet_codec_close();
    }
    return ret;
}
esp_err_t pet_codec_write(void *pcm, size_t bytes) {
    return opened ? esp_codec_dev_write(output, pcm, bytes) : ESP_ERR_INVALID_STATE;
}
void pet_codec_close() { if (opened) esp_codec_dev_close(output); opened = false; }
