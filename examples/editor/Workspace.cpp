#include "Workspace.hpp"
#include "Editor.hpp"
#include <algorithm>

namespace editor {
namespace {
constexpr std::size_t recentLimit = 10;
constexpr const wchar_t* settingsName = L"settings.txt";
}

bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) noexcept {
    if (a.empty() || b.empty()) { return false; }
    if (_wcsicmp(a.c_str(), b.c_str()) == 0) { return true; }
    std::error_code error;
    return std::filesystem::equivalent(a, b, error) && !error;
}

Workspace::Workspace(composia::Application& app, Dialogs services, std::filesystem::path folder)
    : dialogs(std::move(services)), app_(app) {
    if (folder.empty()) { return; }
    store_ = std::make_unique<Store>(std::move(folder));
    if (const auto kept = store_->read(settingsName)) { read_settings(*kept, settings, recent_); }
}

Workspace::~Workspace() {
    lifetime_.end();
    windows_.clear();
}

Editor& Workspace::add_window(bool empty) {
    auto window = std::make_unique<Editor>(*this);
    auto& added = *window;
    // Step down and right from the last window, as Windows places a new one.
    if (!windows_.empty() && windows_.back()->hwnd() && !IsZoomed(windows_.back()->hwnd())) {
        RECT box{};
        GetWindowRect(windows_.back()->hwnd(), &box);
        const int by = MulDiv(32, static_cast<int>(added.dpi()), 96);
        SetWindowPos(added.hwnd(), nullptr, box.left + by, box.top + by, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    windows_.push_back(std::move(window));
    if (!empty) { added.add_page(); }
    return added;
}

void Workspace::open(Editor& target, const std::filesystem::path& given, std::optional<Encoding> encoding) {
    const auto path = std::filesystem::absolute(given).lexically_normal();
    if (!encoding) {
        for (const auto& window : windows_) {
            if (!window->hwnd()) { continue; }
            for (const auto& page : window->pages()) {
                if (!same_file(page->path, path)) { continue; }
                window->activate(*page);
                if (window.get() != &target) { SetForegroundWindow(window->hwnd()); }
                return;
            }
        }
    }
    target.load(path, encoding);
    remember(path);
}

void Workspace::drop(Editor& from, Page& page, POINT screen) {
    const auto under = GetAncestor(WindowFromPoint(screen), GA_ROOT);
    for (const auto& window : windows_) {
        if (!window->hwnd() || window->hwnd() != under || window.get() == &from) { continue; }
        POINT client = screen;
        ScreenToClient(under, &client);
        const auto at = window->to_dips(client);
        const auto count = window->pages().size();
        const auto index = at.y < TitleBar::height + 24 ? window->title_bar().index_at(at.x) : count;
        window->adopt(from.take(page), std::min(index, count));
        SetForegroundWindow(under);
        return;
    }
    RECT box{};
    GetWindowRect(from.hwnd(), &box);
    const int across = MulDiv(120, static_cast<int>(from.dpi()), 96), down = MulDiv(20, static_cast<int>(from.dpi()), 96);
    if (from.pages().size() == 1) {
        // Its only tab: the window itself follows.
        if (!IsZoomed(from.hwnd())) { SetWindowPos(from.hwnd(), nullptr, screen.x - across, screen.y - down, 0, 0, SWP_NOSIZE | SWP_NOZORDER); }
        return;
    }
    auto& window = add_window(true);
    if (!IsZoomed(from.hwnd())) {
        SetWindowPos(window.hwnd(), nullptr, screen.x - across, screen.y - down, box.right - box.left, box.bottom - box.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
    }
    window.adopt(from.take(page), 0);
    window.show();
}

void Workspace::exit() {
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        if (windows_[i]->hwnd() && !windows_[i]->may_close()) { return; }
    }
    // Destroying a window can run code that changes the list.
    std::vector<HWND> handles;
    for (const auto& window : windows_) { handles.push_back(window->hwnd()); }
    for (const auto handle : handles) { if (handle) { DestroyWindow(handle); } }
}

void Workspace::apply() {
    if (!settings.keepRecent) { recent_.clear(); }
    for (const auto& window : windows_) { if (window->hwnd()) { window->apply_settings(); } }
    save_settings();
}

void Workspace::save_settings() {
    if (store_) { store_->write(settingsName, write_settings(settings, recent_)); }
}

void Workspace::forget_recent() {
    recent_.clear();
    save_settings();
}

void Workspace::remember(const std::filesystem::path& path) {
    if (!settings.keepRecent) { return; }
    std::erase_if(recent_, [&](const auto& other) { return same_file(other, path); });
    recent_.insert(recent_.begin(), path);
    if (recent_.size() > recentLimit) { recent_.resize(recentLimit); }
    save_settings();
}

// The object goes once the window has finished with the message that closed it.
void Workspace::window_destroyed(Editor& window) {
    app_.post(lifetime_.guard([this, gone = &window] {
        const auto found = std::ranges::find(windows_, gone, [](const auto& w) { return w.get(); });
        if (found == windows_.end()) { return; }
        auto held = std::move(*found);
        windows_.erase(found);
        app_.retire(std::move(held));
    }));
}
}
