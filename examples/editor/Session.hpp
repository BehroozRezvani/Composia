#pragma once

#include "Document.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// A tab as the next run finds it. Unsaved text is in a file of its own, named after the id.
struct SavedTab {
    unsigned id{};
    std::filesystem::path path;
    Encoding encoding{Encoding::utf8};
    LineEnding ending{LineEnding::crlf};
    long start{}, end{};
    bool unsaved{};
    long long written{};    // When the file last matched the document, in its clock's ticks.
    bool operator==(const SavedTab&) const = default;
};
struct SavedWindow {
    int x{}, y{}, width{}, height{};   // Screen pixels.
    bool maximized{};
    std::size_t active{};
    std::vector<SavedTab> tabs;
    bool operator==(const SavedWindow&) const = default;
};
struct Session {
    std::vector<SavedWindow> windows;
    bool operator==(const Session&) const = default;
};
[[nodiscard]] std::string write_session(const Session&);
// Drops what it cannot read, down to an empty session.
[[nodiscard]] Session read_session(std::string_view);
}
