#include "LensWindow.hpp"
#include <shellapi.h>
#include <shlobj_core.h>

namespace {
std::filesystem::path default_folder() {
    wil::unique_cotaskmem_string folder;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, folder.put()))) { return {}; }
    return std::filesystem::path{folder.get()} / L"Composia" / L"Lens";
}
}

// composia-lens [--warp] [--profile folder]
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        int count{};
        const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
        THROW_LAST_ERROR_IF(!arguments);
        bool warp{};
        auto folder = default_folder();
        for (int i = 1; i < count; ++i) {
            const std::wstring_view argument{arguments.get()[i]};
            if (argument == L"--warp") { warp = true; }
            else if (argument == L"--profile" && i + 1 < count) { folder = arguments.get()[++i]; }
        }
        composia::Application app{warp};
        int result{};
        {
            lens::LensWindow window{app, folder.empty() ? folder : folder / L"colors.txt"};
            window.show(showCommand);
            result = app.run();
        }
        app.close();
        return result;
    } catch (const winrt::hresult_error&) {
    } catch (const std::exception&) {
    }
    MessageBoxW(nullptr, L"Lens could not continue.", L"Composia Lens", MB_OK | MB_ICONERROR);
    return 1;
}
