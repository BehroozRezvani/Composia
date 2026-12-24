#pragma once

#include <composia/Native.hpp>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace atlas {

// Another program at work, without a window. It ends with the token, and with Atlas.
struct Program {
    std::filesystem::path file;
    std::vector<std::wstring> arguments;
    std::filesystem::path folder;   // Where it works.
    bool patient{};                 // Leaves the processor to others, and three quarters of the memory at most.

    struct Result {
        bool started{};
        DWORD code{};
        std::string output;         // What it wrote, up to 16 megabytes. The rest is lost.
    };
    // Blocks, so call it on a worker. Shows every piece of the output on the way.
    [[nodiscard]] Result run(const std::stop_token&, const std::function<void(std::string_view)>& piece = {}) const;
};
}
