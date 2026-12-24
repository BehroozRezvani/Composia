#pragma once

#include <windows.h>
#include <algorithm>
#include <charconv>
#include <string>
#include <string_view>

// The editor's own small files are UTF-8 text with a name and its values on each line.
namespace editor::lines {
inline std::string narrow(std::wstring_view text) {
    if (text.empty()) { return {}; }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), size, nullptr, nullptr);
    return bytes;
}
inline std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    const int size = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), size);
    return text;
}

// Splits off the first word of a line.
inline std::string_view word(std::string_view& line) {
    const auto end = std::min(line.find(' '), line.size());
    const auto first = line.substr(0, end);
    line.remove_prefix(std::min(end + 1, line.size()));
    return first;
}
template<class T> T number(std::string_view& line, T fallback, T low, T high) {
    const auto text = word(line);
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? std::clamp(value, low, high) : fallback;
}
template<class Each> void each(std::string_view text, Each&& visit) {
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.ends_with('\r')) { line.remove_suffix(1); }
        const auto name = word(line);
        visit(name, line);
    }
}
}
