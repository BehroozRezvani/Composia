#include "Store.hpp"
#include "Document.hpp"
#include "Lines.hpp"
#include <composia/Native.hpp>
#include <sstream>

namespace editor {
Store::Store(std::filesystem::path folder) : folder_(std::move(folder)), worker_([this](std::stop_token stop) { work(stop); }) {}
Store::~Store() { flush(); }

std::optional<std::string> Store::read(const std::wstring& name) const {
    const wil::unique_hfile file{CreateFileW((folder_ / name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    LARGE_INTEGER size{};
    // Unsaved text is stored as UTF-16, so it can take twice the size of a document.
    if (!file || !GetFileSizeEx(file.get(), &size) || static_cast<std::uint64_t>(size.QuadPart) > 4 * documentLimit) { return {}; }
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD count{};
    if (!ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) || count != bytes.size()) { return {}; }
    return bytes;
}

void Store::queue(std::wstring name, std::optional<std::string> bytes) {
    { const std::scoped_lock lock{mutex_}; waiting_.insert_or_assign(std::move(name), std::move(bytes)); }
    wake_.notify_one();
}

void Store::flush() {
    std::unique_lock lock{mutex_};
    idle_.wait(lock, [this] { return waiting_.empty() && !writing_; });
}

void Store::work(std::stop_token stop) {
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    std::unique_lock lock{mutex_};
    while (wake_.wait(lock, stop, [this] { return !waiting_.empty(); })) {
        auto next = waiting_.extract(waiting_.begin());
        writing_ = true;
        lock.unlock();
        try {
            if (next.mapped()) { write_file(folder_ / next.key(), *next.mapped()); }
            else { std::filesystem::remove(folder_ / next.key(), error); }
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }   // A full disk must not end the editor.
        lock.lock();
        writing_ = false;
        if (waiting_.empty()) { idle_.notify_all(); }
    }
}

namespace {
// The switches share one table, so each is written and read under the same name.
constexpr std::pair<std::string_view, bool Settings::*> switches[]{
    {"bold", &Settings::bold}, {"italic", &Settings::italic}, {"word-wrap", &Settings::wordWrap}, {"status-bar", &Settings::statusBar},
    {"open-in-tabs", &Settings::openInTabs}, {"restore-session", &Settings::restoreSession}, {"keep-recent", &Settings::keepRecent},
    {"spelling", &Settings::spelling}, {"autocorrect", &Settings::autocorrect},
    {"formatting", &Settings::formatting},
};
constexpr std::pair<std::string_view, bool FindOptions::*> findSwitches[]{
    {"match-case", &FindOptions::matchCase}, {"whole-word", &FindOptions::wholeWord}, {"wrap-around", &FindOptions::wrapAround},
};
}

std::string write_settings(const Settings& settings, const std::vector<std::filesystem::path>& recent) {
    std::ostringstream out;
    out << "theme " << static_cast<int>(settings.theme) << "\nfont " << lines::narrow(settings.font) << "\nfont-size " << settings.fontSize << '\n';
    for (const auto& [name, member] : switches) { out << name << ' ' << (settings.*member ? 1 : 0) << '\n'; }
    for (const auto& [name, member] : findSwitches) { out << name << ' ' << (settings.find.*member ? 1 : 0) << '\n'; }
    const auto& page = settings.page;
    out << "margins " << page.margins.left << ' ' << page.margins.top << ' ' << page.margins.right << ' ' << page.margins.bottom << "\nlandscape "
        << (page.landscape ? 1 : 0) << "\nheader " << lines::narrow(page.header) << "\nfooter " << lines::narrow(page.footer) << '\n';
    for (const auto& path : recent) { out << "recent " << lines::narrow(path.wstring()) << '\n'; }
    return out.str();
}

void read_settings(std::string_view text, Settings& settings, std::vector<std::filesystem::path>& recent) {
    recent.clear();
    lines::each(text, [&](std::string_view name, std::string_view value) {
        if (name == "theme") { settings.theme = static_cast<ThemeChoice>(lines::number(value, 0, 0, 2)); }
        else if (name == "font" && !value.empty() && lines::widen(value).size() < LF_FACESIZE) { settings.font = lines::widen(value); }
        else if (name == "font-size") { settings.fontSize = lines::number(value, settings.fontSize, 6, 96); }
        else if (name == "margins") {
            for (LONG RECT::* side : {&RECT::left, &RECT::top, &RECT::right, &RECT::bottom}) {
                settings.page.margins.*side = lines::number(value, settings.page.margins.*side, 0L, 20'000L);
            }
        }
        else if (name == "landscape") { settings.page.landscape = lines::number(value, 0, 0, 1) != 0; }
        else if (name == "header") { settings.page.header = lines::widen(value); }
        else if (name == "footer") { settings.page.footer = lines::widen(value); }
        else if (name == "recent" && !value.empty() && recent.size() < 10) { recent.emplace_back(lines::widen(value)); }
        for (const auto& [key, member] : switches) { if (name == key) { settings.*member = lines::number(value, settings.*member ? 1 : 0, 0, 1) != 0; } }
        for (const auto& [key, member] : findSwitches) { if (name == key) { settings.find.*member = lines::number(value, settings.find.*member ? 1 : 0, 0, 1) != 0; } }
    });
}
}
