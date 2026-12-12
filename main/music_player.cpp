#include "music_player.h"
#include "music_audio.h"
#include "pet_audio_stream.h"
#include "battery.h"
#include "esp_system.h"
#include "music_spectrum.h"
#include "storage.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_audio_dec_default.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include <cJSON.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <dirent.h>
#include <sys/stat.h>
#include <mutex>
#include <atomic>
#include <vector>

namespace {
MusicSpectrum analyzer;
std::atomic<bool> spectrum_visible{false};
bool spectrum_analyzing;
struct Command { MusicCommand kind; int value; pet_audio::Stream *speech = nullptr; bool system_power = false; SystemPowerCommand power = SystemPowerCommand::Restart; };
pet_audio::Stream *speech_stream;
size_t speech_offset;
struct Word { std::string text; uint32_t start, end; };
struct Line { uint32_t time; std::string text, translation; std::vector<Word> words; };
// PCM 仅由 I2S 驱动复制进 DMA，不要求占用内部 RAM；启动时显式分配到 PSRAM。
class AudioBuffer {
    uint8_t *memory = nullptr;
    size_t capacity = 0;
public:
    uint8_t *data() { return memory; }
    size_t size() const { return capacity; }
    bool resize(size_t bytes) {
        if (bytes <= capacity) return true;
        void *next = heap_caps_realloc(memory, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!next) return false;
        memory = static_cast<uint8_t *>(next); capacity = bytes; return true;
    }
    void clear() { heap_caps_free(memory); memory = nullptr; capacity = 0; }
};
std::mutex state_lock;
MusicSnapshot state;
SystemPowerState power_state;
uint32_t spectrum_analyses, spectrum_analysis_us, spectrum_analysis_max_us;
QueueHandle_t queue;
TaskHandle_t worker_task;
FILE *file;
bool lease, wav, paused, output_open, eof;
esp_audio_simple_dec_handle_t decoder;
std::vector<Line> lyrics;
AudioBuffer input, pcm, stereo, mono_buffer, fft_buffer;
size_t input_size, input_offset;
uint32_t sample_rate = 44100, data_start, data_bytes;
uint16_t channels = 2;
uint64_t frames;
int selected = -1;
std::string filename;
int64_t seek_ms = -1;

uint32_t u32(const uint8_t *p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint32_t be32(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint16_t u16(const uint8_t *p) { return p[0] | uint16_t(p[1]) << 8; }
void message(const char *text) { std::lock_guard<std::mutex> guard(state_lock); state.message = text; }
void stop() {
    if (speech_stream) {
        if (speech_stream->state.load() != pet_audio::State::Complete && speech_stream->state.load() != pet_audio::State::Failed) {
            speech_stream->aborted.store(true);
            speech_stream->state.store(pet_audio::State::Stopped);
        }
        speech_stream->release(); speech_stream = nullptr;
    }
    speech_offset = 0;
    music_audio_close(); output_open = false;
    if (file) fclose(file);
    file = nullptr;
    if (decoder) esp_audio_simple_dec_close(decoder);
    decoder = nullptr;
    if (lease) storage_release();
    lease = false; paused = false; seek_ms = -1; analyzer.reset(sample_rate);
    std::lock_guard<std::mutex> guard(state_lock);
    state.playing = false; state.spectrum.fill(0);
}
void scan() {
    std::vector<std::string> songs;
    bool available = storage_acquire();
    if (available) {
        mkdir("/sdcard/musics", 0775);
        DIR *dir = opendir("/sdcard/musics");
        if (dir) {
            while (auto *entry = readdir(dir)) {
                std::string name(entry->d_name);
                auto dot = name.find_last_of('.');
                if (dot == std::string::npos || name[0] == '.' || name.size() > 200) continue;
                std::string ext = name.substr(dot);
                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
                if (ext != ".mp3" && ext != ".wav") continue;
                struct stat info;
                if (stat(("/sdcard/musics/" + name).c_str(), &info) || !S_ISREG(info.st_mode)) continue;
                songs.push_back(name);
                if (songs.size() == 256) break;
            }
            closedir(dir);
        }
        storage_release();
    }
    std::sort(songs.begin(), songs.end());
    auto current = std::find(songs.begin(), songs.end(), filename);
    selected = current == songs.end() ? -1 : int(current - songs.begin());
    std::lock_guard<std::mutex> guard(state_lock);
    state.songs = std::move(songs); state.storage_ready = available;
    state.selected = selected; ++state.revision;
    if (!available) state.message = "SD 卡不可用";
    else if (state.songs.empty()) state.message = "暂无音乐，请通过上位机导入 MP3 / WAV";
    else if (!file) state.message = "请选择歌曲播放";
}
uint32_t number(const cJSON *obj, const char *key, uint32_t fallback = 0) {
    auto *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) && std::isfinite(v->valuedouble) && v->valuedouble >= 0 && v->valuedouble <= 86400000 ? uint32_t(v->valuedouble) : fallback;
}
std::string text(const cJSON *obj, const char *key) {
    auto *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) ? std::string(v->valuestring, strnlen(v->valuestring, 4096)) : "";
}
void load_lyrics() {
    lyrics.clear();
    const std::string base = "/sdcard/musics/" + filename.substr(0, filename.find_last_of('.'));
    FILE *source = fopen((base + ".json").c_str(), "rb");
    bool json = source;
    if (!source) source = fopen((base + ".lrc").c_str(), "rb");
    if (!source) return;
    fseek(source, 0, SEEK_END); long size = ftell(source); rewind(source);
    if (size <= 0 || size > 512 * 1024) { fclose(source); return; }
    std::string data(size, '\0');
    bool read = fread(data.data(), 1, size, source) == size;
    fclose(source); if (!read) return;
    if (data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);
    if (json) {
        auto *root = cJSON_ParseWithLength(data.c_str(), data.size() + 1);
        auto *items = cJSON_GetObjectItemCaseSensitive(root, "lines");
        if (!items) items = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "lyrics"), "lines");
        if (cJSON_IsArray(root)) items = root;
        const cJSON *item;
        size_t word_count = 0;
        cJSON_ArrayForEach(item, items) {
            if (lyrics.size() >= 2000) break;
            Line line{number(item, "time_ms"), text(item, "text"), text(item, "translation"), {}};
            const cJSON *word;
            cJSON_ArrayForEach(word, cJSON_GetObjectItemCaseSensitive(item, "words")) {
                if (++word_count > 20000) break;
                uint32_t start = number(word, "start", line.time);
                uint32_t end = number(word, "end", start);
                line.words.push_back({text(word, "text"), start, std::max(start, end)});
            }
            lyrics.push_back(std::move(line));
        }
        cJSON_Delete(root);
    } else {
        int offset = 0;
        auto offset_at = data.find("[offset:");
        if (offset_at != std::string::npos) offset = std::clamp(atoi(data.c_str() + offset_at + 8), -600000, 600000);
        size_t pos = 0;
        while (pos < data.size() && lyrics.size() < 2000) {
            size_t end = data.find('\n', pos); if (end == std::string::npos) end = data.size();
            std::string row = data.substr(pos, end - pos); pos = end + 1;
            if (!row.empty() && row.back() == '\r') row.pop_back();
            std::vector<uint32_t> times; size_t cursor = 0;
            while (cursor < row.size() && row[cursor] == '[') {
                size_t close = row.find(']', cursor); if (close == std::string::npos) break;
                int minute; float second;
                if (sscanf(row.c_str() + cursor, "[%d:%f", &minute, &second) == 2 && minute >= 0 && minute <= 1440 && std::isfinite(second) && second >= 0 && second < 60)
                    times.push_back(std::clamp<int64_t>(int64_t(minute) * 60000 + lroundf(second * 1000) + offset, 0, 86400000));
                cursor = close + 1;
            }
            for (auto time : times) if (lyrics.size() < 2000) lyrics.push_back({time, row.substr(cursor, 4096), "", {}});
        }
    }
    std::stable_sort(lyrics.begin(), lyrics.end(), [](const Line &a, const Line &b) { return a.time < b.time; });
}
void update_lyrics(uint32_t position) {
    int index = int(std::upper_bound(lyrics.begin(), lyrics.end(), position,
        [](uint32_t t, const Line &line) { return t < line.time; }) - lyrics.begin()) - 1;
    std::lock_guard<std::mutex> guard(state_lock);
    state.position_ms = position; state.playing = file && !paused && seek_ms < 0;
    state.translation.clear(); state.word_progress = -1;
    state.lyrics.fill("");
    if (lyrics.empty()) { state.lyrics[2] = "暂无歌词"; return; }
    if (index < 0) { state.lyrics[2] = "♪"; state.lyrics[3] = lyrics.front().text; return; }
    for (int i = 0; i < 5; ++i) if (index + i - 2 >= 0 && index + i - 2 < int(lyrics.size())) state.lyrics[i] = lyrics[index + i - 2].text;
    const auto &line = lyrics[index]; state.translation = line.translation;
    if (!line.words.empty()) {
        // 已有逐字时间轴按实际文字宽度比例显色；普通 LRC 保持整行高亮。
        float done = 0; size_t total = 0;
        for (const auto &word : line.words) {
            size_t count = 0;
            for (unsigned char c : word.text) if ((c & 0xC0) != 0x80) ++count;
            total += count;
            if (position >= word.end) done += count;
            else if (position > word.start && word.end > word.start) done += count * float(position - word.start) / (word.end - word.start);
        }
        if (total) state.word_progress = std::clamp(done / total, 0.0f, 1.0f);
    }
}
bool open_wav() {
    uint8_t header[12];
    if (fread(header, 1, 12, file) != 12 || memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4)) return false;
    bool fmt = false;
    for (unsigned chunks = 0; chunks < 128; ++chunks) {
        uint8_t h[8]; if (fread(h, 1, 8, file) != 8) break;
        uint32_t size = u32(h + 4); long start = ftell(file);
        if (start < 0 || size > 512 * 1024 * 1024 || int64_t(start) + size > int64_t(data_bytes)) break;
        if (!memcmp(h, "fmt ", 4) && size >= 16) {
            uint8_t f[16]; if (fread(f, 1, 16, file) != 16) return false;
            channels = u16(f + 2); sample_rate = u32(f + 4);
            if (u16(f) != 1 || u16(f + 14) != 16 || channels < 1 || channels > 2 || sample_rate < 8000 || sample_rate > 48000) return false;
            fmt = true;
        } else if (!memcmp(h, "data", 4) && fmt) {
            data_start = start; data_bytes = size - size % (channels * 2);
            std::lock_guard<std::mutex> guard(state_lock);
            state.duration_ms = uint64_t(data_bytes) * 1000 / (sample_rate * channels * 2);
            state.duration_estimated = false;
            return data_bytes > 0;
        }
        if (fseek(file, start + size + (size & 1), SEEK_SET)) break;
    }
    return false;
}
void mp3_duration() {
    // 首帧的 Xing/Info/VBRI 优先；没有帧数时明确标记 CBR 估算。
    std::vector<uint8_t> probe(8192); uint32_t skip = 0;
    uint8_t id3[10];
    if (fread(id3, 1, 10, file) == 10 && !memcmp(id3, "ID3", 3)) {
        skip = 10 + ((id3[6] & 127) << 21 | (id3[7] & 127) << 14 | (id3[8] & 127) << 7 | (id3[9] & 127));
        if (id3[5] & 0x10) skip += 10;
    }
    fseek(file, std::min(skip, data_bytes), SEEK_SET);
    size_t count = fread(probe.data(), 1, probe.size(), file);
    for (size_t i = 0; i + 64 < count; ++i) {
        const uint8_t *p = probe.data() + i;
        if (p[0] != 255 || (p[1] & 0xE0) != 0xE0 || ((p[1] >> 1) & 3) != 1) continue;
        unsigned version = (p[1] >> 3) & 3, rate = (p[2] >> 2) & 3, bitrate = p[2] >> 4;
        if (version == 1 || rate == 3 || !bitrate || bitrate == 15) continue;
        const int rates[] = {44100, 48000, 32000};
        const int br1[] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
        const int br2[] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
        unsigned hz = rates[rate] / (version == 3 ? 1 : version == 2 ? 2 : 4);
        unsigned side = version == 3 ? ((p[3] >> 6) == 3 ? 17 : 32) : ((p[3] >> 6) == 3 ? 9 : 17);
        unsigned x = 4 + (p[1] & 1 ? 0 : 2) + side;
        uint32_t frame_count = 0;
        if ((!memcmp(p + x, "Xing", 4) || !memcmp(p + x, "Info", 4)) && (be32(p + x + 4) & 1)) frame_count = be32(p + x + 8);
        else if (!memcmp(p + 36, "VBRI", 4)) frame_count = be32(p + 50);
        uint32_t duration = frame_count ? uint64_t(frame_count) * (version == 3 ? 1152 : 576) * 1000 / hz :
            uint64_t(data_bytes - skip - i) * 8 / (version == 3 ? br1[bitrate] : br2[bitrate]);
        std::lock_guard<std::mutex> guard(state_lock);
        state.duration_ms = duration; state.duration_estimated = !frame_count;
        break;
    }
    rewind(file);
}
bool start(int index) {
    std::string next;
    { std::lock_guard<std::mutex> guard(state_lock); if (index < 0 || index >= int(state.songs.size())) return false; next = state.songs[index]; }
    stop(); filename = next; selected = index; frames = 0; input_size = input_offset = 0; eof = false;
    { std::lock_guard<std::mutex> guard(state_lock);
      state.title = filename.substr(0, filename.find_last_of('.')); state.selected = index;
      state.position_ms = state.duration_ms = 0; state.duration_estimated = false; state.lyrics.fill("");
      state.message = "正在加载…"; ++state.track_revision; }
    lease = storage_acquire();
    if (!lease) { message("SD 卡不可用"); return false; }
    file = fopen(("/sdcard/musics/" + filename).c_str(), "rb");
    if (!file) { stop(); message("无法打开歌曲，请刷新列表"); return false; }
    setvbuf(file, nullptr, _IOFBF, 16384);
    fseek(file, 0, SEEK_END); long size = ftell(file); rewind(file);
    if (size <= 0 || size > 512 * 1024 * 1024) { stop(); message("音乐文件为空或超过 512 MiB"); return false; }
    data_bytes = size; data_start = 0;
    wav = !strcasecmp(filename.c_str() + filename.find_last_of('.'), ".wav");
    if (wav) {
        if (!open_wav()) { stop(); message("WAV 请使用 16 位 PCM、单/双声道、8–48 kHz"); return false; }
    } else {
        mp3_duration();
        esp_audio_simple_dec_cfg_t cfg = {}; cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        if (esp_audio_simple_dec_open(&cfg, &decoder) != ESP_AUDIO_ERR_OK) { stop(); message("MP3 解码器启动失败"); return false; }
    }
    load_lyrics(); update_lyrics(0);
    message(""); return true;
}
void spectrum(const int16_t *samples, size_t count) {
    if (!spectrum_visible.load()) {
        if (spectrum_analyzing) {
            spectrum_analyzing = false;
            analyzer.reset(sample_rate);
            std::lock_guard<std::mutex> guard(state_lock); state.spectrum.fill(0);
        }
        return;
    }
    if (!spectrum_analyzing) { analyzer.reset(sample_rate); spectrum_analyzing = true; }
    std::array<uint8_t, 32> bars{};
    const int64_t started = esp_timer_get_time();
    if (analyzer.push(samples, count, bars)) {
        uint32_t elapsed = uint32_t(esp_timer_get_time() - started);
        std::lock_guard<std::mutex> guard(state_lock);
        state.spectrum = bars;
        ++spectrum_analyses; spectrum_analysis_us = elapsed;
        spectrum_analysis_max_us = std::max(spectrum_analysis_max_us, elapsed);
    }
}
bool output_pcm(uint8_t *data, size_t bytes) {
    const size_t frame_count = bytes / (channels * 2);
    uint32_t position = frames * 1000 / sample_rate;
    if (seek_ms >= 0 && position + frame_count * 1000 / sample_rate < uint64_t(seek_ms)) { frames += frame_count; return true; }
    size_t skip = 0;
    if (seek_ms >= 0) {
        skip = std::min<size_t>(frame_count, uint64_t(std::max<int64_t>(0, seek_ms - position)) * sample_rate / 1000);
        seek_ms = -1; message("");
    }
    if (!output_open) {
        if (music_audio_open(sample_rate) != ESP_OK) { message("音频输出不可用，请检查 ES8389 / 扬声器"); return false; }
        output_open = true;
        analyzer.reset(sample_rate);
    }
    if (!stereo.resize((frame_count - skip) * 4) || !mono_buffer.resize((frame_count - skip) * 2)) {
        message("音频 PSRAM 缓冲不足"); return false;
    }
    auto *src = reinterpret_cast<const int16_t *>(data) + skip * channels;
    auto *dst = reinterpret_cast<int16_t *>(stereo.data());
    // 立体声原样输出；FFT 使用左右声道均值，不影响播放音质。
    auto *mono = reinterpret_cast<int16_t *>(mono_buffer.data());
    for (size_t i = 0; i < frame_count - skip; ++i) {
        int16_t l = src[i * channels], r = channels == 2 ? src[i * channels + 1] : l;
        dst[i * 2] = l; dst[i * 2 + 1] = r; mono[i] = (int(l) + r) / 2;
    }
    // 小块交给 I2S，使低采样率 WAV 也能持续发布频谱，而非整块突发后长时间停顿。
    const size_t chunk_frames = sample_rate / 50;
    for (size_t offset = 0; offset < frame_count - skip; offset += chunk_frames) {
        size_t count = std::min(chunk_frames, frame_count - skip - offset);
        if (music_audio_write(stereo.data() + offset * 4, count * 4) != ESP_OK) {
            message("音频输出失败，请重新播放"); return false;
        }
        // 先给 I2S 补充音频，再利用已排队音频的播放时间进行分析。
        spectrum(mono + offset, count);
    }
    frames += frame_count; update_lyrics(frames * 1000 / sample_rate);
    return true;
}
// 返回1=继续，0=自然结束，-1=错误。每轮最多处理一帧，始终允许控制命令抢先。
int pump() {
    if (wav) {
        long at = ftell(file);
        if (at < 0) return -1;
        uint64_t end = uint64_t(data_start) + data_bytes;
        size_t wanted = at < int64_t(end) ? std::min<size_t>(4096, end - at) : 0;
        if (!wanted) return 0;
        size_t size = fread(pcm.data(), 1, wanted, file);
        if (!size) return ferror(file) ? -1 : 0;
        return output_pcm(pcm.data(), size) ? 1 : -1;
    }
    if (input_offset == input_size && !eof) {
        input_size = fread(input.data(), 1, input.size(), file); input_offset = 0;
        if (ferror(file)) { message("读取音乐失败"); return -1; }
        eof = feof(file);
    }
    if (eof && input_offset == input_size) return 0;
    esp_audio_simple_dec_raw_t raw = {};
    raw.buffer = input.data() + input_offset; raw.len = input_size - input_offset; raw.eos = eof;
    esp_audio_simple_dec_out_t out = {}; out.buffer = pcm.data(); out.len = pcm.size();
    auto ret = esp_audio_simple_dec_process(decoder, &raw, &out);
    if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
        if (!out.needed_size || out.needed_size > 65536) { message("音频解码缓冲超限"); return -1; }
        if (!pcm.resize(out.needed_size)) { message("音频 PSRAM 缓冲不足"); return -1; }
        return 1;
    }
    if (ret != ESP_AUDIO_ERR_OK) { message("MP3 文件损坏或编码不受支持"); return -1; }
    if (raw.consumed > raw.len) { message("MP3 解码偏移异常"); return -1; }
    input_offset += raw.consumed;
    if (out.decoded_size) {
        esp_audio_simple_dec_info_t info = {};
        if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK || info.bits_per_sample != 16 || info.channel < 1 || info.channel > 2 || info.sample_rate < 8000 || info.sample_rate > 48000) {
            message("MP3 请使用单/双声道、8–48 kHz"); return -1;
        }
        if (output_open && info.sample_rate != sample_rate) { music_audio_close(); output_open = false; }
        channels = info.channel; sample_rate = info.sample_rate;
        return output_pcm(pcm.data(), out.decoded_size) ? 1 : -1;
    }
    if (!raw.consumed) { if (eof) return 0; message("MP3 解码停滞"); return -1; }
    return 1;
}
void seek(int fraction) {
    uint32_t duration;
    { std::lock_guard<std::mutex> guard(state_lock); duration = state.duration_ms; }
    if (!file || !duration) return;
    bool was_paused = paused;
    int64_t target = uint64_t(duration) * std::clamp(fraction, 0, 999) / 1000;
    if (wav) {
        music_audio_close(); output_open = false; analyzer.reset(sample_rate);
        frames = uint64_t(target) * sample_rate / 1000;
        if (fseek(file, data_start + frames * channels * 2, SEEK_SET)) { stop(); message("定位失败"); return; }
        update_lyrics(frames * 1000 / sample_rate);
    } else {
        if (!start(selected)) return;
        seek_ms = target;
        message("正在定位…");
    }
    paused = was_paused;
}
void power_command(SystemPowerCommand action) {
    // All codec and playback file operations remain serialized in this worker.
    stop();
    esp_err_t ret = storage_begin_system_stop();
    std::string error;
    if (ret == ESP_ERR_INVALID_STATE) error = "系统正在停止";
    else if (ret != ESP_OK) error = "文件正在传输，请完成后重试";
    else {
        if (action == SystemPowerCommand::Restart) {
            ESP_LOGI("system_power", "用户请求重启，音频和本地存储访问已停止");
            vTaskDelay(pdMS_TO_TICKS(150));
            esp_restart();
        }
        ret = battery_power_off();
        if (ret == ESP_OK) {
            // Normally the PMIC removes power before this delay can finish.
            vTaskDelay(pdMS_TO_TICKS(2000));
            ret = ESP_ERR_TIMEOUT;
            error = "关机指令已发送，但设备仍在运行";
        } else error = "关机失败，请检查电源管理芯片后重试";
        storage_cancel_system_stop();
    }
    ESP_LOGW("system_power", "%s (%s)", error.c_str(), esp_err_to_name(ret));
    std::lock_guard<std::mutex> guard(state_lock);
    power_state.pending = false;
    power_state.message = error;
}
void command(const Command &c) {
    if (c.system_power) { power_command(c.power); return; }
    if (c.speech) {
        stop();
        speech_stream = c.speech; speech_offset = 0;
        return;
    }
    if (speech_stream && c.kind != MusicCommand::Volume && c.kind != MusicCommand::Scan) stop();
    if (c.kind == MusicCommand::Stop) stop();
    else if (c.kind == MusicCommand::Scan) scan();
    else if (c.kind == MusicCommand::Play) start(c.value);
    else if (c.kind == MusicCommand::Toggle) {
        if (!file) { int n; { std::lock_guard<std::mutex> guard(state_lock); n = state.songs.size(); } if (n) start(selected < 0 ? 0 : selected); }
        else {
            paused = !paused; music_audio_mute(paused); update_lyrics(frames * 1000 / sample_rate);
            if (paused) {
                analyzer.reset(sample_rate);
                std::lock_guard<std::mutex> guard(state_lock); state.spectrum.fill(0);
            }
        }
    } else if (c.kind == MusicCommand::Next || c.kind == MusicCommand::Previous) {
        int n; { std::lock_guard<std::mutex> guard(state_lock); n = state.songs.size(); }
        if (n) start(selected < 0 ? 0 : (selected + (c.kind == MusicCommand::Next ? 1 : n - 1)) % n);
    } else if (c.kind == MusicCommand::Seek) seek(c.value);
    else if (c.kind == MusicCommand::Volume) {
        int volume = std::clamp(c.value, 0, 100); music_audio_volume(volume);
        std::lock_guard<std::mutex> guard(state_lock); state.volume = volume;
    }
}
void worker(void *) {
    scan();
    while (true) {
        Command c;
        if (xQueueReceive(queue, &c, (speech_stream || (file && !paused)) ? 0 : pdMS_TO_TICKS(80)) == pdTRUE) command(c);
        if (speech_stream) {
            auto *stream = speech_stream;
            const size_t received = stream->received.load(std::memory_order_acquire);
            if (stream->aborted.load() || (!stream->committed.load() &&
                    uint32_t(uint32_t(esp_timer_get_time() / 1000) - stream->touched_ms.load()) > pet_audio::receive_timeout_ms)) {
                stream->aborted.store(true); stop();
            } else if (!output_open && (received >= pet_audio::prebuffer_bytes || received == stream->total)) {
                if (music_audio_open(24000) != ESP_OK) {
                    stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); stop();
                } else {
                    output_open = true; stream->state.store(pet_audio::State::Playing);
                    ESP_LOGI("pet_audio", "开始流式播放：buffered=%u total=%u", unsigned(received), unsigned(stream->total));
                }
            } else if (output_open && received > speech_offset) {
                const size_t bytes = std::min(size_t(2048), received - speech_offset);
                auto *out = reinterpret_cast<int16_t *>(stereo.data());
                const auto *mono = reinterpret_cast<const int16_t *>(stream->data + speech_offset);
                for (size_t i = 0; i < bytes / 2; ++i) out[i * 2] = out[i * 2 + 1] = mono[i];
                if (music_audio_write(out, bytes * 2) != ESP_OK) {
                    stream->state.store(pet_audio::State::Failed); stream->aborted.store(true); stop();
                } else {
                    speech_offset += bytes;
                    stream->played.store(speech_offset);
                }
            } else if (speech_offset == stream->total && stream->committed.load()) {
                stream->state.store(pet_audio::State::Complete); stop();
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (file && !paused) {
            int result = pump();
            if (result == 0) {
                uint32_t actual = frames * 1000 / sample_rate;
                stop();
                { std::lock_guard<std::mutex> guard(state_lock); state.duration_ms = actual; state.duration_estimated = false; }
                int n; { std::lock_guard<std::mutex> guard(state_lock); n = state.songs.size(); }
                // 单曲自然结束后继续下一首；错误文件停下，不产生无限快速跳转。
                if (n > 1) start((selected + 1) % n);
                else message("播放结束");
            } else if (result < 0) stop();
            vTaskDelay(1);
        }
    }
}
} // namespace
esp_err_t music_player_start() {
    // Simple decoder 注册只包含容器解析器；MP3 帧解码器必须另行注册。
    auto codec_ret = esp_audio_dec_register_default();
    auto parser_ret = codec_ret == ESP_AUDIO_ERR_OK ? esp_audio_simple_dec_register_default() : codec_ret;
    if (codec_ret != ESP_AUDIO_ERR_OK || parser_ret != ESP_AUDIO_ERR_OK) {
        ESP_LOGE("music_player", "解码器注册失败：codec=%d，parser=%d", int(codec_ret), int(parser_ret));
        esp_audio_simple_dec_unregister_default();
        esp_audio_dec_unregister_default();
        message("播放器初始化失败：无法注册音频解码器");
        return ESP_FAIL;
    }
    if (esp_audio_dec_check_audio_type(ESP_AUDIO_TYPE_MP3) != ESP_AUDIO_ERR_OK) {
        ESP_LOGE("music_player", "MP3 解码器未启用或注册失败");
        message("播放器初始化失败：MP3 解码器不可用");
        return ESP_ERR_NOT_SUPPORTED;
    }
    ESP_LOGI("music_player", "音频帧解码器与文件解析器注册完成，MP3 已就绪");
    if (!input.resize(4096) || !pcm.resize(16384) || !stereo.resize(32768) ||
        !mono_buffer.resize(8192) || !fft_buffer.resize(MusicSpectrum::workspace_bytes)) {
        input.clear(); pcm.clear(); stereo.clear(); mono_buffer.clear(); fft_buffer.clear();
        return ESP_ERR_NO_MEM;
    }
    analyzer.init(fft_buffer.data());
    analyzer.reset(sample_rate);
    queue = xQueueCreate(8, sizeof(Command));
    if (!queue) return ESP_ERR_NO_MEM;
    // 本工程启用 PSRAM XIP；音乐任务不运行 cache-off ISR，栈也放到 PSRAM。
    // TCB 仍由 IDF 放在内部 RAM，避免32KiB任务栈挤占SDIO DMA空间。
    if (xTaskCreateWithCaps(worker, "music_player", 32768, nullptr, 5, &worker_task,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vQueueDelete(queue); queue = nullptr; return ESP_ERR_NO_MEM;
    }
    ESP_LOGI("music_player", "任务已启动，音频缓冲与任务栈使用 PSRAM；内部空闲=%u，最大块=%u",
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    return ESP_OK;
}
bool music_player_request_power(SystemPowerCommand action) {
    if (action != SystemPowerCommand::Restart && action != SystemPowerCommand::Shutdown) return false;
    std::lock_guard<std::mutex> guard(state_lock);
    if (!queue || power_state.pending) return false;
    Command c{MusicCommand::Stop, 0}; c.system_power = true; c.power = action;
    if (xQueueSend(queue, &c, 0) != pdTRUE) return false;
    power_state.pending = true;
    power_state.message.clear();
    return true;
}
bool music_player_power_snapshot(SystemPowerState &snapshot) {
    BatteryState battery;
    battery_snapshot(battery);
    std::lock_guard<std::mutex> guard(state_lock);
    snapshot = power_state;
    snapshot.shutdown_available = battery.available;
    return true;
}
bool music_player_stream(pet_audio::Stream *stream) {
    if (!stream || !queue) return false;
    stream->retain();
    Command c{MusicCommand::Play, 0}; c.speech = stream;
    if (xQueueSend(queue, &c, 0) == pdTRUE) return true;
    stream->release(); return false;
}
bool music_player_request(MusicCommand command, int value) {
    Command c{command, value}; return queue && xQueueSend(queue, &c, 0) == pdTRUE;
}
bool music_player_snapshot(MusicSnapshot &snapshot) {
    std::lock_guard<std::mutex> guard(state_lock);
    snapshot = state; return true;
}
uint32_t music_player_stack_free() {
    return worker_task ? uxTaskGetStackHighWaterMark(worker_task) : 0;
}

bool music_player_spectrum(MusicSpectrumSnapshot &snapshot) {
    std::lock_guard<std::mutex> guard(state_lock);
    snapshot.playing = state.playing;
    snapshot.track_revision = state.track_revision;
    snapshot.bands = state.spectrum;
    snapshot.analyses = spectrum_analyses;
    snapshot.analysis_us = spectrum_analysis_us;
    snapshot.analysis_max_us = spectrum_analysis_max_us;
    return true;
}

void music_player_set_spectrum_visible(bool visible) { spectrum_visible.store(visible); }
