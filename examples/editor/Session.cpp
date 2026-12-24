#include "Session.hpp"
#include "Lines.hpp"
#include <sstream>

namespace editor {
std::string write_session(const Session& session) {
    std::ostringstream out;
    for (const auto& window : session.windows) {
        out << "window " << window.x << ' ' << window.y << ' ' << window.width << ' ' << window.height << ' ' << (window.maximized ? 1 : 0)
            << ' ' << window.active << '\n';
        for (const auto& tab : window.tabs) {
            out << "tab " << tab.id << ' ' << static_cast<int>(tab.encoding) << ' ' << static_cast<int>(tab.ending) << ' ' << tab.start << ' '
                << tab.end << ' ' << (tab.unsaved ? 1 : 0) << ' ' << tab.written << ' ' << lines::narrow(tab.path.wstring()) << '\n';
        }
    }
    return out.str();
}

Session read_session(std::string_view text) {
    Session session;
    lines::each(text, [&](std::string_view name, std::string_view value) {
        if (name == "window") {
            SavedWindow window;
            window.x = lines::number(value, 0, -100'000, 100'000);
            window.y = lines::number(value, 0, -100'000, 100'000);
            window.width = lines::number(value, 0, 0, 100'000);
            window.height = lines::number(value, 0, 0, 100'000);
            window.maximized = lines::number(value, 0, 0, 1) != 0;
            window.active = lines::number<std::size_t>(value, 0, 0, 10'000);
            session.windows.push_back(std::move(window));
        } else if (name == "tab" && !session.windows.empty()) {
            SavedTab tab;
            tab.id = lines::number<unsigned>(value, 0, 0, UINT_MAX);
            tab.encoding = static_cast<Encoding>(lines::number(value, 3, 0, 4));
            tab.ending = static_cast<LineEnding>(lines::number(value, 0, 0, 2));
            tab.start = lines::number(value, 0L, 0L, LONG_MAX);
            tab.end = lines::number(value, 0L, 0L, LONG_MAX);
            tab.unsaved = lines::number(value, 0, 0, 1) != 0;
            tab.written = lines::number(value, 0LL, LLONG_MIN, LLONG_MAX);
            tab.path = lines::widen(value);
            if (tab.id && (tab.unsaved || !tab.path.empty())) { session.windows.back().tabs.push_back(std::move(tab)); }
        }
    });
    std::erase_if(session.windows, [](const SavedWindow& window) { return window.tabs.empty(); });
    return session;
}
}
