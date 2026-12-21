#include "timing_app.h"
#include "app_manager.h"
#include "digital_display.h"
#include "lyrics_ui.h"
#include "monochrome_theme.h"
#include <cstdio>
#include <cstdlib>

namespace {
using namespace monochrome;
constexpr uint32_t orange = 0xFF993F, green = DigitalDisplay::mint, white = 0xF7F7F7;
enum class Page { Focus, Timer, Watch, Stats };
Page page = Page::Focus;
TimingServices io;
timing::Session session;
DigitalDisplay digits;
lv_obj_t *root, *surface, *primary, *left, *right, *track, *dialog;
lv_timer_t *ticker;
const lv_font_t *small_font, *body_font, *large_font;
bool localized, editing, redraw, tracking, drawn_rest, dragged;
int preferred_break;
uint32_t previous_tick, last_save, last_draw;
lv_point_t origin;
uint64_t lap;
unsigned lap_count;

const char *tr(const char *cn, const char *en) { return localized ? cn : en; }

lv_obj_t *caption(lv_obj_t *parent, const char *value, int x, int y, int width,
                  const lv_font_t *font, uint32_t color = white, lv_text_align_t align = LV_TEXT_ALIGN_CENTER) {
    auto *label = text(parent, value, x, y, width, font, color);
    lv_obj_set_style_text_align(label, align, 0);
    return label;
}

lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius) {
    auto *obj = card(parent, x, y, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    return obj;
}

void swipe(lv_event_t *event);
void enable_swipe(lv_obj_t *obj) {
    lv_obj_add_flag(obj, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK));
    lv_obj_add_event_cb(obj, swipe, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(obj, swipe, LV_EVENT_RELEASED, nullptr);
    // LVGL sends the click after RELEASED, even with PRESS_LOCK on a long drag.
    auto suppress_drag_click = [](lv_event_t *event) {
        if (dragged) lv_event_stop_processing(event);
    };
    lv_obj_add_event_cb(obj, suppress_drag_click, LV_EVENT_SHORT_CLICKED, nullptr);
    lv_obj_add_event_cb(obj, suppress_drag_click, LV_EVENT_DOUBLE_CLICKED, nullptr);
}

void button(lv_obj_t *parent, const char *label, int x, int y, int width, uint32_t color, lv_event_cb_t action) {
    auto *obj = box(parent, x, y, width, 64, color, 32);
    if (parent == surface) enable_swipe(obj);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(obj, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_center(caption(obj, label, 0, 0, width, body_font, color == control ? white : background));
    lv_obj_add_event_cb(obj, action, LV_EVENT_SHORT_CLICKED, nullptr);
}

void checkpoint() {
    if (io.save) io.save(session.totals);
    last_save = previous_tick;
}

void advance() {
    const uint32_t now = lv_tick_get();
    const auto events = session.advance(now - previous_tick);
    previous_tick = now;
    if (events.phase_changed || (session.focus && now - last_save >= timing::minute)) checkpoint();
    if (events.phase_changed && io.ring)
        io.ring(session.resting ? timing::Bell::WorkEnd : timing::Bell::BreakEnd);
    if (events.timer_finished) {
        if (io.ring) io.ring(timing::Bell::TimerEnd);
        if (page == Page::Timer) redraw = true;
    }
}

void exit_app() {
    advance();
    if (session.focus) checkpoint();
    session.stop_all();
    if (io.keep_awake) io.keep_awake(false);
    lap_count = 0;
    lap = 0;
    page = Page::Focus;
    editing = false;
    lv_obj_add_flag(dialog, LV_OBJ_FLAG_HIDDEN);
    app_manager_home();
}
void back() {
    if (!lv_obj_has_flag(dialog, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(dialog, LV_OBJ_FLAG_HIDDEN);
    } else if (editing) {
        editing = false;
        redraw = true;
    } else if (session.active()) {
        tracking = false;
        lv_obj_remove_flag(dialog, LV_OBJ_FLAG_HIDDEN);
    } else exit_app();
}

void swipe(lv_event_t *event) {
    if (!lv_obj_has_flag(dialog, LV_OBJ_FLAG_HIDDEN)) return;
    auto *input = lv_event_get_indev(event);
    if (!input) return;
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        lv_indev_get_point(input, &origin);
        tracking = true;
        dragged = false;
    } else if (tracking && lv_event_get_code(event) == LV_EVENT_RELEASED) {
        tracking = false;
        lv_point_t end;
        lv_indev_get_point(input, &end);
        const int dy = end.y - origin.y;
        const int dx = end.x - origin.x;
        dragged = std::abs(dx) > 22 || std::abs(dy) > 22;
        if (editing || std::abs(dy) < 60 || std::abs(dy) <= std::abs(dx)) return;
        const int next = int(page) + (dy < 0 ? 1 : -1);
        if (next < 0 || next > int(Page::Stats)) return;
        page = Page(next);
        redraw = true;
    }
}

void heading(const char *title) {
    caption(surface, title, 68, 30, 600, large_font, white, LV_TEXT_ALIGN_LEFT);
    char index[32];
    snprintf(index, sizeof(index), "TIMING    /    0%d", int(page) + 1);
    caption(surface, index, 902, 42, 302, small_font, muted, LV_TEXT_ALIGN_RIGHT);
    if (!editing) {
        for (int i = 0; i < 4; ++i)
            box(surface, 1228, 183 + 24 * i, 6, int(page) == i ? 18 : 6, int(page) == i ? white : border, 3);
    }
}

void update_labels() {
    if (page == Page::Timer) {
        lv_label_set_text_fmt(primary, "%02d : 00", session.duration);
    } else {
        lv_label_set_text_fmt(primary, "%d min", session.period);
        if (!editing) {
            lv_label_set_text_fmt(left, "%d min", session.work);
            lv_label_set_text_fmt(right, "%d min", session.period - session.work);
        }
    }
}
void change_slider(lv_event_t *) {
    const int value = lv_slider_get_value(track);
    if (page == Page::Timer) session.set_duration(value);
    else if (editing) {
        session.set_period(value * 5);
        session.set_work(session.period - preferred_break);
    } else {
        session.set_work(value * 5);
        lv_slider_set_value(track, session.work / 5, LV_ANIM_OFF);
    }
    update_labels();
}

void slider(int min, int max, int value, uint32_t color, uint32_t rest, int ticks) {
    constexpr int start = 120, width = 1040, top = 244;
    track = lv_slider_create(surface);
    lv_obj_remove_style_all(track);
    lv_obj_set_pos(track, start, top);
    lv_obj_set_size(track, width, 16);
    lv_obj_set_ext_click_area(track, 24);
    lv_slider_set_range(track, min, max);
    lv_slider_set_value(track, value, LV_ANIM_OFF);
    for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB}) {
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, part);
        lv_obj_set_style_bg_color(track, lv_color_hex(part == LV_PART_MAIN ? rest :
            part == LV_PART_KNOB ? white : color), part);
        lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, part);
    }
    lv_obj_set_style_pad_all(track, 12, LV_PART_KNOB);
    lv_obj_set_style_border_width(track, 3, LV_PART_KNOB);
    lv_obj_set_style_border_color(track, lv_color_hex(background), LV_PART_KNOB);
    lv_obj_add_event_cb(track, change_slider, LV_EVENT_VALUE_CHANGED, nullptr);
    for (int i = 0; i <= ticks; ++i)
        box(surface, start + width * i / ticks - 1, top + 33, 2, 9, muted, 1);
    update_labels();
}

void build_focus() {
    if (session.focus) {
        primary = caption(surface, "", 100, 42, 1080, large_font);
        lv_obj_set_style_text_letter_space(primary, 6, 0);
        digits.build(surface, 121, 268);
        return;
    }
    heading(editing ? tr("周期时长", "Period") : tr("番茄钟", "Focus"));
    caption(surface, "PERIOD", 440, 77, 400, small_font, muted);
    auto *period = box(surface, 518, 110, 244, 72, panel, 18);
    primary = caption(period, "", 0, 0, 244, large_font);
    lv_obj_center(primary);
    if (!editing) {
        enable_swipe(period);
        lv_obj_set_ext_click_area(period, 34);
        lv_obj_add_event_cb(period, [](lv_event_t *) {
            preferred_break = session.period - session.work;
            editing = true;
            redraw = true;
        }, LV_EVENT_DOUBLE_CLICKED, nullptr);
        caption(surface, tr("双击修改周期", "Double tap to edit"), 460, 190, 360, small_font, muted);
        caption(surface, "WORKING", 120, 128, 300, small_font, orange, LV_TEXT_ALIGN_LEFT);
        caption(surface, "BREAKING", 860, 128, 300, small_font, green, LV_TEXT_ALIGN_RIGHT);
        left = caption(surface, "", 120, 163, 300, large_font, orange, LV_TEXT_ALIGN_LEFT);
        right = caption(surface, "", 860, 163, 300, large_font, green, LV_TEXT_ALIGN_RIGHT);
        slider(0, session.period / 5, session.work / 5, orange, green, session.period / 5);
        button(surface, tr("开始", "Start"), 512, 338, 256, orange, [](lv_event_t *) {
            advance();
            session.start_focus();
            last_save = previous_tick;
            redraw = true;
        });
    } else {
        caption(surface, "10 min", 120, 177, 300, body_font, muted, LV_TEXT_ALIGN_LEFT);
        caption(surface, "60 min", 860, 177, 300, body_font, muted, LV_TEXT_ALIGN_RIGHT);
        slider(2, 12, session.period / 5, orange, border, 10);
        button(surface, tr("完成", "Done"), 512, 338, 256, orange, [](lv_event_t *) {
            editing = false;
            redraw = true;
        });
    }
}

void build_timer() {
    const bool setup = !session.timer_started;
    heading(!session.remaining ? tr("时间到", "Time's up") : tr("定时器", "Timer"));
    if (setup) {
        primary = caption(surface, "", 440, 124, 400, large_font, green);
        caption(surface, "1 min", 120, 177, 300, body_font, muted, LV_TEXT_ALIGN_LEFT);
        caption(surface, "60 min", 860, 177, 300, body_font, muted, LV_TEXT_ALIGN_RIGHT);
        slider(1, 60, session.duration, green, border, 59);
    } else digits.build(surface, 96, 190);
    button(surface, tr("重置", "Reset"), 400, 338, 224, control, [](lv_event_t *) {
        advance();
        session.set_duration(session.timer_started ? session.duration : 5);
        redraw = true;
    });
    const char *label = session.counting ? tr("暂停", "Pause") : setup ? tr("开始", "Start") :
        session.remaining ? tr("继续", "Resume") : tr("再来一次", "Restart");
    button(surface, label, 656, 338, 224, green, [](lv_event_t *) {
        const bool pausing = session.counting;
        advance();
        if (pausing) session.counting = false;
        else session.start_timer();
        redraw = true;
    });
}

void duration_text(lv_obj_t *label, uint64_t ms) {
    char text[40];
    snprintf(text, sizeof(text), "%02llu:%02u:%02u", (unsigned long long)(ms / 3600000),
        unsigned(ms / 60000 % 60), unsigned(ms / 1000 % 60));
    lv_label_set_text(label, text);
}

void build_watch() {
    heading(tr("秒表", "Stopwatch"));
    digits.build(surface, 96, 190);
    left = caption(surface, "", 58, 166, 268, large_font, muted);
    right = caption(surface, "", 934, 210, 140, large_font, green, LV_TEXT_ALIGN_LEFT);
    if (lap_count) {
        auto *value = caption(surface, "", 968, 128, 210, body_font);
        duration_text(value, lap);
        lv_label_set_text_fmt(caption(surface, "", 968, 94, 210, small_font, muted), "LAP  %u", lap_count);
    }
    button(surface, session.watching ? tr("计次", "Lap") : tr("归零", "Reset"),
           400, 338, 224, control, [](lv_event_t *) {
        advance();
        if (session.watching) { lap = session.elapsed; ++lap_count; }
        else { session.elapsed = lap = lap_count = 0; }
        redraw = true;
    });
    button(surface, session.watching ? tr("暂停", "Pause") : session.elapsed ?
           tr("继续", "Resume") : tr("开始", "Start"), 656, 338, 224, green, [](lv_event_t *) {
        advance();
        session.watching = !session.watching;
        redraw = true;
    });
}

lv_obj_t *storage_label;
void build_stats() {
    heading(tr("番茄钟统计", "Focus totals"));
    const char *names[] = {tr("完整循环", "Cycles"), tr("累计工作", "Working"), tr("累计休息", "Breaking")};
    lv_obj_t **values[] = {&primary, &left, &right};
    const uint32_t colors[] = {white, orange, green};
    for (int i = 0; i < 3; ++i) {
        auto *tile = box(surface, 74 + 382 * i, 130, 360, 184, panel, 24);
        caption(tile, names[i], 0, 36, 360, body_font, muted);
        *values[i] = caption(tile, "", 0, 91, 360, large_font, colors[i]);
    }
    storage_label = caption(surface, "", 70, 358, 1140, small_font, muted);
}

void update(lv_timer_t *) {
    advance();
    if (lv_screen_active() != root) return;
    if (io.keep_awake) io.keep_awake(session.focus || session.counting || session.watching);
    const bool repaint = redraw;
    if (redraw) {
        redraw = false;
        tracking = false;
        lv_obj_clean(surface);
        switch (page) {
        case Page::Focus: build_focus(); break;
        case Page::Timer: build_timer(); break;
        case Page::Watch: build_watch(); break;
        case Page::Stats: build_stats(); break;
        }
        lv_timer_set_period(ticker, page == Page::Watch && session.watching ? 40 : 100);
    }
    if (!repaint && ((page == Page::Stats && previous_tick / 1000 == last_draw / 1000) ||
                     (page == Page::Watch && !session.watching))) return;
    last_draw = previous_tick;
    if (page == Page::Focus && session.focus) {
        const auto color = session.resting ? green : orange;
        const char *phase = session.resting ? "BREAKING" : "WORKING";
        if (repaint || drawn_rest != session.resting) {
            drawn_rest = session.resting;
            lv_label_set_text(primary, phase);
            lv_obj_set_style_text_color(primary, lv_color_hex(color), 0);
        }
        const unsigned sec = (session.phase_ms + 999) / 1000;
        digits.show(sec / 60, sec % 60, color);
    } else if (page == Page::Timer && session.timer_started) {
        const unsigned sec = (session.remaining + 999) / 1000;
        digits.show(sec / 60, sec % 60, green);
    } else if (page == Page::Watch) {
        const auto ms = session.elapsed;
        digits.show(ms / 60000 % 60, ms / 1000 % 60, white);
        if (ms >= 3600000) lv_label_set_text_fmt(left, "%u h", unsigned(ms / 3600000));
        lv_label_set_text_fmt(right, ".%02u", unsigned(ms / 10 % 100));
    } else if (page == Page::Stats) {
        const auto &totals = session.totals;
        char count[32];
        snprintf(count, sizeof(count), "%llu", (unsigned long long)totals.cycles);
        lv_label_set_text(primary, count);
        duration_text(left, totals.work_ms);
        duration_text(right, totals.break_ms);
        lv_label_set_text(storage_label, io.storage_ok && io.storage_ok() ?
            tr("SD 卡累计记录    /    时 : 分 : 秒", "SD card totals    /    HH : MM : SS") :
            tr("SD 卡不可用，统计暂存于内存", "SD unavailable, totals held in memory"));
    }
}
} // namespace

void timing_app_configure(const TimingServices &services) {
    io = services;
    session.totals = services.initial;
}

lv_obj_t *timing_app_create() {
    localized = lyrics_ui_small_font() != nullptr;
    small_font = localized ? lyrics_ui_small_font() : LV_FONT_DEFAULT;
    body_font = localized ? lyrics_ui_body_font() : LV_FONT_DEFAULT;
    large_font = localized ? lyrics_ui_lyric_font() : LV_FONT_DEFAULT;
    root = screen(body_font);
    surface = box(root, 0, 0, 1280, 452, background, 0);
    enable_swipe(surface);
    dialog = box(root, 0, 0, 1280, 452, 0, 0);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_70, 0);
    lv_obj_add_flag(dialog, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN));
    auto *panel = box(dialog, 300, 90, 680, 272, monochrome::panel, 26);
    caption(panel, tr("退出将停止所有计时", "Stop all timers and exit?"), 0, 40, 680, large_font);
    caption(panel, tr("番茄钟已计入的时长会保留", "Focus time already recorded will be kept"), 0, 103, 680, small_font, muted);
    button(panel, tr("继续计时", "Keep timing"), 80, 165, 244, control, [](lv_event_t *) {
        lv_obj_add_flag(dialog, LV_OBJ_FLAG_HIDDEN);
    });
    button(panel, tr("停止并退出", "Stop and exit"), 356, 165, 244, orange, [](lv_event_t *) { exit_app(); });
    app_manager_bind_page("timing", root, true, back);
    ticker = lv_timer_create(update, 100, nullptr);
    lv_timer_pause(ticker);
    return root;
}

void timing_app_enter() {
    if (lv_timer_get_paused(ticker)) {
        previous_tick = lv_tick_get();
        lv_timer_resume(ticker);
    }
    redraw = true;
    update(nullptr);
}
void timing_app_leave() {
    // A display sleep also calls leave. Keep the monotonic clock and alarms running.
    if (!session.active()) lv_timer_pause(ticker);
}
