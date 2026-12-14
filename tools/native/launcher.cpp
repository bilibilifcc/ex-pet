// Keep the user-facing entry point independent of PATH and the installed Qt.
#define UNICODE
#include <windows.h>
#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    wchar_t path[32768]{};
    DWORD count = GetModuleFileNameW(nullptr, path, 32768);
    if (!count || count >= 32768)
        return 1;
    std::wstring root(path);
    root.resize(root.find_last_of(L'\\'));
#ifdef EX_PET_CARD_MAKER
    const auto exe = root + L"\\bin\\CardMaker.exe";
#else
    const auto exe = root + L"\\bin\\Assistant.exe";
#endif
#ifdef EX_PET_CARD_MAKER
    for (const auto relative : {L"\\bin\\CardMaker.exe", L"\\bin\\platforms\\qwindows.dll"}) {
#else
    for (const auto relative : {L"\\bin\\Assistant.exe", L"\\bin\\platforms\\qwindows.dll"}) {
#endif
        if (GetFileAttributesW((root + relative).c_str()) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(nullptr, (std::wstring(L"请先完整解压程序目录。缺少文件\n") + relative).c_str(),
                        L"EX桌宠", MB_ICONERROR);
            return 1;
        }
    }
    SetEnvironmentVariableW(L"QT_PLUGIN_PATH",nullptr);
    SetEnvironmentVariableW(L"QT_QPA_PLATFORM_PLUGIN_PATH",nullptr);
    SetEnvironmentVariableW(L"QT_QPA_PLATFORM",L"windows:fontengine=gdi");
    SetEnvironmentVariableW(L"QT_STYLE_OVERRIDE", nullptr);
    auto command = L"\"" + exe + L"\" " + args;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION proc{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &startup, &proc)) {
        MessageBoxW(nullptr,L"无法打开程序，请检查解压目录。",L"EX桌宠",MB_ICONERROR);
        return 1;
    }
    CloseHandle(proc.hThread);
    DWORD result=0;
    if (wcscmp(args,L"--self-test")==0 || wcscmp(args,L"--self-test-switch")==0) {
        WaitForSingleObject(proc.hProcess, INFINITE);
        GetExitCodeProcess(proc.hProcess,&result);
    }
    CloseHandle(proc.hProcess);
    return int(result);
}
