#pragma once

#include "Settings.hpp"
#include <condition_variable>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace editor {

// Small files in a folder of their own. Writes happen on a worker in order. A newer write of a
// file replaces one still waiting, so fast typing costs one write at a time.
class Store {
public:
    explicit Store(std::filesystem::path folder);
    ~Store();   // Finishes the writes that wait.
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    [[nodiscard]] std::optional<std::string> read(const std::wstring& name) const;
    void write(std::wstring name, std::string bytes) { queue(std::move(name), std::move(bytes)); }
    void remove(std::wstring name) { queue(std::move(name), std::nullopt); }
    void flush();
    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }

private:
    void queue(std::wstring name, std::optional<std::string> bytes);
    void work(std::stop_token);
    std::filesystem::path folder_;
    std::mutex mutex_;
    std::condition_variable_any wake_, idle_;
    std::map<std::wstring, std::optional<std::string>> waiting_;
    bool writing_{};
    std::jthread worker_;
};

// Plain text, one setting a line. Reading skips lines it does not know and clamps bad values,
// so a damaged or newer file costs a setting, never a start.
[[nodiscard]] std::string write_settings(const Settings&, const std::vector<std::filesystem::path>& recent);
void read_settings(std::string_view, Settings&, std::vector<std::filesystem::path>& recent);
}
