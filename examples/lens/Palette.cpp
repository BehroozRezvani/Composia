#include "Palette.hpp"
#include <composia/Native.hpp>
#include <wincodec.h>
#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>

namespace lens {
namespace {
std::string hex(RgbColor c) { return std::format("#{:02X}{:02X}{:02X}", c.r, c.g, c.b); }

std::string narrow(std::wstring_view text) {
    if (text.empty()) { return {}; }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), size, nullptr, nullptr);
    std::ranges::replace_if(bytes, [](char c) { return static_cast<unsigned char>(c) < 0x20; }, ' ');
    return bytes;
}
std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    const int size = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), size);
    return text;
}
}

std::optional<RgbColor> parse_hex(std::string_view text) noexcept {
    if (text.starts_with('#')) { text.remove_prefix(1); }
    unsigned value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (error != std::errc{} || end != text.data() + text.size()) { return {}; }
    if (text.size() == 3) {
        const auto twice = [&](unsigned shift) { return static_cast<std::uint8_t>((value >> shift & 15) * 17); };
        return RgbColor{twice(8), twice(4), twice(0)};
    }
    if (text.size() != 6) { return {}; }
    return RgbColor{static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
}

std::string write_palette(std::span<const SwatchEntry> colors, const std::filesystem::path& target) {
    const auto kind = target.extension().wstring();
    std::string out;
    if (_wcsicmp(kind.c_str(), L".gpl") == 0) {
        out = "GIMP Palette\nName: Composia Lens\nColumns: 8\n#\n";
        for (const auto& [color, pixel, source] : colors) { out += std::format("{:3} {:3} {:3}\t{}\n", color.r, color.g, color.b, hex(color)); }
    } else if (_wcsicmp(kind.c_str(), L".css") == 0) {
        out = ":root {\n";
        for (std::size_t i = 0; i < colors.size(); ++i) { out += std::format("  --color-{}: {};\n", i + 1, hex(colors[i].color)); }
        out += "}\n";
    } else {
        for (const auto& entry : colors) { out += hex(entry.color) + '\n'; }
    }
    return out;
}

std::string write_history(std::span<const SwatchEntry> colors) {
    std::string out;
    for (const auto& [color, pixel, source] : colors) { out += std::format("{} {} {} {}\n", hex(color), pixel.x, pixel.y, narrow(source)); }
    return out;
}

std::vector<SwatchEntry> read_history(std::string_view text) {
    std::vector<SwatchEntry> colors;
    while (!text.empty() && colors.size() < LensModel::maxHistory) {
        const auto end = std::min(text.find('\n'), text.size());
        auto rest = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (rest.ends_with('\r')) { rest.remove_suffix(1); }
        const auto word = [&] {
            const auto stop = std::min(rest.find(' '), rest.size());
            const auto first = rest.substr(0, stop);
            rest.remove_prefix(std::min(stop + 1, rest.size()));
            return first;
        };
        const auto number = [&] { int value{}; const auto w = word(); std::from_chars(w.data(), w.data() + w.size(), value); return std::max(0, value); };
        const auto color = parse_hex(word());
        if (!color) { continue; }
        const int x = number(), y = number();
        colors.push_back({*color, {x, y}, widen(rest)});
    }
    return colors;
}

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

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, {}};
}

void write_png(const std::filesystem::path& path, IntSize size, std::span<const std::uint8_t> pixels, std::uint32_t stride) {
    THROW_HR_IF(E_INVALIDARG, size.empty() || pixels.size() < static_cast<std::size_t>(stride) * static_cast<std::size_t>(size.height));
    const auto factory = wil::CoCreateInstance<IWICImagingFactory>(CLSID_WICImagingFactory);
    wil::com_ptr<IWICStream> stream;
    THROW_IF_FAILED(factory->CreateStream(stream.put()));
    THROW_IF_FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    wil::com_ptr<IWICBitmapEncoder> encoder;
    THROW_IF_FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
    THROW_IF_FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
    wil::com_ptr<IWICBitmapFrameEncode> frame;
    THROW_IF_FAILED(encoder->CreateNewFrame(frame.put(), nullptr));
    THROW_IF_FAILED(frame->Initialize(nullptr));
    const auto width = static_cast<UINT>(size.width), height = static_cast<UINT>(size.height);
    THROW_IF_FAILED(frame->SetSize(width, height));
    auto format = GUID_WICPixelFormat24bppBGR;
    THROW_IF_FAILED(frame->SetPixelFormat(&format));
    wil::com_ptr<IWICBitmap> bitmap;
    THROW_IF_FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, stride, static_cast<UINT>(pixels.size()),
        const_cast<BYTE*>(pixels.data()), bitmap.put()));
    wil::com_ptr<IWICBitmapSource> opaque;
    THROW_IF_FAILED(WICConvertBitmapSource(format, bitmap.get(), opaque.put()));
    THROW_IF_FAILED(frame->WriteSource(opaque.get(), nullptr));
    THROW_IF_FAILED(frame->Commit());
    THROW_IF_FAILED(encoder->Commit());
}
}
