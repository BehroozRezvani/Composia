#include "Editor.hpp"
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) {
    try {
        composia::Application app;
        int code{};
        {
            editor::Workspace workspace{app};
            auto& window = workspace.add_window();
            int count{};
            const wil::unique_hlocal_ptr<PWSTR[]> arguments{CommandLineToArgvW(GetCommandLineW(), &count)};
            THROW_LAST_ERROR_IF(!arguments);
            for (int i = 1; i < count; ++i) {
                try { workspace.open(window, arguments.get()[i]); }
                catch (...) { workspace.dialogs.report(nullptr, editor::error_text()); }
            }
            window.show(show);
            code = app.run();
        }
        app.close();
        return code;
    } catch (...) {
        MessageBoxW(nullptr, editor::error_text().c_str(), L"Composia Editor", MB_OK | MB_ICONERROR);
        return 1;
    }
}
