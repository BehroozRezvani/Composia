#pragma once

#include "Http.hpp"
#include "Program.hpp"
#include "Regions.hpp"
#include "Trip.hpp"
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace atlas {

// Finds the way by foot or bicycle on this computer. The work is done by Valhalla, an open-source
// route finder. Atlas downloads its programs and the roads of a region when the user asks, prepares
// them once, and then starts the program for each question. No stop leaves the computer.
class Navigator {
public:
    using Save = std::function<bool(const std::wstring& url, const std::filesystem::path& to, std::uint64_t limit, const Http::Progress&)>;
    using Run = std::function<Program::Result(const Program&, const std::stop_token&, const std::function<void(std::string_view)>&)>;
    struct Package { std::wstring address; std::uint32_t bytes{}; std::string hash; };
    // Tests bring their own.
    struct Tools {
        std::vector<Region> regions;
        Package engine;   // With Valhalla's programs.
        Save save;
        Run run;
    };
    [[nodiscard]] static Tools usual();
    // Everything lies in the folder. Without one there is no navigation.
    explicit Navigator(std::filesystem::path folder, Tools tools = usual());
    ~Navigator();
    Navigator(const Navigator&) = delete;
    Navigator& operator=(const Navigator&) = delete;

    // The smallest region around all stops: one that is here, or else one to download. Nothing when
    // the stops are too far apart, or nowhere.
    [[nodiscard]] const Region* region(std::span<const Stop>) const;
    [[nodiscard]] bool ready(const Region&) const;
    struct Here { const Region* region{}; std::uint64_t bytes{}; };
    [[nodiscard]] std::vector<Here> here() const;
    [[nodiscard]] bool has_engine() const;
    // What a download of the region comes to, in megabytes, with the programs if they are missing.
    [[nodiscard]] std::uint32_t megabytes(const Region&) const;

    // What stops it: the user, the download, the preparation, or the disk.
    enum class State { downloading, preparing, done, stopped, missing, broken, unsaved };
    // Bytes while downloading, percent while preparing.
    struct Progress { State state{}; std::uint64_t done{}, total{}; };
    // One at a time. Reports on a worker, last with done or what stopped it.
    void prepare(const Region&, std::function<void(Progress)> report);
    void stop() noexcept { maker_.request_stop(); }
    // The programs go with the last region.
    void remove(const Region&);

    enum class Outcome { found, no_road, no_way, failed };
    struct Answer { Outcome outcome{}; Route route; };
    // Calls back on a worker, unless a newer question comes first.
    void find(const Region&, std::vector<Stop>, Travel, std::function<void(Answer)> done);
    void forget();   // The question that is open.

private:
    struct Question { std::filesystem::path folder; std::string text; std::vector<Stop> stops; std::function<void(Answer)> done; };
    [[nodiscard]] std::filesystem::path place(const Region& r) const { return folder_ / r.id(); }
    [[nodiscard]] std::filesystem::path programs() const { return folder_ / L"engine"; }
    [[nodiscard]] State make(const Region&, const std::stop_token&, const std::function<void(Progress)>&);
    void answer(const std::stop_token&);

    std::filesystem::path folder_;
    Tools tools_;
    std::jthread maker_;
    std::mutex mutex_;
    std::condition_variable_any asked_;
    std::optional<Question> question_;
    std::stop_source current_;
    std::jthread finder_;
};

// The question for Valhalla, and what it makes of it.
[[nodiscard]] std::string route_question(std::span<const Stop>, Travel, std::string_view language);
[[nodiscard]] Navigator::Answer read_route(std::string_view output, std::span<const Stop>);
}
