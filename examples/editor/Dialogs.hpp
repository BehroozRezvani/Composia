#pragma once

#include "FileDialog.hpp"
#include "Print.hpp"
#include <functional>
#include <string>

namespace editor {

enum class Answer { yes, no, cancel };
struct Question {
    std::wstring title, detail;
    std::wstring yes{L"OK"}, no{};    // Without a second choice there is only Cancel beside the first.
};

// Everything that stops for the user, in one place so a test can answer instead.
struct Dialogs {
    std::function<Answer(HWND, const Question&)> ask;
    std::function<void(HWND, const std::wstring&)> report;
    std::function<OpenChoice(HWND, const std::filesystem::path&)> open;
    std::function<SaveChoice(HWND, const std::filesystem::path&, std::wstring_view, Encoding)> save;
    std::function<bool(HWND, PageSetup&)> pageSetup;
    std::function<std::jthread(HWND, PrintJob, std::function<void(std::wstring)>)> print;
    [[nodiscard]] static Dialogs system();
};
// The message of the exception being handled, for report.
[[nodiscard]] std::wstring error_text();
}
