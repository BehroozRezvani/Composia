#pragma once

#include "Document.hpp"
#include <composia/Native.hpp>
#include <optional>
#include <vector>

namespace editor {
// The system's file dialogs with Notepad's Encoding box. An empty result means the user cancelled.
struct OpenChoice {
    std::vector<std::filesystem::path> paths;
    std::optional<Encoding> encoding; // Absent to detect it.
};
struct SaveChoice {
    std::filesystem::path path;
    Encoding encoding{};
};
[[nodiscard]] OpenChoice choose_open(HWND owner, const std::filesystem::path& beside = {});
[[nodiscard]] SaveChoice choose_save(HWND owner, const std::filesystem::path& current, std::wstring_view name, Encoding);
}
