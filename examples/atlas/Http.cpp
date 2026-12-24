#include "Http.hpp"
#include <algorithm>
#include <fstream>

namespace atlas {

Http::Http() : session_(InternetOpenW(L"ComposiaAtlas/1.0 (+https://github.com/BehroozRezvani/Composia)", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0)) {
    if (!session_) { return; }
    DWORD retries = 1, timeout = 3000;
    BOOL unpack = TRUE;
    InternetSetOptionW(session_.get(), INTERNET_OPTION_CONNECT_RETRIES, &retries, sizeof(retries));
    InternetSetOptionW(session_.get(), INTERNET_OPTION_HTTP_DECODING, &unpack, sizeof(unpack));
    for (const DWORD option : {INTERNET_OPTION_CONNECT_TIMEOUT, INTERNET_OPTION_SEND_TIMEOUT, INTERNET_OPTION_RECEIVE_TIMEOUT}) {
        InternetSetOptionW(session_.get(), option, &timeout, sizeof(timeout));
    }
}

Http::Answer Http::get(const std::wstring& url, std::size_t limit) const {
    Answer answer;
    Head head;
    const bool whole = read(url, INTERNET_FLAG_NO_AUTO_REDIRECT, head, [&](std::span<const unsigned char> piece) {
        answer.bytes.insert(answer.bytes.end(), piece.begin(), piece.end());
        return answer.bytes.size() <= limit;
    });
    answer.status = head.status;
    if (!whole) { answer.bytes.clear(); }
    return answer;
}

// WinINet follows from HTTPS only to HTTPS unless a flag says otherwise.
Http::Answer Http::file(const std::wstring& url, std::size_t limit, const Progress& progress) const {
    Answer answer;
    Head head;
    const bool whole = read(url, INTERNET_FLAG_NO_CACHE_WRITE, head, [&](std::span<const unsigned char> piece) {
        answer.bytes.insert(answer.bytes.end(), piece.begin(), piece.end());
        return answer.bytes.size() <= limit && (!progress || progress(answer.bytes.size()));
    });
    answer.status = head.status;
    if (!whole) { answer.bytes.clear(); }
    return answer;
}

bool Http::save(const std::wstring& url, const std::filesystem::path& path, std::uint64_t limit, const Progress& progress) const {
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    std::uint64_t size{};
    Head head;
    const bool whole = read(url, INTERNET_FLAG_NO_CACHE_WRITE, head, [&](std::span<const unsigned char> piece) {
        size += piece.size();
        return size <= limit && file.write(reinterpret_cast<const char*>(piece.data()), static_cast<std::streamsize>(piece.size())) && (!progress || progress(static_cast<std::size_t>(size)));
    });
    file.close();
    // A connection that breaks can look like the end.
    if (whole && size && file && (!head.length || head.length == size)) { return true; }
    std::error_code error;
    std::filesystem::remove(path, error);
    return false;
}

bool Http::read(const std::wstring& url, DWORD special, Head& head, const std::function<bool(std::span<const unsigned char>)>& piece) const {
    if (!session_ || url.empty()) { return false; }
    // Let the system HTTP cache handle freshness and revalidation. Reading
    // through EOF is required for WinINet to commit a response to the cache.
    const DWORD flags = INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_AUTH | special;
    const wil::unique_hinternet response{InternetOpenUrlW(session_.get(), url.c_str(), nullptr, 0, flags, 0)};
    if (!response) { return false; }
    DWORD size = sizeof(head.status);
    if (!HttpQueryInfoW(response.get(), HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &head.status, &size, nullptr) || head.status != HTTP_STATUS_OK) { return false; }
    size = sizeof(head.length);
    if (!HttpQueryInfoW(response.get(), HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER64, &head.length, &size, nullptr)) { head.length = 0; }
    unsigned char chunk[65536];
    for (DWORD n{}; InternetReadFile(response.get(), chunk, sizeof(chunk), &n);) {
        if (!n) { return true; }
        if (!piece({chunk, n})) { return false; }
    }
    return false;
}

std::wstring service_address(const wchar_t* variable, const wchar_t* usual) {
    wchar_t value[2048]{};
    const auto n = GetEnvironmentVariableW(variable, value, ARRAYSIZE(value));
    if (!n) { return usual; }
    if (n >= ARRAYSIZE(value)) { return {}; }
    const std::wstring_view url{value, n};
    if (url.starts_with(L"https://")) { return value; }
    constexpr std::wstring_view local = L"http://127.0.0.1:";
    if (url.starts_with(local)) {
        const auto path = url.find_first_not_of(L"0123456789", local.size());
        if (path != url.npos && path > local.size() && url[path] == L'/') { return value; }
    }
    return {};
}

std::wstring tile_address(std::wstring pattern, Tile key) {
    for (const auto& [token, number] : {std::pair{L"{z}", key.z}, {L"{x}", key.x}, {L"{y}", key.y}}) {
        const auto at = pattern.find(token);
        if (at == pattern.npos) { return {}; }
        pattern.replace(at, 3, std::to_wstring(number));
    }
    return pattern;
}
}
