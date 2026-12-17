#include "LensWindow.hpp"

#include <composia/Application.hpp>
#include <exception>
#include <string_view>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int showCommand) {
    const std::wstring_view arguments{commandLine ? commandLine : L""};
    const bool warp = arguments.find(L"--warp") != std::wstring_view::npos;
    try {
        composia::Application app{warp};
        int result{};
        {
            lens::LensWindow window{app};
            window.show(showCommand);
            result = app.run();
        }
        app.close();
        return result;
    } catch (const winrt::hresult_error&) {
    } catch (const std::exception&) {
    } catch (...) {
    }
    MessageBoxW(nullptr, L"Composia Lens could not continue.", L"Composia Lens", MB_OK | MB_ICONERROR);
    return 1;
}
