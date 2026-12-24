#include "Files.hpp"
#include <bcrypt.h>
#include <compressapi.h>
#include <wil/resource.h>
#include <wil/result.h>
#include <format>
#include <fstream>

namespace atlas {

bool write_file(const std::filesystem::path& path, std::string_view bytes) noexcept {
    try {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        auto next = path;
        next += L".new";
        {
            std::ofstream file{next, std::ios::binary | std::ios::trunc};
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            if (!file.flush()) { return false; }
        }
        std::filesystem::rename(next, path, error);
        return !error;
    } catch (...) { LOG_CAUGHT_EXCEPTION(); return false; }
}

std::string read_file(const std::filesystem::path& path, std::size_t largest) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > largest) { return {}; }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    std::ifstream file{path, std::ios::binary};
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(file.gcount()));
    return bytes;
}

std::span<const unsigned char> resource(int id) {
    const auto found = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto loaded = found ? LoadResource(nullptr, found) : nullptr;
    return loaded ? std::span{static_cast<const unsigned char*>(LockResource(loaded)), SizeofResource(nullptr, found)} : std::span<const unsigned char>{};
}

std::vector<unsigned char> pack(std::span<const unsigned char> bytes) {
    if (bytes.empty()) { return {}; }
    COMPRESSOR_HANDLE press{};
    THROW_IF_WIN32_BOOL_FALSE(CreateCompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &press));
    const auto close = wil::scope_exit([&] { CloseCompressor(press); });
    SIZE_T size{};
    Compress(press, bytes.data(), bytes.size(), nullptr, 0, &size);
    std::vector<unsigned char> packed(size);
    THROW_IF_WIN32_BOOL_FALSE(Compress(press, bytes.data(), bytes.size(), packed.data(), packed.size(), &size));
    packed.resize(size);
    return packed;
}

std::vector<unsigned char> unpack(std::span<const unsigned char> packed) {
    DECOMPRESSOR_HANDLE press{};
    if (packed.empty() || !CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &press)) { return {}; }
    const auto close = wil::scope_exit([&] { CloseDecompressor(press); });
    SIZE_T size{};
    Decompress(press, packed.data(), packed.size(), nullptr, 0, &size);
    if (!size || size > (256u << 20)) { return {}; }
    std::vector<unsigned char> bytes(size);
    if (!Decompress(press, packed.data(), packed.size(), bytes.data(), bytes.size(), &size)) { return {}; }
    bytes.resize(size);
    return bytes;
}

std::string hash(std::span<const unsigned char> bytes) {
    unsigned char sum[32]{};
    THROW_IF_NTSTATUS_FAILED(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), sum, sizeof(sum)));
    std::string text;
    for (const auto b : sum) { text += std::format("{:02x}", b); }
    return text;
}

std::string narrow(std::wstring_view wide) {
    if (wide.empty()) { return {}; }
    const int count = static_cast<int>(wide.size()), size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, bytes.data(), size, nullptr, nullptr);
    return bytes;
}
std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    std::wstring wide(bytes.size(), L'\0');
    wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), static_cast<int>(wide.size()))));
    return wide;
}
}
