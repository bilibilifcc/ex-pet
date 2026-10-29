#include "lyrics_ui.h"
#include "karaoke_timing.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include <cstdio>
#ifdef LYRICS_ALBUM_COVER
// 共享 LVGL 9.4/9.5 图像缓存接口；升级时需核对头文件路径。
#include "src/misc/cache/instance/lv_image_cache.h"
#include "album_palette.h"
#endif

static lv_obj_t *title_label, *artist_label, *time_label, *playback_badge;
static lv_obj_t *lyrics_root;
static lv_obj_t *lyric_labels[5], *progress;
static lv_obj_t *current_viewport, *highlight_clip, *highlight_label;
static const lv_font_t *font_small, *font_body, *font_title, *font_lyric;
const lv_font_t *lyrics_ui_lyric_font() { return font_lyric; }

struct LyricWord { std::string text; double start_ms, end_ms; };
struct LyricLine { std::string text; double start_ms; std::vector<LyricWord> words; std::string translation; };
static std::vector<LyricLine> lyric_lines;
static std::vector<KaraokeSegment> current_segments;
static std::string plain_lyrics;
static int displayed_line = -999;
static int current_text_width = 0, last_scroll = -1, last_reveal = -1;
static double sampled_position = 0, sampled_duration = 0, playback_rate = 1, lyric_offset = 0;
static KaraokeProgressGuard progress_guard;
static std::string progress_track;
static uint32_t sampled_tick = 0;
static bool media_playing = false, media_connected = false;
#ifdef LYRICS_BILINGUAL
static bool bilingual;
static lv_obj_t *translation_labels[5];
static void position_lyrics() {
    const int centers[] = {94, 158, 222, 286, 350};
    const int paired_top[] = {0, 80, 176, 300, 0};
    for (int i = 0; i < 5; ++i) {
        const lv_font_t *font = i == 2 ? (bilingual ? font_body : font_lyric) : (bilingual ? font_small : font_body);
        const lv_font_t *translation_font = i == 2 ? font_lyric : font_body;
        auto *object = i == 2 ? current_viewport : lyric_labels[i];
        lv_obj_set_style_text_font(lyric_labels[i], font, 0);
        lv_obj_set_height(lyric_labels[i], font->line_height + 4);
        if (i == 2) {
            lv_obj_set_style_text_font(highlight_label, font, 0);
            lv_obj_set_height(highlight_label, font->line_height + 4);
            lv_obj_set_height(current_viewport, font->line_height + 4);
            lv_obj_set_height(highlight_clip, font->line_height + 4);
        }
        lv_obj_set_y(object, bilingual ? paired_top[i] : centers[i] - (font->line_height + 4) / 2);
        if (bilingual && (i == 0 || i == 4)) lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(translation_labels[i], paired_top[i] + font->line_height + 8);
        lv_obj_set_style_text_font(translation_labels[i], translation_font, 0);
        lv_obj_set_height(translation_labels[i], translation_font->line_height + 4);
        lv_obj_add_flag(translation_labels[i], LV_OBJ_FLAG_HIDDEN);
    }
}
#endif
#ifdef LYRICS_ALBUM_COVER
static constexpr int card_width = 260, lyric_x = 326, lyric_width = 898;
#else
static constexpr int card_width = 360, lyric_x = 426, lyric_width = 798;
#endif
#ifdef LYRICS_ALBUM_COVER
static lv_obj_t *artwork_image, *background_image, *song_card;
static const lv_image_dsc_t *previous_cover, *previous_background;
static uint32_t theme_accent = 0xACF1CA, theme_pending = 0x59766B;

void lyrics_ui_set_artwork(const lv_image_dsc_t *cover, const lv_image_dsc_t *background, uint32_t accent, uint32_t dominant) {
    theme_accent = background ? accent : 0xACF1CA;
    theme_pending = background ? blend_rgb(accent, 0x50685e, 0.55) : 0x59766B;
    lv_image_set_src(artwork_image, cover);
    lv_image_set_src(background_image, background);
    lv_image_set_pivot(background_image, 0, 0);
    lv_image_set_scale(background_image, background && background->header.w == 320 ? 1024 : 256);
    if (previous_cover) lv_image_cache_drop(previous_cover);
    if (previous_background) lv_image_cache_drop(previous_background);
    previous_cover = cover; previous_background = background;
    if (cover) lv_obj_remove_flag(artwork_image, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(artwork_image, LV_OBJ_FLAG_HIDDEN);
    if (background) lv_obj_remove_flag(background_image, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(background_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(song_card, background ? 180 : LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(song_card, lv_color_hex(background ? blend_rgb(dominant, 0x14252c, 0.18) : 0x1A2C34), 0);
    lv_obj_set_style_bg_grad_color(song_card, lv_color_hex(background ? blend_rgb(dominant, 0x1b3035, 0.22) : 0x25473F), 0);
    for (int row : {0, 1, 3, 4}) {
        uint32_t color = row == 1 || row == 3 ? (background ? 0xBDD0C8 : 0x8FAAA2) : (background ? 0x8DA69C : 0x526D66);
        lv_obj_set_style_text_color(lyric_labels[row], lv_color_hex(color), 0);
    }
    lv_obj_set_style_text_color(lyric_labels[2], lv_color_hex(current_segments.empty() ? theme_accent : theme_pending), 0);
    lv_obj_set_style_text_color(highlight_label, lv_color_hex(theme_accent), 0);
    lv_obj_set_style_text_color(playback_badge, lv_color_hex(theme_accent), 0);
    lv_obj_set_style_bg_color(progress, lv_color_hex(theme_accent), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(time_label, lv_color_hex(background ? 0xB4C9BF : 0x8FAAA2), 0);
    if (lyrics_root) lv_obj_invalidate(lyrics_root);
}
#endif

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
#ifdef LYRICS_ALBUM_COVER
static void scroll_long_text(lv_obj_t *obj) {
    lv_label_set_long_mode(obj, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_anim_duration(obj, lv_anim_speed(28), 0);
}
#endif
static std::string clock_text(int ms) {
    int seconds = ms / 1000;
    char buffer[32]; snprintf(buffer, sizeof(buffer), "%02d:%02d", seconds / 60, seconds % 60);
    return buffer;
}

static int text_width(const std::string &text) {
    lv_point_t size;
    const lv_font_t *font = font_lyric;
#ifdef LYRICS_BILINGUAL
    if (bilingual) font = font_body;
#endif
    lv_text_get_size(&size, text.c_str(), font, 0, 6, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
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
    uint32_t pending_color = 0x59766B;
    uint32_t accent_color = 0xACF1CA;
#ifdef LYRICS_ALBUM_COVER
    pending_color = theme_pending;
    accent_color = theme_accent;
#endif
    lv_obj_set_style_text_color(lyric_labels[2], lv_color_hex(timed ? pending_color : accent_color), 0);
    int width = timed ? std::max(lyric_width, current_text_width + 4) : lyric_width;
    lv_obj_set_width(lyric_labels[2], width);
    lv_obj_set_width(highlight_label, width);
    lv_label_set_long_mode(lyric_labels[2], timed ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_DOT);
#ifdef LYRICS_ALBUM_COVER
    if (!timed) scroll_long_text(lyric_labels[2]);
#endif
    lv_obj_set_x(lyric_labels[2], 0);
    lv_obj_set_x(highlight_label, 0);
    lv_obj_add_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
    last_scroll = last_reveal = -1;
}

static void render_playback(lv_timer_t *) {
    if (!media_connected || lv_screen_active() != lyrics_root) return;
    double elapsed = (double)(uint32_t)(lv_tick_get() - sampled_tick);
    double position = karaoke_playback_position(sampled_position, std::min(elapsed, 1000.0), media_playing, playback_rate, sampled_duration);
    position = progress_guard.display(position, sampled_duration);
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
#ifdef LYRICS_BILINGUAL
            set_text(translation_labels[i], line ? line->translation.c_str() : "");
            if (bilingual && i >= 1 && i <= 3 && line && !line->translation.empty())
                lv_obj_remove_flag(translation_labels[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(translation_labels[i], LV_OBJ_FLAG_HIDDEN);
#endif
        }
    }
    if (current_segments.empty()) return;
    float filled = karaoke_highlight_width(current_segments, lyric_position);
    int scroll = std::clamp((int)std::lround(filled - lyric_width * 0.7), 0, std::max(0, current_text_width - lyric_width));
    int reveal = std::clamp((int)std::lround(filled) - scroll, 0, lyric_width);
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
    progress_guard.cancel_pending_seek();
    media_connected = false;
    media_playing = false;
    set_text(playback_badge, "离线");
}

const lv_font_t *lyrics_ui_small_font() { return font_small; }
const lv_font_t *lyrics_ui_body_font() { return font_body; }
const lv_font_t *lyrics_ui_title_font() { return font_lyric; }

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
    auto identity = field(track, "media_id");
    if (identity.empty()) {
        // Preview states use media-session metadata rather than the USB ID.
        for (const char *key : {"session_id", "title", "artist", "album"}) {
            identity += field(track, key);
            identity += '\x1f';
        }
    }
    progress_guard.sample(sampled_position, sampled_tick, media_playing, playback_rate, identity != progress_track);
    progress_track = std::move(identity);
    if (timeline) {
        plain_lyrics = field(lyrics, "plain");
        auto lines = cJSON_GetObjectItem(lyrics, "lines");
        lyric_lines.clear();
        cJSON *line;
        cJSON_ArrayForEach(line, lines) {
            LyricLine parsed{field(line, "text"), number(line, "time_ms"), {}, field(line, "translation")};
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
#ifdef LYRICS_BILINGUAL
        bilingual = cJSON_IsTrue(cJSON_GetObjectItem(lyrics, "bilingual"));
        position_lyrics();
#endif
    }
    if (lyric_lines.empty()) {
        for (int i : {0, 1, 3, 4}) set_text(lyric_labels[i], "");
#ifdef LYRICS_BILINGUAL
        for (auto *object : translation_labels) lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
#endif
        auto fallback = !plain_lyrics.empty() ? plain_lyrics.substr(0, plain_lyrics.find('\n')) : title.empty() ? "让音乐与文字相遇" : "等待歌词";
        if (displayed_line != -998 || fallback != lv_label_get_text(lyric_labels[2])) {
            configure_current(fallback);
            displayed_line = -998;
        }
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
    lyrics_root = root;
    // 屏幕键盘的退格、确认等符号使用内置字体补齐。
    const_cast<lv_font_t *>(font_small)->fallback = LV_FONT_DEFAULT;
    const_cast<lv_font_t *>(font_body)->fallback = LV_FONT_DEFAULT;
    const_cast<lv_font_t *>(font_lyric)->fallback = LV_FONT_DEFAULT;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x101A21), 0);
    lv_obj_set_style_text_font(root, font_small, 0);
    lv_obj_set_style_text_color(root, lv_color_hex(0xD9E7E2), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
#ifdef LYRICS_ALBUM_COVER
    background_image = lv_image_create(root);
    lv_obj_set_pos(background_image, 0, 0);
    lv_obj_add_flag(background_image, LV_OBJ_FLAG_HIDDEN);
#endif
    auto card = lv_obj_create(root);
    lv_obj_set_pos(card, 24, 32); lv_obj_set_size(card, card_width, 388);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1A2C34), 0);
    lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x25473F), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_radius(card, 20, 0); lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_pad_all(card, 22, 0); lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
#ifdef LYRICS_ALBUM_COVER
    song_card = card;
    auto frame = lv_obj_create(card);
    lv_obj_remove_style_all(frame);
    lv_obj_set_pos(frame, 0, 0); lv_obj_set_size(frame, 216, 216);
    lv_obj_set_style_bg_color(frame, lv_color_hex(0x29433F), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(frame, 14, 0);
    lv_obj_set_style_clip_corner(frame, true, 0);
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
    auto placeholder = label(frame, "暂无封面", 0, 0, 216, font_body, 0x8FAAA2);
    lv_obj_set_style_text_align(placeholder, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(placeholder);
    artwork_image = lv_image_create(frame);
    lv_obj_set_pos(artwork_image, 0, 0);
    lv_obj_add_flag(artwork_image, LV_OBJ_FLAG_HIDDEN);
    title_label = label(card, "等待音乐播放", 0, 230, 216, font_title, 0xF1F8F3);
    lv_obj_set_height(title_label, font_title->line_height + 4);
    artist_label = label(card, "", 0, 278, 216, font_small, 0xC1D9D1);
    lv_obj_set_height(artist_label, font_small->line_height + 2);
    scroll_long_text(artist_label);
    playback_badge = label(card, "等待播放", 0, 318, 120, font_small, 0x78EDB8);
#else
    title_label = label(card, "等待音乐播放", 0, 70, 312, font_title, 0xF1F8F3);
    lv_obj_set_height(title_label, font_title->line_height * 2 + 6);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
    artist_label = label(card, "", 0, 190, 312, font_small, 0xC1D9D1);
    playback_badge = label(card, "等待播放", 0, 300, 120, font_small, 0x78EDB8);
#endif
    const int row_centers[] = {94, 158, 222, 286, 350};
    for (int i = 0; i < 5; ++i) {
        const lv_font_t *font = i == 2 ? font_lyric : font_body;
        int height = font->line_height + 4;
        lv_obj_t *parent = root;
        int x = lyric_x, y = row_centers[i] - height / 2;
        if (i == 2) {
            current_viewport = lv_obj_create(root);
            lv_obj_remove_style_all(current_viewport);
            lv_obj_set_pos(current_viewport, x, y);
            lv_obj_set_size(current_viewport, lyric_width, height);
            lv_obj_remove_flag(current_viewport, LV_OBJ_FLAG_SCROLLABLE);
            parent = current_viewport;
            x = 0; y = 2;
        }
        lyric_labels[i] = label(parent, i == 2 ? "让音乐与文字相遇" : "", x, y, lyric_width,
            font, i == 2 ? 0xACF1CA : i == 1 || i == 3 ? 0x8FAAA2 : 0x526D66);
        lv_obj_set_height(lyric_labels[i], height);
        lv_label_set_long_mode(lyric_labels[i], LV_LABEL_LONG_DOT);
#ifdef LYRICS_ALBUM_COVER
        if (i != 2) scroll_long_text(lyric_labels[i]);
#endif
#ifdef LYRICS_BILINGUAL
        translation_labels[i] = label(root, "", lyric_x, 0, lyric_width, font_small, i == 2 ? 0xD3E1DC : 0x8FAAA2);
        lv_obj_set_height(translation_labels[i], font_small->line_height + 4);
        scroll_long_text(translation_labels[i]);
        lv_obj_add_flag(translation_labels[i], LV_OBJ_FLAG_HIDDEN);
#endif
    }
    highlight_clip = lv_obj_create(current_viewport);
    lv_obj_remove_style_all(highlight_clip);
    lv_obj_set_pos(highlight_clip, 0, 0);
    lv_obj_set_size(highlight_clip, 0, font_lyric->line_height + 4);
    lv_obj_remove_flag(highlight_clip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(highlight_clip, LV_OBJ_FLAG_HIDDEN);
    highlight_label = label(highlight_clip, "", 0, 2, lyric_width, font_lyric, 0xACF1CA);
    lv_label_set_long_mode(highlight_label, LV_LABEL_LONG_CLIP);
    progress = lv_bar_create(root); lv_obj_set_pos(progress, lyric_x, 402); lv_obj_set_size(progress, lyric_width - 182, 5);
    lv_obj_set_style_bg_color(progress, lv_color_hex(0x2D4140), LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress, lv_color_hex(0x82E4B0), LV_PART_INDICATOR);
    time_label = label(root, "00:00  /  00:00", 1060, 389, 170, font_small, 0x8FAAA2);
    lv_timer_create(render_playback, 20, nullptr);
    return true;
}
