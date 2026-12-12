#include "Logging.hpp"
#include <atomic>
#include <memory>

namespace composia {
namespace {
std::atomic<std::shared_ptr<const LogHandler>> handler;
}

void set_log_handler(LogHandler replacement) {
    // The old handler's captures may log or install a new handler during destruction.
    handler.store(replacement ? std::make_shared<const LogHandler>(std::move(replacement)) : nullptr);
}

namespace detail {

void log(LogLevel level, std::string_view message) noexcept {
    try {
        if (const auto current = handler.load()) {
            (*current)(level, message);
            return;
        }
        std::string line{level == LogLevel::warning ? "Composia warning: " : "Composia: "};
        line.append(message).push_back('\n');
        OutputDebugStringA(line.c_str());
    } catch (...) {
        // Logging never interrupts the operation it reports.
    }
}

std::string hex(HRESULT value) {
    constexpr char digits[] = "0123456789ABCDEF";
    const auto bits = static_cast<unsigned long>(value);
    std::string text{"0x00000000"};
    for (int index = 0; index != 8; ++index) {
        text[static_cast<std::size_t>(2 + index)] = digits[(bits >> (28 - 4 * index)) & 0xF];
    }
    return text;
}

}
}
