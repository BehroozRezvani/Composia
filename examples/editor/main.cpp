#include "Editor.hpp"
#include <shellapi.h>
#include <shlobj_core.h>
#include <algorithm>

namespace {
std::filesystem::path default_folder() {
    wil::unique_cotaskmem_string folder;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, folder.put()))) { return {}; }
    return std::filesystem::path{folder.get()} / L"Composia" / L"Editor";
}

// Gives the paths to the editor that is already open. False if none answers.
bool hand_over(const std::vector<std::filesystem::path>& paths) {
    std::wstring list;
    for (const auto& path : paths) { (list += path.wstring()) += L'\0'; }
    // The first editor may still be starting.
    for (int attempt = 0; attempt < 20; ++attempt, Sleep(100)) {
        HWND window{};
        EnumWindows([](HWND candidate, LPARAM found) -> BOOL {
            if (!GetPropW(candidate, editor::Editor::mark)) { return TRUE; }
            *reinterpret_cast<HWND*>(found) = candidate;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&window));
        if (!window) { continue; }
        DWORD process{};
        GetWindowThreadProcessId(window, &process);
        AllowSetForegroundWindow(process);
        COPYDATASTRUCT data{editor::Editor::handOver, static_cast<DWORD>(list.size() * sizeof(wchar_t)), list.data()};
        DWORD_PTR taken{};
        return SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 5000, &taken) && taken;
    }
    return false;
}
}

// composia-editor [--profile folder] [files]
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) {
    try {
        int count{};
        const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
        THROW_LAST_ERROR_IF(!arguments);
        std::filesystem::path folder;
        std::vector<std::filesystem::path> files;
        bool shared{};
        for (int i = 1; i < count; ++i) {
            const std::wstring_view argument{arguments.get()[i]};
            if (argument == L"--profile" && i + 1 < count) { folder = std::filesystem::absolute(arguments.get()[++i]); }
            // The open editor runs in another folder.
            else { files.push_back(std::filesystem::absolute(argument)); }
        }
        // Two programs writing one session would undo each other. A profile of its own runs alongside.
        wil::unique_mutex_nothrow only;
        if (folder.empty()) {
            folder = default_folder();
            only.reset(CreateMutexW(nullptr, FALSE, L"Local\\Composia.Editor"));
            if (GetLastError() == ERROR_ALREADY_EXISTS) {
                if (hand_over(files)) { return 0; }
                folder.clear();   // Nobody answered, so leave the session to its owner.
            } else { shared = true; }
        }
        composia::Application app;
        int code{};
        {
            editor::Workspace workspace{app, editor::Dialogs::system(), folder};
            workspace.shared = shared;
            if (!workspace.restore()) { workspace.add_window().show(show); }
            if (!files.empty()) { workspace.open_files(files); }
            code = app.run();
        }
        app.close();
        return code;
    } catch (...) {
        MessageBoxW(nullptr, editor::error_text().c_str(), L"Composia Editor", MB_OK | MB_ICONERROR);
        return 1;
    }
}
