#pragma once

#include "Tiles.hpp"
#include <composia/Native.hpp>
#include <wininet.h>
#include <wil/resource.h>
#include <filesystem>
#include <functional>
#include <span>
#include <string>

namespace atlas {

// Blocking downloads through Windows' own HTTP cache. Use one on a worker thread.
class Http {
public:
    Http();
    struct Answer {
        std::vector<unsigned char> bytes;   // Empty when it failed.
        DWORD status{};                     // Zero when there was no answer.
        // The server asked for a pause.
        [[nodiscard]] bool busy() const noexcept { return status == 429 || status == 503 || status == 403; }
    };
    [[nodiscard]] Answer get(const std::wstring& url, std::size_t limit) const;
    using Progress = std::function<bool(std::size_t bytes)>;   // False stops.
    // A large file, which may lie at another HTTPS address than it seems. Stays out of the cache.
    [[nodiscard]] Answer file(const std::wstring& url, std::size_t limit, const Progress&) const;
    // One too large for memory, straight to a file. False leaves none behind.
    [[nodiscard]] bool save(const std::wstring& url, const std::filesystem::path&, std::uint64_t limit, const Progress&) const;

private:
    struct Head { DWORD status{}; std::uint64_t length{}; };   // Zero for what the server did not say.
    // Hands over the pieces until one is refused. True when all of them came.
    bool read(const std::wstring& url, DWORD flags, Head&, const std::function<bool(std::span<const unsigned char>)>& piece) const;
    wil::unique_hinternet session_;
};

// An address from the environment, or the usual one. A server of your own can run on this machine
// without a certificate. Anywhere else has to use HTTPS, or the result is empty.
[[nodiscard]] std::wstring service_address(const wchar_t* variable, const wchar_t* usual);
// Puts the tile in place of {z}, {x} and {y}. Empty without all three.
[[nodiscard]] std::wstring tile_address(std::wstring pattern, Tile);
}
