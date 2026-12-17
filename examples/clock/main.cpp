#include "Clock.hpp"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    try {
        composia::Application app;
        int result{};
        {
            clockwork::Clock clock{app};
            clock.center_on(GetDesktopWindow());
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
