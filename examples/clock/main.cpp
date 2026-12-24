#include "Clock.hpp"
#include <composia/Application.hpp>
#include <shellapi.h>
#include <shlobj_core.h>

namespace {
std::filesystem::path default_folder() {
    wil::unique_cotaskmem_string folder;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, folder.put()))) { return {}; }
    return std::filesystem::path{folder.get()} / L"Composia" / L"Clock";
}
}

// composia-clock [--profile folder]
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        int count{};
        const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
        THROW_LAST_ERROR_IF(!arguments);
        auto folder = default_folder();
        if (count == 3 && std::wstring_view{arguments.get()[1]} == L"--profile") { folder = arguments.get()[2]; }
        composia::Application app;
        int result{};
        {
            clockwork::Clock clock{app, folder.empty() ? folder : folder / L"state.txt"};
            clock.show(showCommand);
            result = app.run();
        }
        app.close();
        return result;
    } catch (const std::exception&) {
    } catch (const winrt::hresult_error&) {
    }
    MessageBoxW(nullptr, L"Clock could not continue.", L"Composia Clock", MB_OK | MB_ICONERROR);
    return 1;
}
