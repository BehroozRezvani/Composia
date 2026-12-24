#include "Workspace.hpp"
#include "Editor.hpp"
#include "Text.hpp"
#include <algorithm>

namespace editor {
namespace {
constexpr std::size_t recentLimit = 10;
constexpr const wchar_t* settingsName = L"settings.txt";
constexpr const wchar_t* sessionName = L"session.txt";
constexpr std::chrono::milliseconds sessionPause{1000};

std::wstring text_name(unsigned id) { return std::to_wstring(id) + L".txt"; }
}

bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) noexcept {
    if (a.empty() || b.empty()) { return false; }
    if (_wcsicmp(a.c_str(), b.c_str()) == 0) { return true; }
    std::error_code error;
    return std::filesystem::equivalent(a, b, error) && !error;
}

Workspace::Workspace(composia::Application& app, Dialogs services, std::filesystem::path folder)
    : dialogs(std::move(services)), app_(app), sessionPause_(app, [this] { save_session(); }) {
    if (folder.empty()) { return; }
    store_ = std::make_unique<Store>(std::move(folder));
    if (const auto kept = store_->read(settingsName)) { read_settings(*kept, settings, recent_); }
}

Workspace::~Workspace() {
    finished_ = true;
    sessionPause_.stop();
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

void Workspace::open_files(const std::vector<std::filesystem::path>& paths) {
    // The window used last is on top.
    Editor* target{};
    for (auto top = GetTopWindow(nullptr); top && !target; top = GetWindow(top, GW_HWNDNEXT)) {
        for (const auto& window : windows_) { if (window->hwnd() == top) { target = window.get(); } }
    }
    if (!target || (!paths.empty() && !settings.openInTabs && (target->page().modified() || !target->page().path.empty()))) { target = &add_window(); }
    for (const auto& path : paths) {
        try { open(*target, path); }
        catch (...) { dialogs.report(target->hwnd(), error_text()); }
    }
    if (!IsWindowVisible(target->hwnd())) { target->show(); }
    if (IsIconic(target->hwnd())) { target->show(SW_RESTORE); }
    SetForegroundWindow(target->hwnd());
}

void Workspace::receive(std::wstring list) {
    app_.post(lifetime_.guard([this, list = std::move(list)] {
        std::vector<std::filesystem::path> paths;
        for (std::size_t from = 0; from < list.size();) {
            const auto end = std::min(list.find(L'\0', from), list.size());
            if (end > from) { paths.emplace_back(list.substr(from, end - from)); }
            from = end + 1;
        }
        open_files(paths);
    }));
}

bool Workspace::restore() {
    const auto kept = keeps_session() ? store_->read(sessionName) : std::nullopt;
    if (!kept) { return false; }
    session_ = read_session(*kept);
    for (const auto& saved : session_.windows) { for (const auto& tab : saved.tabs) { lastId_ = std::max(lastId_, tab.id); } }
    for (const auto& saved : session_.windows) {
        auto& window = add_window(true);
        for (std::size_t i = 0; i < saved.tabs.size(); ++i) {
            const auto& tab = saved.tabs[i];
            try {
                Document document;
                if (tab.unsaved) {
                    const auto text = store_->read(text_name(tab.id));
                    if (!text) { continue; }
                    document = decode(*text, Encoding::utf16_le);
                    document.encoding = tab.encoding;
                    document.ending = tab.ending;
                    stored_.push_back(tab.id);
                } else { document = read_document(tab.path, tab.encoding); }
                window.restore_page(tab, std::move(document));
            } catch (...) { LOG_CAUGHT_EXCEPTION(); }   // A file that is gone takes only its own tab with it.
        }
        if (window.pages().empty()) { window.add_page(); }
        window.activate(*window.pages()[std::min(saved.active, window.pages().size() - 1)]);
        const RECT box{saved.x, saved.y, saved.x + saved.width, saved.y + saved.height};
        if (saved.width > 0 && saved.height > 0 && MonitorFromRect(&box, MONITOR_DEFAULTTONULL)) {
            SetWindowPos(window.hwnd(), nullptr, box.left, box.top, saved.width, saved.height, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        window.show(saved.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    }
    return !windows_.empty();
}

void Workspace::touch() {
    // A long document takes longer to copy and write, so it waits longer for the next pause.
    if (!keeps_session() || finished_ || sessionPause_.running()) { return; }
    std::size_t length{};
    for (const auto& window : windows_) { for (const auto& page : window->pages()) { if (page->stale) { length += length_of(*page->field); } } }
    sessionPause_.start(sessionPause + std::chrono::milliseconds{length / 2048});
}

void Workspace::save_session() {
    sessionPause_.stop();
    if (!store_ || finished_) { return; }
    Session session;
    std::vector<unsigned> stored;
    if (keeps_session()) {
        for (const auto& window : windows_) {
            if (!window->hwnd() || window->pages().empty()) { continue; }
            WINDOWPLACEMENT place{};
            place.length = sizeof(place);
            GetWindowPlacement(window->hwnd(), &place);
            const auto& r = place.rcNormalPosition;
            SavedWindow saved{r.left, r.top, r.right - r.left, r.bottom - r.top, IsZoomed(window->hwnd()) || (place.flags & WPF_RESTORETOMAXIMIZED), 0, {}};
            for (const auto& page : window->pages()) {
                const bool unsaved = page->modified();
                if (!unsaved && page->path.empty()) { continue; }
                if (page.get() == &window->page()) { saved.active = saved.tabs.size(); }
                const auto selection = page->field->selection();
                saved.tabs.push_back({page->id, page->path, page->encoding, page->ending, selection.start, selection.end, unsaved,
                    page->written.time_since_epoch().count()});
                if (!unsaved) { continue; }
                stored.push_back(page->id);
                if (page->stale) { store_->write(text_name(page->id), encode(page->field->text(), Encoding::utf16_le, LineEnding::cr)); }
                page->stale = false;
            }
            if (!saved.tabs.empty()) { session.windows.push_back(std::move(saved)); }
        }
    }
    // The texts are queued first, so an interrupted run never names one that was not written.
    if (session != session_ || stored != stored_) { store_->write(sessionName, write_session(session)); }
    for (const auto id : stored_) { if (std::ranges::find(stored, id) == stored.end()) { store_->remove(text_name(id)); } }
    session_ = std::move(session);
    stored_ = std::move(stored);
}

bool Workspace::may_close(Editor& window) {
    const auto open = std::ranges::count_if(windows_, [](const auto& w) { return w->hwnd() != nullptr; });
    if (keeps_session() && open == 1) {
        save_session();
        finished_ = true;
        return true;
    }
    return window.may_close();
}

void Workspace::exit() {
    if (keeps_session()) { save_session(); }
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        if (!keeps_session() && windows_[i]->hwnd() && !windows_[i]->may_close()) { return; }
    }
    finished_ = true;
    // Destroying a window can run code that changes the list.
    std::vector<HWND> handles;
    for (const auto& window : windows_) { handles.push_back(window->hwnd()); }
    for (const auto handle : handles) { if (handle) { DestroyWindow(handle); } }
}

void Workspace::apply() {
    if (!settings.keepRecent) { recent_.clear(); }
    for (const auto& window : windows_) { if (window->hwnd()) { window->apply_settings(); } }
    save_settings();
    save_session();   // Turning the session off also removes it.
}

void Workspace::save_settings() {
    if (store_) { store_->write(settingsName, write_settings(settings, recent_)); }
}

Spelling& Workspace::spelling() {
    if (!spelling_) { spelling_ = std::make_unique<Spelling>(app_); }
    return *spelling_;
}

void Workspace::print(Editor& window) {
    auto& page = window.page();
    PrintJob job{page.name(), page.field->text(), {settings.font, settings.fontSize, settings.bold, settings.italic}, settings.page};
    auto finished = lifetime_.guard([this](const std::wstring& error) {
        const auto* top = windows_.empty() ? nullptr : windows_.front().get();
        dialogs.report(top ? top->hwnd() : nullptr, L"The document could not be printed. " + error);
    });
    auto thread = dialogs.print(window.hwnd(), std::move(job), [this, finished](std::wstring error) mutable {
        if (!error.empty()) { app_.post([finished = std::move(finished), error = std::move(error)]() mutable { finished(error); }); }
    });
    if (thread.joinable()) { printing_.push_back(std::move(thread)); }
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
    touch();
    app_.post(lifetime_.guard([this, gone = &window] {
        const auto found = std::ranges::find(windows_, gone, [](const auto& w) { return w.get(); });
        if (found == windows_.end()) { return; }
        auto held = std::move(*found);
        windows_.erase(found);
        app_.retire(std::move(held));
    }));
}
}
