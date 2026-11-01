#include "app_theme.h"
#include "music_ui.h"
#include "lyrics_ui.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <atomic>

namespace {
lv_timer_t *refresh_timer, *spectrum_timer;
constexpr auto bg = app_theme::background, panel = app_theme::panel, accent = app_theme::accent, fg = app_theme::foreground, muted = app_theme::muted;
lv_obj_t *screen, *title, *position, *duration, *progress, *play_label, *mode, *notice;
lv_obj_t *display, *lyric_root, *lyric_labels[5], *highlight_box, *highlight, *translation;
lv_obj_t *spectrum_root, *spectrum_plot;
int bar_heights[32]{}, peak_tops[32]{};
std::atomic<uint32_t> spectrum_tick_ms{0}, spectrum_max_gap_ms{0};
bool spectrum_timing_started;
lv_obj_t *shade, *drawer, *song_list, *count_label, *volume_slider, *volume_label;
MusicActions actions;
MusicSnapshot state;
uint32_t list_revision = UINT32_MAX, track_revision = UINT32_MAX;
int list_selection = -2;
bool fft, dragging;
bool volume_dragging, volume_dirty, volume_editing, volume_inflight;
int pending_volume = 45, submitted_volume = 45;
float levels[32]{}, peak_levels[32]{};
uint32_t peak_until[32]{}, spectrum_tick_at, spectrum_track = UINT32_MAX;
void spectrum_tick(lv_timer_t *);
const lv_font_t *small, *body, *large;

lv_obj_t *label(lv_obj_t *parent, const char *value, int x, int y, int w, const lv_font_t *font, uint32_t color = fg) {
    auto *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y); lv_obj_set_width(obj, w);
    lv_label_set_text(obj, value); lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(obj, font, 0); lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}
lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius = 0) {
    auto *obj = lv_obj_create(parent); lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y); lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0); lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE); lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}
lv_obj_t *button(lv_obj_t *parent, const char *value, int x, int y, int w, int h, lv_event_cb_t cb, void *data = nullptr, bool primary = false) {
    auto *obj = lv_button_create(parent); lv_obj_set_pos(obj, x, y); lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? accent : panel), 0);
    lv_obj_set_style_radius(obj, h / 3, 0); lv_obj_set_style_shadow_width(obj, 0, 0);
    auto *text = label(obj, value, 0, 0, w, small, primary ? bg : fg);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(text);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_SHORT_CLICKED, data);
    return obj;
}
void visibility(lv_obj_t *obj, bool show) { if (show) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN); }
bool request(MusicCommand command, int value = 0) {
    if (actions.request && actions.request(command, value)) return true;
    lv_label_set_text(notice, "操作繁忙，请稍后重试"); return false;
}
void close_list(lv_event_t *) { visibility(shade, false); visibility(drawer, false); }
void choose(lv_event_t *event) {
    if (request(MusicCommand::Play, int(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))))) close_list(nullptr);
}
void rebuild_list() {
    if (list_revision == state.revision && list_selection == state.selected) return;
    lv_obj_clean(song_list); list_revision = state.revision; list_selection = state.selected;
    for (size_t i = 0; i < state.songs.size(); ++i) {
        std::string name = state.songs[i]; auto dot = name.find_last_of('.');
        std::string ext = dot == std::string::npos ? "" : name.substr(dot + 1);
        if (dot != std::string::npos) name.resize(dot);
        auto *row = button(song_list, "", 0, int(i) * 78, 446, 70, choose, reinterpret_cast<void *>(i));
        lv_obj_set_style_bg_color(row, lv_color_hex(int(i) == state.selected ? 0x263F43 : panel), 0);
        char num[12]; snprintf(num, sizeof(num), "%02u", unsigned(i + 1));
        label(row, num, 0, 15, 42, small, muted);
        label(row, name.c_str(), 52, -1, 345, body, int(i) == state.selected ? accent : fg);
        label(row, ext.c_str(), 54, 36, 330, small, muted);
    }
    if (state.songs.empty()) label(song_list, "暂无音乐，请通过上位机导入", 0, 30, 440, small, muted);
    char text[64]; snprintf(text, sizeof(text), "歌曲列表  %u 首", unsigned(state.songs.size())); lv_label_set_text(count_label, text);
}
void open_list(lv_event_t *) { rebuild_list(); visibility(shade, true); visibility(drawer, true); }
void toggle(lv_event_t *) {
    fft = !fft; visibility(lyric_root, !fft); visibility(spectrum_root, fft);
    if (actions.set_spectrum_visible) actions.set_spectrum_visible(fft);
    if (fft) {
        spectrum_timing_started = false;
        spectrum_tick_at = lv_tick_get();
        lv_timer_resume(spectrum_timer);
        spectrum_tick(nullptr);
    } else lv_timer_pause(spectrum_timer);
    lv_label_set_text(mode, fft ? "频谱 · 单击切换" : "歌词 · 单击切换");
}
void control(lv_event_t *event) { request(static_cast<MusicCommand>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)))); }
void seek(lv_event_t *event) {
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) dragging = true;
    else if (code == LV_EVENT_RELEASED) { dragging = false; request(MusicCommand::Seek, lv_slider_get_value(progress)); }
    else if (code == LV_EVENT_PRESS_LOST) dragging = false;
}
void show_volume(int value) {
    char text[32]; snprintf(text, sizeof(text), "音量 %d%%", value);
    lv_label_set_text(volume_label, text);
}
void submit_volume() {
    if (actions.request && actions.request(MusicCommand::Volume, pending_volume)) {
        submitted_volume = pending_volume;
        volume_dirty = false;
        volume_inflight = true;
    }
}
void volume_changed(lv_event_t *event) {
    auto code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) volume_dragging = true;
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) volume_dragging = false;
    else if (code != LV_EVENT_VALUE_CHANGED) return;
    pending_volume = lv_slider_get_value(volume_slider);
    volume_dirty = volume_editing = true;
    show_volume(pending_volume);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) submit_volume();
}
void refresh(lv_event_t *) { request(MusicCommand::Scan); }
void clock_text(lv_obj_t *obj, uint32_t ms, bool estimate = false) {
    char buf[32]; snprintf(buf, sizeof(buf), "%s%02lu:%02lu", estimate ? "≈" : "", (unsigned long)(ms / 60000), (unsigned long)(ms / 1000 % 60));
    lv_label_set_text(obj, buf);
}
void tick(lv_timer_t *) {
    if (lv_screen_active() != screen || !actions.snapshot || !actions.snapshot(state)) return;
    if (track_revision != state.track_revision) {
        track_revision = state.track_revision; lv_label_set_text(title, state.title.empty() ? "音乐" : state.title.c_str());
    }
    lv_label_set_text(notice, state.message.c_str());
    lv_label_set_text(play_label, state.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    // 合并拖动事件，等上一值确认后再提交最新值，避免低速读取时积压旧音量。
    if (volume_inflight && state.volume == submitted_volume) volume_inflight = false;
    if (volume_dirty && !volume_inflight) submit_volume();
    if (!volume_dragging && !volume_dirty && !volume_inflight && state.volume == pending_volume) volume_editing = false;
    if (!volume_editing) {
        pending_volume = state.volume;
        lv_slider_set_value(volume_slider, state.volume, LV_ANIM_OFF);
        show_volume(state.volume);
    }
    clock_text(position, state.position_ms); clock_text(duration, state.duration_ms, state.duration_estimated);
    if (!dragging) lv_slider_set_value(progress, state.duration_ms ? std::min<uint64_t>(1000, uint64_t(state.position_ms) * 1000 / state.duration_ms) : 0, LV_ANIM_OFF);
    if (state.duration_ms) lv_obj_remove_state(progress, LV_STATE_DISABLED); else lv_obj_add_state(progress, LV_STATE_DISABLED);
    if (!lv_obj_has_flag(drawer, LV_OBJ_FLAG_HIDDEN)) rebuild_list();
    // 频谱显示时不计算隐藏歌词的字形尺寸和逐字高亮。
    if (!fft) {
        for (int i = 0; i < 5; ++i) if (state.lyrics[i] != lv_label_get_text(lyric_labels[i])) lv_label_set_text(lyric_labels[i], state.lyrics[i].c_str());
        lv_label_set_text(highlight, state.lyrics[2].c_str());
        lv_obj_set_style_text_color(lyric_labels[2], lv_color_hex(state.word_progress < 0 ? accent : 0x59766B), 0);
        lv_point_t size;
        lv_text_get_size(&size, state.lyrics[2].c_str(), large, 0, 0, 860, LV_TEXT_FLAG_NONE);
        int left = std::max(0, int((860 - size.x) / 2));
        lv_obj_set_x(highlight_box, left); lv_obj_set_x(highlight, -left);
        lv_obj_set_width(highlight_box, std::max(1, int(size.x * std::max(0.0f, state.word_progress))));
        visibility(highlight_box, state.word_progress >= 0);
        lv_label_set_text(translation, state.translation.c_str());
    }
}

void spectrum_tick(lv_timer_t *) {
    if (!fft || lv_screen_active() != screen) return;
    MusicSpectrumSnapshot frame;
    if (actions.spectrum) {
        if (!actions.spectrum(frame)) return;
    } else {
        frame.playing = state.playing;
        frame.track_revision = state.track_revision;
        frame.bands = state.spectrum;
    }
    const uint32_t now = lv_tick_get();
    uint32_t interval = now - spectrum_tick_at;
    if (spectrum_timing_started) {
        spectrum_tick_ms.store(interval, std::memory_order_relaxed);
        uint32_t maximum = spectrum_max_gap_ms.load(std::memory_order_relaxed);
        if (interval > maximum) spectrum_max_gap_ms.store(interval, std::memory_order_relaxed);
    }
    spectrum_timing_started = true;
    float elapsed = std::clamp<uint32_t>(interval, 1, 100);
    spectrum_tick_at = now;
    if (spectrum_track != frame.track_revision) {
        spectrum_track = frame.track_revision;
        std::fill(std::begin(levels), std::end(levels), 0);
        std::fill(std::begin(peak_levels), std::end(peak_levels), 0);
        std::fill(std::begin(peak_until), std::end(peak_until), now);
    }
    const float attack = 1 - expf(-elapsed / 24);
    bool changed = false;
    for (size_t i = 0; i < 32; ++i) {
        float target = frame.playing ? frame.bands[i] : 0;
        levels[i] = target > levels[i] ? levels[i] + (target - levels[i]) * attack :
            std::max(target, levels[i] - elapsed * .16f);
        if (levels[i] >= peak_levels[i]) {
            peak_levels[i] = levels[i]; peak_until[i] = now + 130;
        } else if (int32_t(now - peak_until[i]) >= 0)
            peak_levels[i] = std::max(levels[i], peak_levels[i] - elapsed * .045f);
        int height = std::max(2, int(lroundf(levels[i] * 230 / 100)));
        if (bar_heights[i] != height) { bar_heights[i] = height; changed = true; }
        int top = std::max(0, int(lroundf(244 - peak_levels[i] * 230 / 100)));
        if (peak_tops[i] != top) { peak_tops[i] = top; changed = true; }
    }
    // 一次标记一个区域，避免64个控件多次失效撑满LVGL的32项脏区队列后整屏重绘。
    if (changed) lv_obj_invalidate(spectrum_plot);
}

void draw_spectrum(lv_event_t *event) {
    auto *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(spectrum_plot, &bounds);
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lv_color_hex(accent);
    rect.bg_opa = LV_OPA_COVER;
    // 实心矩形不使用渐变、圆角或透明层，保留原有绿色主题。
    for (size_t i = 0; i < 32; ++i) {
        int x = bounds.x1 + 20 + int(i) * 26;
        int height = std::max(2, bar_heights[i]);
        lv_area_t bar = {x, bounds.y1 + 250 - height, x + 15, bounds.y1 + 249};
        lv_draw_rect(layer, &rect, &bar);
        int top = peak_tops[i];
        lv_area_t peak = {x, bounds.y1 + top, x + 15, bounds.y1 + top + 1};
        lv_draw_rect(layer, &rect, &peak);
    }
}
} // namespace
void music_ui_create(MusicActions callbacks) {
    actions = callbacks; small = lyrics_ui_small_font(); body = lyrics_ui_body_font(); large = lyrics_ui_lyric_font();
    if (!small) small = LV_FONT_DEFAULT;
    if (!body) body = small;
    if (!large) large = body;
    screen = lv_obj_create(nullptr); lv_obj_set_style_bg_color(screen, lv_color_hex(bg), 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    auto *cover = box(screen, 72, 60, 196, 196, panel, 22);
    auto *icon = label(cover, LV_SYMBOL_AUDIO, 0, 0, 190, large, accent); lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(icon);
    title = label(screen, "音乐", 30, 277, 280, body); lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    display = box(screen, 354, 28, 866, 300, bg, 12); lv_obj_add_flag(display, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(display, toggle, LV_EVENT_SHORT_CLICKED, nullptr);
    lyric_root = box(display, 0, 0, 866, 300, bg); lv_obj_set_style_bg_opa(lyric_root, LV_OPA_TRANSP, 0);
    const int y[] = {8, 67, 126, 201, 258};
    for (int i = 0; i < 5; ++i) {
        lyric_labels[i] = label(lyric_root, i == 2 ? "选择一首音乐" : "", 0, y[i], 860, i == 2 ? large : body,
            i == 2 ? accent : i == 0 || i == 4 ? 0x526D66 : muted);
        lv_obj_set_style_text_align(lyric_labels[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    highlight_box = box(lyric_root, 0, y[2], 860, 64, bg); lv_obj_set_style_bg_opa(highlight_box, LV_OPA_TRANSP, 0);
    highlight = label(highlight_box, "", 0, 0, 860, large, accent); lv_obj_set_style_text_align(highlight, LV_TEXT_ALIGN_CENTER, 0);
    visibility(highlight_box, false);
    translation = label(lyric_root, "", 0, 178, 860, small, muted); lv_obj_set_style_text_align(translation, LV_TEXT_ALIGN_CENTER, 0);
    spectrum_root = box(display, 0, 0, 866, 300, bg); visibility(spectrum_root, false);
    spectrum_plot = box(spectrum_root, 0, 0, 866, 252, bg);
    std::fill(std::begin(bar_heights), std::end(bar_heights), 2);
    std::fill(std::begin(peak_tops), std::end(peak_tops), 244);
    lv_obj_add_event_cb(spectrum_plot, draw_spectrum, LV_EVENT_DRAW_MAIN, nullptr);
    label(spectrum_root, "低频", 20, 268, 170, small, muted);
    auto *mid = label(spectrum_root, "中频", 348, 268, 170, small, muted); lv_obj_set_style_text_align(mid, LV_TEXT_ALIGN_CENTER, 0);
    auto *high = label(spectrum_root, "高频", 670, 268, 170, small, muted); lv_obj_set_style_text_align(high, LV_TEXT_ALIGN_RIGHT, 0);
    position = label(screen, "00:00", 28, 345, 100, small, muted);
    duration = label(screen, "00:00", 1138, 345, 114, small, muted); lv_obj_set_style_text_align(duration, LV_TEXT_ALIGN_RIGHT, 0);
    progress = lv_slider_create(screen); lv_obj_set_pos(progress, 142, 358); lv_obj_set_size(progress, 976, 5);
    lv_slider_set_range(progress, 0, 1000);
    lv_obj_set_style_bg_color(progress, lv_color_hex(0x294048), LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(progress, lv_color_hex(accent), LV_PART_KNOB);
    lv_obj_set_style_pad_all(progress, 5, LV_PART_KNOB);
    lv_obj_add_event_cb(progress, seek, LV_EVENT_ALL, nullptr);
    button(screen, LV_SYMBOL_LIST "  歌曲列表", 28, 385, 210, 48, open_list);
    button(screen, LV_SYMBOL_PREV, 476, 380, 76, 60, control, reinterpret_cast<void *>(MusicCommand::Previous));
    auto *play = button(screen, LV_SYMBOL_PLAY, 602, 380, 76, 60, control, reinterpret_cast<void *>(MusicCommand::Toggle), true);
    play_label = lv_obj_get_child(play, 0);
    button(screen, LV_SYMBOL_NEXT, 728, 380, 76, 60, control, reinterpret_cast<void *>(MusicCommand::Next));
    mode = label(screen, "歌词 · 单击切换", 994, 382, 258, small, muted); lv_obj_set_style_text_align(mode, LV_TEXT_ALIGN_RIGHT, 0);
    volume_label = label(screen, "音量 45%", 900, 414, 112, small, muted);
    volume_slider = lv_slider_create(screen); lv_obj_set_pos(volume_slider, 1026, 427); lv_obj_set_size(volume_slider, 218, 6);
    lv_slider_set_range(volume_slider, 0, 100); lv_slider_set_value(volume_slider, 45, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(0x294048), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(accent), LV_PART_KNOB);
    lv_obj_set_style_pad_all(volume_slider, 6, LV_PART_KNOB);
    lv_obj_set_ext_click_area(volume_slider, 18);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_ALL, nullptr);
    notice = label(screen, "", 330, 317, 850, small, muted); lv_obj_set_style_text_align(notice, LV_TEXT_ALIGN_CENTER, 0);
    shade = box(screen, 0, 0, 1280, 452, 0x050C10); lv_obj_set_style_bg_opa(shade, LV_OPA_50, 0);
    lv_obj_add_flag(shade, LV_OBJ_FLAG_CLICKABLE); lv_obj_add_event_cb(shade, close_list, LV_EVENT_SHORT_CLICKED, nullptr);
    drawer = box(screen, 780, 0, 500, 452, panel);
    lv_obj_add_flag(drawer, LV_OBJ_FLAG_CLICKABLE);
    count_label = label(drawer, "歌曲列表", 24, 24, 380, body);
    button(drawer, LV_SYMBOL_CLOSE, 428, 16, 52, 52, close_list);
    song_list = lv_obj_create(drawer); lv_obj_remove_style_all(song_list);
    lv_obj_set_pos(song_list, 24, 86); lv_obj_set_size(song_list, 452, 272); lv_obj_set_scroll_dir(song_list, LV_DIR_VER);
    button(drawer, "刷新", 370, 378, 104, 52, refresh);
    visibility(shade, false); visibility(drawer, false);
    refresh_timer = lv_timer_create(tick, 60, nullptr);
    lv_timer_pause(refresh_timer);
    spectrum_timer = lv_timer_create(spectrum_tick, 33, nullptr);
    lv_timer_pause(spectrum_timer);
}
lv_obj_t *music_ui_screen() { return screen; }
void music_ui_enter() {
    if (actions.set_spectrum_visible) actions.set_spectrum_visible(fft);
    lv_timer_resume(refresh_timer);
    spectrum_timing_started = false;
    spectrum_tick_at = lv_tick_get();
    if (fft) { lv_timer_resume(spectrum_timer); spectrum_tick(nullptr); }
    request(MusicCommand::Scan);
    tick(nullptr);
}
void music_ui_leave() {
    if (actions.set_spectrum_visible) actions.set_spectrum_visible(false);
    if (refresh_timer) lv_timer_pause(refresh_timer);
    if (spectrum_timer) lv_timer_pause(spectrum_timer);
}

MusicUiTiming music_ui_timing() {
    return {spectrum_tick_ms.load(std::memory_order_relaxed),
            spectrum_max_gap_ms.load(std::memory_order_relaxed)};
}
