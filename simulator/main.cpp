#include <windows.h>
#include <shellapi.h>
#include "lyrics_ui.h"
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>

static std::vector<unsigned char> read_file(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
static bool snapshot(const std::filesystem::path &path) {
    auto *buffer = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_ARGB8888);
    if (!buffer) return false;
    BITMAPFILEHEADER file = {};
    BITMAPINFOHEADER info = {};
    info.biSize = sizeof(info); info.biWidth = buffer->header.w; info.biHeight = -(LONG)buffer->header.h;
    info.biPlanes = 1; info.biBitCount = 32; info.biSizeImage = info.biWidth * buffer->header.h * 4;
    file.bfType = 0x4d42; file.bfOffBits = sizeof(file) + sizeof(info); file.bfSize = file.bfOffBits + info.biSizeImage;
    std::ofstream out(path, std::ios::binary);
    out.write((char *)&file, sizeof(file)); out.write((char *)&info, sizeof(info));
    for (uint32_t y = 0; y < buffer->header.h; ++y) out.write((char *)buffer->data + y * buffer->header.stride, buffer->header.w * 4);
    lv_draw_buf_destroy(buffer);
    return out.good();
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    lv_init();
    auto *display = lv_windows_create_display(L"P4 歌词界面预览", 1280, 452, 100, true, true);
    if (!display) return 1;
    auto window = lv_windows_get_display_window_handle(display);
    wchar_t executable[MAX_PATH];
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    auto fonts = std::filesystem::path(executable).parent_path() / "fonts";
    auto regular = read_file(fonts / "lyrics_regular.ttf");
    auto medium = read_file(fonts / "lyrics_medium.ttf");
    if (regular.empty() || medium.empty() || !lyrics_ui_create(regular.data(), regular.size(), medium.data(), medium.size())) return 2;
    int argc;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path output;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!wcscmp(args[i], L"--state-file")) {
            auto content = read_file(args[++i]);
            content.push_back(0);
            auto *state = cJSON_Parse((char *)content.data());
            if (state) { lyrics_ui_apply(state, true); cJSON_Delete(state); }
        } else if (!wcscmp(args[i], L"--snapshot")) output = args[++i];
    }
    LocalFree(args);
    uint32_t started = lv_tick_get();
    while (IsWindow(window)) {
        lv_timer_handler();
        if (!output.empty() && lv_tick_get() - started > 1500) return snapshot(output) ? 0 : 3;
        Sleep(5);
    }
    return 0;
}
