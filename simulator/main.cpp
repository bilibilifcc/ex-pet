#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include "lyrics_ui.h"
#include "artwork.h"
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>

struct Packet { std::string json; std::shared_ptr<Artwork> artwork; };
static std::atomic<bool> running{true};
static std::mutex packet_mutex;
static Packet pending;
static bool packet_ready;
static std::atomic<unsigned> cover_downloads{0}, state_updates{0};

static std::string timeline_identity(const cJSON *state) {
    auto *identity = cJSON_CreateObject();
    auto *lyrics = cJSON_GetObjectItemCaseSensitive(state, "lyrics");
    for (const char *key : {"lines", "plain", "bilingual", "display_mode"}) {
        auto *value = cJSON_GetObjectItemCaseSensitive(lyrics, key);
        if (value) cJSON_AddItemReferenceToObject(identity, key, value);
    }
    auto *track = cJSON_GetObjectItemCaseSensitive(state, "track");
    for (const char *key : {"session_id", "title", "artist"}) {
        auto *value = cJSON_GetObjectItemCaseSensitive(track, key);
        if (value) cJSON_AddItemReferenceToObject(identity, key, value);
    }
    char *encoded = cJSON_PrintUnformatted(identity);
    std::string result = encoded ? encoded : "{}";
    cJSON_free(encoded); cJSON_Delete(identity);
    return result;
}

static std::vector<uint8_t> request(HINTERNET connection, const std::wstring &path, size_t limit) {
    auto handle = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!handle) return {};
    std::vector<uint8_t> data;
    if (WinHttpSendRequest(handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(handle, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        if (status == 200) {
            uint8_t buffer[16384]; DWORD count;
            while (WinHttpReadData(handle, buffer, sizeof(buffer), &count) && count) {
                data.insert(data.end(), buffer, buffer + count);
                if (data.size() > limit) { data.clear(); break; }
            }
        }
    }
    WinHttpCloseHandle(handle);
    return data;
}
static void network_worker(unsigned short port) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto session = WinHttpOpen(L"LyricsP4Preview/1.1", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { if (SUCCEEDED(com)) CoUninitialize(); return; }
    WinHttpSetTimeouts(session, 700, 700, 700, 700);
    auto connection = WinHttpConnect(session, L"127.0.0.1", port, 0);
    std::string cached_id;
    std::shared_ptr<Artwork> cached_artwork;
    ULONGLONG next_attempt = 0;
    while (running && connection) {
        auto data = request(connection, L"/api/state", 2 * 1024 * 1024);
        Packet packet;
        packet.json = data.empty() ? "{}" : std::string(data.begin(), data.end());
        auto *root = cJSON_Parse(packet.json.c_str());
        auto *id = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "artwork"), "id");
        std::string identity = cJSON_IsString(id) ? id->valuestring : "";
        if (identity.size() != 64 || identity.find_first_not_of("0123456789abcdef") != std::string::npos) identity.clear();
        if (identity.empty()) { cached_id.clear(); cached_artwork.reset(); }
        else if (identity != cached_id || (!cached_artwork && GetTickCount64() >= next_attempt)) {
            auto bytes = request(connection, L"/api/cover?id=" + std::wstring(identity.begin(), identity.end()), 4 * 1024 * 1024);
            ++cover_downloads;
            cached_artwork = decode_artwork(bytes);
            cached_id = identity;
            next_attempt = GetTickCount64() + 3000;
        }
        cJSON_Delete(root);
        packet.artwork = cached_artwork;
        { std::lock_guard<std::mutex> lock(packet_mutex); pending = std::move(packet); packet_ready = true; }
        ++state_updates;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    if (SUCCEEDED(com)) CoUninitialize();
}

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
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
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
    std::filesystem::path output, state_file, cover_file, report;
    unsigned short api_port = 8765;
    int snapshot_delay = -1;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!wcscmp(args[i], L"--state-file")) {
            state_file = args[++i];
        } else if (!wcscmp(args[i], L"--snapshot")) output = args[++i];
        else if (!wcscmp(args[i], L"--cover-file")) cover_file = args[++i];
        else if (!wcscmp(args[i], L"--report")) report = args[++i];
        else if (!wcscmp(args[i], L"--snapshot-delay")) snapshot_delay = std::clamp(_wtoi(args[++i]), 100, 30000);
        else if (!wcscmp(args[i], L"--api-port")) {
            int value = _wtoi(args[++i]);
            if (value < 1 || value > 65535) { LocalFree(args); return 4; }
            api_port = (unsigned short)value;
        }
    }
    LocalFree(args);
    std::shared_ptr<Artwork> displayed_artwork;
    unsigned artwork_changes = 0, artwork_clears = 0;
    std::string timeline_signature;
    std::thread worker;
    if (state_file.empty()) worker = std::thread(network_worker, api_port);
    else {
        auto content = read_file(state_file);
        pending.json.assign(content.begin(), content.end());
        if (!cover_file.empty()) pending.artwork = decode_artwork(read_file(cover_file));
        packet_ready = true;
    }
    uint32_t started = lv_tick_get();
    int exit_code = 0;
    while (IsWindow(window)) {
        Packet packet;
        bool ready;
        { std::lock_guard<std::mutex> lock(packet_mutex); ready = packet_ready; if (ready) { packet = std::move(pending); packet_ready = false; } }
        if (ready) {
            auto *state = cJSON_Parse(packet.json.c_str());
            if (cJSON_HasObjectItem(state, "schema_version")) {
                std::string signature = timeline_identity(state);
                lyrics_ui_apply(state, signature != timeline_signature);
                timeline_signature = std::move(signature);
            } else lyrics_ui_disconnect();
            cJSON_Delete(state);
            if (packet.artwork != displayed_artwork) {
                ++artwork_changes;
                if (!packet.artwork) ++artwork_clears;
                lyrics_ui_set_artwork(packet.artwork ? &packet.artwork->cover : nullptr, packet.artwork ? &packet.artwork->background : nullptr,
                    packet.artwork ? packet.artwork->palette.accent : 0xACF1CA, packet.artwork ? packet.artwork->palette.dominant : 0x25473F);
                displayed_artwork = std::move(packet.artwork);
            }
        }
        lv_timer_handler();
        uint32_t capture_after = snapshot_delay < 0 ? (state_file.empty() ? 5000u : 1500u) : uint32_t(snapshot_delay);
        if (!output.empty() && lv_tick_get() - started > capture_after) {
            exit_code = snapshot(output) ? 0 : 3; break;
        }
        Sleep(5);
    }
    running = false;
    if (worker.joinable()) worker.join();
    if (!report.empty()) {
        std::ofstream file(report);
        file << "{\"artwork_available\":" << (displayed_artwork ? "true" : "false")
             << ",\"cover_downloads\":" << cover_downloads.load() << ",\"state_updates\":" << state_updates.load()
             << ",\"artwork_changes\":" << artwork_changes << ",\"artwork_clears\":" << artwork_clears
             << ",\"theme_accent\":" << (displayed_artwork ? displayed_artwork->palette.accent : 0xACF1CA) << "}";
    }
    // LVGL 仍持有描述符，退出前先解除引用再释放像素。
    if (IsWindow(window)) lyrics_ui_set_artwork(nullptr, nullptr);
    if (SUCCEEDED(com)) CoUninitialize();
    return exit_code;
}
