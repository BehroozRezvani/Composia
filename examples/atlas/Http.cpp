#include "Http.hpp"
#include <algorithm>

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

Http::Answer Http::get(const std::wstring& url, std::size_t limit) const { return read(url, limit, INTERNET_FLAG_NO_AUTO_REDIRECT, {}); }

// WinINet follows from HTTPS only to HTTPS unless a flag says otherwise.
Http::Answer Http::file(const std::wstring& url, std::size_t limit, const Progress& progress) const { return read(url, limit, INTERNET_FLAG_NO_CACHE_WRITE, progress); }

Http::Answer Http::read(const std::wstring& url, std::size_t limit, DWORD special, const Progress& progress) const {
    Answer answer;
    if (!session_ || url.empty()) { return answer; }
    // Let the system HTTP cache handle freshness and revalidation. Reading
    // through EOF is required for WinINet to commit a response to the cache.
    const DWORD flags = INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_AUTH | special;
    const wil::unique_hinternet response{InternetOpenUrlW(session_.get(), url.c_str(), nullptr, 0, flags, 0)};
    if (!response) { return answer; }
    DWORD size = sizeof(answer.status);
    if (!HttpQueryInfoW(response.get(), HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &answer.status, &size, nullptr) ||
        answer.status != HTTP_STATUS_OK) { return answer; }
    unsigned char chunk[16384];
    for (DWORD n{}; InternetReadFile(response.get(), chunk, sizeof(chunk), &n);) {
        if (!n) { return answer; }
        if (answer.bytes.size() + n > limit) { break; }
        answer.bytes.insert(answer.bytes.end(), chunk, chunk + n);
        if (progress && !progress(answer.bytes.size())) { break; }
    }
    answer.bytes.clear();
    return answer;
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
