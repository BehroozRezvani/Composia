#pragma once

#include "Dialogs.hpp"
#include "Find.hpp"
#include <composia/Application.hpp>
#include <composia/Lifetime.hpp>
#include <memory>
#include <span>
#include <vector>

namespace editor {
class Editor;
struct Page;

struct Settings {
    ThemeChoice theme{};
    std::wstring font{L"Consolas"};
    int fontSize{11};                 // Points.
    bool bold{}, italic{};
    bool wordWrap{true}, statusBar{true};
    FindOptions find;
};

// What outlives a single window: the settings, the recent files and the windows themselves.
class Workspace {
public:
    explicit Workspace(composia::Application&, Dialogs = Dialogs::system());
    ~Workspace();
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    [[nodiscard]] composia::Application& application() const noexcept { return app_; }
    [[nodiscard]] std::span<const std::unique_ptr<Editor>> windows() const noexcept { return windows_; }
    // A window with one empty tab, or without tabs for a caller that brings its own.
    Editor& add_window(bool empty = false);
    // Shows the file in the window that already has it open, or opens it in this one.
    void open(Editor&, const std::filesystem::path&, std::optional<Encoding> = {});
    // A tab dropped outside its strip joins the window under it or gets one of its own.
    void drop(Editor& from, Page&, POINT screen);
    // Asks about unsaved work in every window first. Nothing closes after a Cancel.
    void exit();
    // Reapplies the settings to every window after a change.
    void apply();

    void remember(const std::filesystem::path&);
    void forget_recent() { recent_.clear(); }
    [[nodiscard]] const std::vector<std::filesystem::path>& recent() const noexcept { return recent_; }

    Settings settings;
    Dialogs dialogs;
    struct ClosedTab {
        std::filesystem::path path;
        Document document;
        bool modified{};
    };
    std::vector<ClosedTab> closed;    // The last few, for Reopen closed tab.

private:
    friend class Editor;
    void window_destroyed(Editor&);
    composia::Application& app_;
    std::vector<std::unique_ptr<Editor>> windows_;
    std::vector<std::filesystem::path> recent_;
    composia::Lifetime lifetime_;
};

[[nodiscard]] bool same_file(const std::filesystem::path&, const std::filesystem::path&) noexcept;
}
