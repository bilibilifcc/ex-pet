#include "lyrics_ui.h"
#include "karaoke_timing.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include <cstdio>

static lv_obj_t *title_label, *artist_label, *time_label, *playback_badge;
static lv_obj_t *lyric_labels[5], *progress;
static lv_obj_t *current_viewport, *highlight_clip, *highlight_label;
static const lv_font_t *font_small, *font_body, *font_title, *font_lyric;

struct LyricWord { std::string text; double start_ms, end_ms; };
struct LyricLine { std::string text; double start_ms; std::vector<LyricWord> words; };
static std::vector<LyricLine> lyric_lines;
static std::vector<KaraokeSegment> current_segments;
static std::string plain_lyrics;
static int displayed_line = -999;
static int current_text_width = 0, last_scroll = -1, last_reveal = -1;
static double sampled_position = 0, sampled_duration = 0, playback_rate = 1, lyric_offset = 0;
static uint32_t sampled_tick = 0;
static bool media_playing = false, media_connected = false;

static std::string field(const cJSON *obj, const char *key) {
    auto v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}
static double number(const cJSON *obj, const char *key) {
    auto v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? v->valuedouble : 0;
}
static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int width, const lv_font_t *font, uint32_t color) {
    auto obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y); lv_obj_set_width(obj, width);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_letter_space(obj, 0, 0);
    lv_obj_set_style_text_line_space(obj, 6, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    return obj;
}
static void set_text(lv_obj_t *obj, const char *text) {
    if (strcmp(lv_label_get_text(obj), text) != 0) lv_label_set_text(obj, text);
}
static std::string clock_text(int ms) {
    int seconds = ms / 1000;
    char buffer[32]; snprintf(buffer, sizeof(buffer), "%02d:%02d", seconds / 60, seconds % 60);
    return buffer;
}

static int text_width(const std::string &text) {
    lv_point_t size;
    lv_text_get_size(&size, text.c_str(), font_lyric, 0, 6, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static void configure_current(const std::string &text, const std::vector<LyricWord> &words = {}) {
    set_text(lyric_labels[2], text.c_str());
    set_text(highlight_label, text.c_str());
    current_text_width = text_width(text);
    current_segments.clear();
    std::string prefix;
    for (const auto &word : words) {
        int left = text_width(prefix);
        prefix += word.text;
        int right = text_width(prefix);
        current_segments.push_back({word.start_ms, word.end_ms, (float)left, (float)right});
    }
    // 分段正文与整行不一致时保留整行显示，避免把错误位置当作逐字时间轴。
    if (prefix != text) current_segments.clear();
    bool timed = !current_segments.empty();
    lv_obj_set_style_text_color(lyric_labels[2], lv_color_hex(timed ? 0x59766B : 0xACF1CA), 0);
    int width = timed ? std::max(798, current_text_width + 4) : 798;
    lv_obj_set_width(lyric_labels[2], width);
    lv_obj_set_width(highlight_label, width);
    lv_label_set_long_mode(lyric_labels[2], timed ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_DOT);
    lv_obj_set_x(lyric_labels[2], 0);
    lv_obj_set_x(highlight_label, 0);
    lv_obj_add_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
    last_scroll = last_reveal = -1;
}

static void render_playback(lv_timer_t *) {
    if (!media_connected) return;
    double elapsed = (double)(uint32_t)(lv_tick_get() - sampled_tick);
    double position = karaoke_playback_position(sampled_position, std::min(elapsed, 1000.0), media_playing, playback_rate, sampled_duration);
    int percent = sampled_duration > 0 ? (int)(position * 100.0 / sampled_duration) : 0;
    if (lv_bar_get_value(progress) != percent) lv_bar_set_value(progress, percent, LV_ANIM_OFF);
    set_text(time_label, (clock_text((int)position) + "  /  " + clock_text((int)sampled_duration)).c_str());
    if (lyric_lines.empty()) return;
    double lyric_position = position + lyric_offset;
    auto next = std::upper_bound(lyric_lines.begin(), lyric_lines.end(), lyric_position,
        [](double value, const LyricLine &line) { return value < line.start_ms; });
    int index = (int)(next - lyric_lines.begin()) - 1;
    if (index != displayed_line) {
        displayed_line = index;
        for (int i = 0; i < 5; ++i) {
            int row = index + i - 2;
            const LyricLine *line = row >= 0 && row < (int)lyric_lines.size() ? &lyric_lines[row] : nullptr;
            if (i == 2) configure_current(line ? line->text : "", line ? line->words : std::vector<LyricWord>{});
            else set_text(lyric_labels[i], line ? line->text.c_str() : "");
        }
    }
    if (current_segments.empty()) return;
    float filled = karaoke_highlight_width(current_segments, lyric_position);
    int scroll = std::clamp((int)std::lround(filled - 798 * 0.7), 0, std::max(0, current_text_width - 798));
    int reveal = std::clamp((int)std::lround(filled) - scroll, 0, 798);
    if (scroll != last_scroll) {
        lv_obj_set_x(lyric_labels[2], -scroll);
        lv_obj_set_x(highlight_label, -scroll);
        last_scroll = scroll;
    }
    if (reveal != last_reveal) {
        if (reveal == 0) lv_obj_add_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_set_width(highlight_clip, reveal);
            lv_obj_remove_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
        }
        last_reveal = reveal;
    }
}

void lyrics_ui_disconnect() {
    media_connected = false;
    media_playing = false;
    set_text(playback_badge, "离线");
}

void lyrics_ui_apply(const cJSON *root, bool timeline) {
    media_connected = true;
    auto track = cJSON_GetObjectItem(root, "track");
    auto lyrics = cJSON_GetObjectItem(root, "lyrics");
    auto title = field(track, "title");
    set_text(title_label, title.empty() ? "等待音乐播放" : title.c_str());
    set_text(artist_label, field(track, "artist").c_str());
    auto status = field(track, "status");
    set_text(playback_badge, status == "playing" ? "播放中" : status == "paused" ? "已暂停" : "等待播放");
    sampled_position = number(track, "position_ms");
    sampled_duration = number(track, "duration_ms");
    playback_rate = cJSON_IsNumber(cJSON_GetObjectItem(track, "rate")) ? number(track, "rate") : 1;
    lyric_offset = number(root, "offset_ms");
    media_playing = status == "playing";
    sampled_tick = lv_tick_get();
    if (timeline) {
        plain_lyrics = field(lyrics, "plain");
        auto lines = cJSON_GetObjectItem(lyrics, "lines");
        lyric_lines.clear();
        cJSON *line;
        cJSON_ArrayForEach(line, lines) {
            LyricLine parsed{field(line, "text"), number(line, "time_ms"), {}};
            cJSON *word;
            cJSON_ArrayForEach(word, cJSON_GetObjectItem(line, "words")) {
                if (!cJSON_IsNumber(cJSON_GetObjectItem(word, "start"))) continue;
                double start = number(word, "start");
                double end = cJSON_IsNumber(cJSON_GetObjectItem(word, "end")) ? number(word, "end") : start + number(word, "duration");
                parsed.words.push_back({field(word, "text"), start, std::max(start, end)});
            }
            lyric_lines.push_back(std::move(parsed));
        }
        displayed_line = -999;
    }
    if (lyric_lines.empty()) {
        for (int i : {0, 1, 3, 4}) set_text(lyric_labels[i], "");
        configure_current(!plain_lyrics.empty() ? plain_lyrics.substr(0, plain_lyrics.find('\n')) : title.empty() ? "让音乐与文字相遇" : "等待歌词");
    }
    render_playback(nullptr);
}

bool lyrics_ui_create(const void *regular, size_t regular_size, const void *medium, size_t medium_size) {
    font_small = lv_tiny_ttf_create_data(regular, regular_size, 18);
    font_body = lv_tiny_ttf_create_data(regular, regular_size, 24);
    font_title = font_body;
    font_lyric = lv_tiny_ttf_create_data(medium, medium_size, 36);
    if (!font_small || !font_body || !font_title || !font_lyric) {
        if (font_small) lv_tiny_ttf_destroy(const_cast<lv_font_t *>(font_small));
        if (font_body) lv_tiny_ttf_destroy(const_cast<lv_font_t *>(font_body));
        if (font_lyric) lv_tiny_ttf_destroy(const_cast<lv_font_t *>(font_lyric));
        font_small = font_body = font_title = font_lyric = nullptr;
        return false;
    }
    auto root = lv_screen_active();
    lv_obj_set_style_bg_color(root, lv_color_hex(0x101A21), 0);
    lv_obj_set_style_text_font(root, font_small, 0);
    lv_obj_set_style_text_color(root, lv_color_hex(0xD9E7E2), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    auto card = lv_obj_create(root);
    lv_obj_set_pos(card, 24, 32); lv_obj_set_size(card, 360, 388);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1A2C34), 0);
    lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x25473F), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_radius(card, 20, 0); lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_pad_all(card, 22, 0); lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    title_label = label(card, "等待音乐播放", 0, 70, 312, font_title, 0xF1F8F3);
    lv_obj_set_height(title_label, font_title->line_height * 2 + 6);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
    artist_label = label(card, "", 0, 190, 312, font_small, 0xC1D9D1);
    playback_badge = label(card, "等待播放", 0, 300, 120, font_small, 0x78EDB8);
    const int row_centers[] = {94, 158, 222, 286, 350};
    for (int i = 0; i < 5; ++i) {
        const lv_font_t *font = i == 2 ? font_lyric : font_body;
        int height = font->line_height + 4;
        lv_obj_t *parent = root;
        int x = 426, y = row_centers[i] - height / 2;
        if (i == 2) {
            current_viewport = lv_obj_create(root);
            lv_obj_remove_style_all(current_viewport);
            lv_obj_set_pos(current_viewport, x, y);
            lv_obj_set_size(current_viewport, 798, height);
            lv_obj_remove_flag(current_viewport, LV_OBJ_FLAG_SCROLLABLE);
            parent = current_viewport;
            x = 0; y = 2;
        }
        lyric_labels[i] = label(parent, i == 2 ? "让音乐与文字相遇" : "", x, y, 798,
            font, i == 2 ? 0xACF1CA : i == 1 || i == 3 ? 0x8FAAA2 : 0x526D66);
        lv_obj_set_height(lyric_labels[i], height);
        lv_label_set_long_mode(lyric_labels[i], LV_LABEL_LONG_DOT);
    }
    highlight_clip = lv_obj_create(current_viewport);
    lv_obj_remove_style_all(highlight_clip);
    lv_obj_set_pos(highlight_clip, 0, 0);
    lv_obj_set_size(highlight_clip, 0, font_lyric->line_height + 4);
    lv_obj_remove_flag(highlight_clip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
    highlight_label = label(highlight_clip, "", 0, 2, 798, font_lyric, 0xACF1CA);
    lv_label_set_long_mode(highlight_label, LV_LABEL_LONG_CLIP);
    progress = lv_bar_create(root); lv_obj_set_pos(progress, 426, 402); lv_obj_set_size(progress, 616, 5);
    lv_obj_set_style_bg_color(progress, lv_color_hex(0x2D4140), LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress, lv_color_hex(0x82E4B0), LV_PART_INDICATOR);
    time_label = label(root, "00:00  /  00:00", 1060, 389, 170, font_small, 0x8FAAA2);
    lv_timer_create(render_playback, 20, nullptr);
    return true;
}
