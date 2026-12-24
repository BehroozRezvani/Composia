#include "Atlas.hpp"
#include <composia/Application.hpp>
#include <shellapi.h>

// composia-atlas [--offline] [route.gpx]
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        int count{};
        const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
        THROW_LAST_ERROR_IF(!arguments);
        bool online = true;
        std::filesystem::path route;
        for (int i = 1; i < count; ++i) {
            const std::wstring_view argument{arguments.get()[i]};
            if (argument == L"--offline") { online = false; }
            else { route = argument; }
        }
        composia::Application app;
        int result{};
        {
            atlas::Atlas window{app, online};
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
