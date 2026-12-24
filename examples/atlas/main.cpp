#include "Atlas.hpp"
#include <composia/Application.hpp>
#include <shellapi.h>
#include <shlobj_core.h>

namespace {
std::filesystem::path default_folder() {
    wil::unique_cotaskmem_string folder;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, folder.put()))) { return {}; }
    return std::filesystem::path{folder.get()} / L"Composia" / L"Atlas";
}
}

// composia-atlas [--offline] [--profile folder] [route.gpx]
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        int count{};
        const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
        THROW_LAST_ERROR_IF(!arguments);
        bool online = true;
        auto folder = default_folder();
        std::filesystem::path route;
        for (int i = 1; i < count; ++i) {
            const std::wstring_view argument{arguments.get()[i]};
            if (argument == L"--offline") { online = false; }
            else if (argument == L"--profile" && i + 1 < count) { folder = arguments.get()[++i]; }
            else { route = argument; }
        }
        composia::Application app;
        int result{};
        {
            atlas::Atlas window{app, online, folder.empty() ? folder : folder / L"atlas.txt"};
            window.show(showCommand);
            if (!route.empty()) { window.import_trip(route); }
            result = app.run();
        }
        app.close();
        return result;
    } catch (const std::exception&) {
    } catch (const winrt::hresult_error&) {
    }
    MessageBoxW(nullptr, L"Atlas could not continue.", L"Composia Atlas", MB_OK | MB_ICONERROR);
    return 1;
}
