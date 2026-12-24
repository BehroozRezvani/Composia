#pragma once

#include "Http.hpp"
#include "Names.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace atlas {

// Every town in the world, which Atlas brings along, and the streets of the countries that someone
// downloaded. Opening takes a moment, so it happens on a worker when they are about to search.
class Gazetteer {
public:
    // The streets of a country as one file, by its two letters.
    struct Pack {
        std::string country;
        std::uint32_t streets{}, bytes{};
        std::string hash;   // SHA-256, in small letters.
    };
    using Get = std::function<Http::Answer(const std::string& country, const Http::Progress&)>;
    // The countries lie in the folder. Without one there are only towns. Tests bring their own packs.
    explicit Gazetteer(std::filesystem::path folder, std::vector<Pack> packs = known(), Get get = fetch);
    ~Gazetteer();
    Gazetteer(const Gazetteer&) = delete;
    Gazetteer& operator=(const Gazetteer&) = delete;
    // The table that Atlas brings along, and the server for it: GitHub, or the one named in
    // COMPOSIA_ATLAS_NAMES_URL with {country} in its address.
    [[nodiscard]] static std::vector<Pack> known();
    [[nodiscard]] static Http::Answer fetch(const std::string& country, const Http::Progress&);

    // Calls back on the worker with every part that is ready. Later calls do nothing.
    void open(std::function<void()> ready);
    // From what is open so far.
    [[nodiscard]] std::vector<Found> search(std::wstring_view query, Point from, std::size_t most = 40) const;
    // The country of the closest town, or empty at sea.
    [[nodiscard]] std::string country(Point) const;

    // What can be downloaded for a country, or nothing.
    [[nodiscard]] const Pack* offer(std::string_view country) const;
    // The countries that are here, in the order of their letters.
    [[nodiscard]] std::vector<std::string> here() const;
    enum class State { running, done, stopped, failed, unsaved };
    // One at a time. Reports on a worker, last with a state other than running.
    void download(const Pack&, std::function<void(State, std::size_t bytes)> report);
    void stop() noexcept { loader_.request_stop(); }
    void remove(const std::string& country);

private:
    [[nodiscard]] std::filesystem::path file(std::string_view country) const { return folder_ / (std::string{country} + ".names"); }
    [[nodiscard]] std::shared_ptr<const Names> towns() const;

    std::filesystem::path folder_;
    std::vector<Pack> packs_;
    Get get_;
    mutable std::mutex mutex_;
    std::shared_ptr<const Names> towns_;
    std::map<std::string, std::shared_ptr<const Names>> streets_;   // Null until it is open.
    std::jthread worker_, loader_;
};

// The country that Windows is set to, such as "GB", and what it is called there.
[[nodiscard]] std::string home_country();
[[nodiscard]] std::wstring country_name(std::string_view country);
}
