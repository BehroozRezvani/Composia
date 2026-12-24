#include "Document.hpp"
#include <composia/Native.hpp>
#include <algorithm>
#include <cwctype>
#include <stdexcept>

namespace editor {
namespace {
constexpr std::string_view utf8Mark = "\xEF\xBB\xBF", littleMark = "\xFF\xFE", bigMark = "\xFE\xFF";

std::wstring widen(std::string_view bytes, UINT page) {
    if (bytes.empty()) { return {}; }
    const auto length = static_cast<int>(bytes.size());
    std::wstring text(bytes.size(), L'\0');   // Never more UTF-16 units than bytes.
    const int count = MultiByteToWideChar(page, page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, bytes.data(), length, text.data(), length);
    if (!count) { throw std::runtime_error("The file is not valid UTF-8. Choose another encoding to open it."); }
    text.resize(static_cast<std::size_t>(count));
    return text;
}

std::wstring from_utf16(std::string_view bytes, bool big) {
    if (bytes.size() % 2) { throw std::runtime_error("The file ends in the middle of a UTF-16 character."); }
    std::wstring text(bytes.size() / 2, L'\0');
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto first = static_cast<unsigned char>(bytes[2 * i]), second = static_cast<unsigned char>(bytes[2 * i + 1]);
        text[i] = static_cast<wchar_t>(big ? first << 8 | second : second << 8 | first);
    }
    return text;
}

std::string narrow(std::wstring_view text, UINT page) {
    if (text.empty()) { return {}; }
    const auto length = static_cast<int>(text.size());
    const DWORD flags = page == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    const int size = WideCharToMultiByte(page, flags, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (!size) { throw std::runtime_error("The text contains half of a surrogate pair and cannot be saved as UTF-8."); }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    THROW_LAST_ERROR_IF(!WideCharToMultiByte(page, flags, text.data(), length, bytes.data(), size, nullptr, nullptr));
    return bytes;
}

std::string to_utf16(std::wstring_view text, bool big) {
    std::string bytes;
    bytes.reserve(2 + 2 * text.size());
    bytes = big ? bigMark : littleMark;
    for (const wchar_t c : text) {
        const char low = static_cast<char>(c & 0xFF), high = static_cast<char>(c >> 8);
        bytes += big ? high : low;
        bytes += big ? low : high;
    }
    return bytes;
}

std::wstring with_endings(std::wstring_view text, std::wstring_view ending) {
    std::wstring result;
    result.reserve(text.size() + (ending.size() - 1) * static_cast<std::size_t>(std::ranges::count(text, L'\r')));
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != L'\r' && text[i] != L'\n') { result += text[i]; continue; }
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') { ++i; }
        result += ending;
    }
    return result;
}
}

Encoding detect_encoding(std::string_view bytes) noexcept {
    if (bytes.starts_with(utf8Mark)) { return Encoding::utf8_bom; }
    if (bytes.starts_with(littleMark)) { return Encoding::utf16_le; }
    if (bytes.starts_with(bigMark)) { return Encoding::utf16_be; }
    // Text without a mark holds no NUL unless it is UTF-16, where Latin letters and line
    // breaks leave zeros on one side only.
    if (bytes.size() >= 2 && bytes.size() % 2 == 0) {
        const auto sample = bytes.substr(0, 4096);
        std::size_t even{}, odd{};
        for (std::size_t i = 0; i < sample.size(); ++i) {
            if (!sample[i]) { ++(i % 2 ? odd : even); }
        }
        const auto many = sample.size() / 8 + 1;
        if (odd >= many && !even) { return Encoding::utf16_le; }
        if (even >= many && !odd) { return Encoding::utf16_be; }
    }
    return bytes.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
        static_cast<int>(bytes.size()), nullptr, 0) ? Encoding::utf8 : Encoding::ansi;
}

Document decode(std::string_view bytes, std::optional<Encoding> encoding) {
    Document doc;
    doc.encoding = encoding.value_or(detect_encoding(bytes));
    const auto skip = [&](std::string_view mark) { if (bytes.starts_with(mark)) { bytes.remove_prefix(mark.size()); } };
    std::wstring text;
    switch (doc.encoding) {
    case Encoding::ansi: text = widen(bytes, CP_ACP); break;
    case Encoding::utf16_le: skip(littleMark); text = from_utf16(bytes, false); break;
    case Encoding::utf16_be: skip(bigMark); text = from_utf16(bytes, true); break;
    case Encoding::utf8:
    case Encoding::utf8_bom: skip(utf8Mark); text = widen(bytes, CP_UTF8); break;
    }
    if (text.find(L'\0') != text.npos) {
        throw std::runtime_error("The file contains NUL characters. It is probably not a text file.");
    }
    if (const auto first = text.find_first_of(L"\r\n"); first != text.npos) {
        doc.ending = text[first] == L'\n' ? LineEnding::lf :
            first + 1 < text.size() && text[first + 1] == L'\n' ? LineEnding::crlf : LineEnding::cr;
    }
    doc.text = with_endings(text, L"\r");
    return doc;
}

std::string encode(std::wstring_view text, Encoding encoding, LineEnding ending) {
    const auto lines = with_endings(text, ending == LineEnding::crlf ? L"\r\n" : ending == LineEnding::lf ? L"\n" : L"\r");
    switch (encoding) {
    case Encoding::ansi: return narrow(lines, CP_ACP);
    case Encoding::utf16_le: return to_utf16(lines, false);
    case Encoding::utf16_be: return to_utf16(lines, true);
    case Encoding::utf8_bom: return std::string{utf8Mark} + narrow(lines, CP_UTF8);
    case Encoding::utf8: break;
    }
    return narrow(lines, CP_UTF8);
}

bool representable(std::wstring_view text, Encoding encoding) {
    // Where Windows uses UTF-8 as the ANSI code page, WideCharToMultiByte accepts no replacement report.
    if (encoding != Encoding::ansi || text.empty() || GetACP() == CP_UTF8) { return true; }
    BOOL replaced{};
    const auto length = static_cast<int>(text.size());
    THROW_LAST_ERROR_IF(!WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text.data(), length, nullptr, 0, nullptr, &replaced));
    return !replaced;
}

Document read_document(const std::filesystem::path& path, std::optional<Encoding> encoding) {
    const wil::unique_hfile file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    THROW_LAST_ERROR_IF(!file);
    LARGE_INTEGER size{};
    THROW_IF_WIN32_BOOL_FALSE(GetFileSizeEx(file.get(), &size));
    if (static_cast<std::uint64_t>(size.QuadPart) > documentLimit) { throw std::runtime_error("The editor opens files up to 16 MiB."); }
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD count{};
    THROW_IF_WIN32_BOOL_FALSE(ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr));
    if (count != bytes.size()) { throw std::runtime_error("The file changed while it was being read."); }
    return decode(bytes, encoding);
}

void write_file(const std::filesystem::path& path, std::string_view bytes) {
    GUID id{};
    THROW_IF_FAILED(CoCreateGuid(&id));
    wchar_t name[40]{};
    StringFromGUID2(id, name, 40);
    const auto temporary = path.parent_path() / (std::wstring(name) + L".tmp");
    wil::unique_hfile file{CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
    THROW_LAST_ERROR_IF(!file);
    auto cleanup = wil::scope_exit([&] { file.reset(); DeleteFileW(temporary.c_str()); });
    DWORD written{};
    THROW_IF_WIN32_BOOL_FALSE(WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr));
    if (written != bytes.size()) { throw std::runtime_error("The file could not be written completely."); }
    THROW_IF_WIN32_BOOL_FALSE(FlushFileBuffers(file.get()));
    file.reset();
    // ReplaceFile keeps the attributes and access rules of a file that is already there.
    if (!ReplaceFileW(path.c_str(), temporary.c_str(), nullptr, 0, nullptr, nullptr)) {
        THROW_LAST_ERROR_IF(GetLastError() != ERROR_FILE_NOT_FOUND);
        THROW_IF_WIN32_BOOL_FALSE(MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH));
    }
    cleanup.release();
}

void write_document(const std::filesystem::path& path, const Document& doc) {
    const auto bytes = encode(doc.text, doc.encoding, doc.ending);
    if (bytes.size() > documentLimit) { throw std::runtime_error("The file would exceed 16 MiB, the most the editor can open again."); }
    write_file(path, bytes);
}

DocumentStats count_stats(std::wstring_view text) noexcept {
    DocumentStats stats;
    stats.characters = text.size();
    bool inWord{};
    for (std::size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (ch == L'\r') {
            ++stats.lines;
            inWord = false;
            if (i + 1 < text.size() && text[i + 1] == L'\n') { ++i; }
        } else if (ch == L'\n') {
            ++stats.lines;
            inWord = false;
        } else if (std::iswspace(static_cast<std::wint_t>(ch)) != 0) {
            inWord = false;
        } else if (!inWord) {
            ++stats.words;
            inWord = true;
        }
    }
    return stats;
}

std::wstring_view label(Encoding encoding) noexcept {
    switch (encoding) {
    case Encoding::ansi: return L"ANSI";
    case Encoding::utf16_le: return L"UTF-16 LE";
    case Encoding::utf16_be: return L"UTF-16 BE";
    case Encoding::utf8_bom: return L"UTF-8 with BOM";
    case Encoding::utf8: break;
    }
    return L"UTF-8";
}

std::wstring_view label(LineEnding ending) noexcept {
    return ending == LineEnding::crlf ? L"Windows (CRLF)" : ending == LineEnding::lf ? L"Unix (LF)" : L"Macintosh (CR)";
}
}
