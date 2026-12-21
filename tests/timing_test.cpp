#include "timing.h"
#include "pcm_mix.h"
#include "timing_store.h"
#include <filesystem>
#include "timing_wave.h"
#include <cstdio>
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed: %s at %d\n", #test, __LINE__); return 1; } } while (0)

int main() {
    using namespace timing;
    Session s;
    CHECK(!s.active() && s.period == 30 && s.work == 25);
    s.set_period(0);
    s.set_work(10);
    CHECK(s.period == 10 && s.work == 5);
    s.set_period(100);
    s.set_work(0);
    CHECK(s.period == 60 && s.work == 5);
    s.set_work(60);
    CHECK(s.work == 55);
    s.set_period(30);
    s.start_focus();
    s.watching = true;
    s.set_duration(1);
    s.start_timer();
    CHECK(!s.advance(minute - 1).timer_finished);
    s.counting = false;
    CHECK(!s.advance(minute).timer_finished && s.remaining == 1);
    s.start_timer();
    CHECK(s.advance(1).timer_finished && !s.counting && s.elapsed == 2 * minute);
    CHECK(!s.advance(0).timer_finished && !s.resting);
    CHECK(s.advance(23 * minute).phase_changed && s.resting && s.phase_ms == 5 * minute);
    CHECK(!s.totals.cycles && s.totals.work_ms == 25 * minute && !s.totals.break_ms);
    CHECK(s.advance((5 + 30 * 3) * minute + 723).phase_changed);
    CHECK(s.totals.work_ms == 100 * minute + 723 && s.totals.break_ms == 20 * minute);
    CHECK(s.totals.cycles == 4 && !s.resting && s.phase_ms == 25 * minute - 723);
    s.stop_all();
    s.advance(minute);
    CHECK(!s.active() && s.totals.work_ms == 100 * minute + 723 && s.totals.cycles == 4);
    s.start_focus();
    s.advance(26 * minute);
    s.stop_all();
    CHECK(s.totals.cycles == 4 && s.totals.break_ms == 21 * minute);

    namespace fs = std::filesystem;
    const auto dir = fs::path("timing-test-store");
    CHECK(fs::create_directory(dir));
    const char *a = "timing-test-store/stats0.bin", *b = "timing-test-store/stats1.bin";
    Store store(a, b);
    Stats stats;
    CHECK(store.restore(stats) && !stats.cycles);
    CHECK(store.persist(s.totals));
    ++s.totals.cycles;
    CHECK(store.persist(s.totals));
    CHECK(Store(a, b).restore(stats) && stats.cycles == 5 && stats.work_ms == s.totals.work_ms);
    fs::resize_file(a, 16);
    CHECK(Store(a, b).restore(stats) && stats.cycles == 4);
    CHECK(fs::remove(a) && fs::remove(b) && fs::remove(dir));

    const int16_t voice[] = {30000, -30000, 3000, 500};
    const int16_t bell[] = {30000, -30000, 1000};
    int16_t stereo[8]{};
    mix_stereo(stereo, voice, 4, bell, 3);
    CHECK(stereo[0] == 32767 && stereo[3] == -32768 && stereo[4] == 2000 && stereo[7] == 500);
    mix_stereo(stereo, nullptr, 0, bell, 3);
    CHECK(stereo[0] == 30000 && stereo[1] == 30000 && stereo[5] == 1000);
    mix_stereo(stereo, voice, 4, nullptr, 0);
    CHECK(stereo[0] == 30000 && stereo[1] == 30000 && stereo[5] == 3000);

    uint8_t wave[] = {'R','I','F','F', 54,0,0,0,'W','A','V','E',
        'J','U','N','K',1,0,0,0, 1,0,
        'f','m','t',' ',16,0,0,0,1,0,2,0,0xe0,0x2e,0,0,0x80,0xbb,0,0,4,0,16,0,
        'd','a','t','a',8,0,0,0, 0,0,200,0, 0,0,0x58,2};
    const auto sound = Wave::parse(wave, sizeof(wave));
    CHECK(sound.pcm && sound.samples() == 4);
    int16_t result[4]{};
    sound.convert(result);
    CHECK(result[0] == 100 && result[1] == 200 && result[2] == 300 && result[3] == 300);
    for (size_t len = 0; len < sizeof(wave); ++len) CHECK(!Wave::parse(wave, len).pcm);
    wave[42] = 24;
    CHECK(!Wave::parse(wave, sizeof(wave)).pcm);
    wave[42] = 16;
    wave[50] = 255;
    CHECK(!Wave::parse(wave, sizeof(wave)).pcm);
    return 0;
}
