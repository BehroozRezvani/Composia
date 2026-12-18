#include "Atlas.hpp"
#include <composia/Application.hpp>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int showCommand) {
    try {
        composia::Application app;
        int result{};
        {
            atlas::Atlas window{app, std::wstring_view(args).find(L"--offline") == std::wstring_view::npos};
            window.show(showCommand);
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
