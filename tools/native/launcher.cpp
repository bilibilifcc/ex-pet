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
    const auto exe = root + L"\\bin\\Assistant.exe";
    for (const auto relative : {L"\\bin\\Assistant.exe", L"\\bin\\platforms\\qwindows.dll",
                                L"\\runtime\\host\\pythonw.exe", L"\\tools\\native_service.py",
                                L"\\resources\\CHARACTER_CARD.md"}) {
        if (GetFileAttributesW((root + relative).c_str()) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(nullptr, (std::wstring(L"请先完整解压程序目录。缺少文件\n") + relative).c_str(),
                        L"月社妃 · 歌词同步助手", MB_ICONERROR);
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
        MessageBoxW(nullptr,L"无法打开 bin\\Assistant.exe，请检查解压目录。",L"月社妃",MB_ICONERROR);
        return 1;
    }
    CloseHandle(proc.hThread);
    DWORD result=0;
    if (wcscmp(args,L"--self-test")==0) {
        WaitForSingleObject(proc.hProcess, INFINITE);
        GetExitCodeProcess(proc.hProcess,&result);
    }
    CloseHandle(proc.hProcess);
    return int(result);
}
