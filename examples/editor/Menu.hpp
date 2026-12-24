#pragma once

#include "Theme.hpp"
#include <composia/ElementWindow.hpp>
#include <composia/List.hpp>
#include <composia/PopupWindow.hpp>
#include <composia/Timer.hpp>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {

struct MenuEntry {
    std::wstring label;                 // With & before the access key. Empty for a separator.
    unsigned id{};
    std::wstring keys{};                // The shortcut, drawn at the right.
    bool enabled{true};
    std::optional<bool> checked{};
    std::vector<MenuEntry> children{};  // A submenu.
};

// A menu of commands with submenus: a Composia list in a popup window, which brings the
// keyboard, dismissal and UI Automation. Reuse one for every showing.
class Menu {
public:
    explicit Menu(const Theme& theme, Menu* parent = nullptr) : theme_(theme), parent_(parent) {}
    ~Menu();
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    // Below a rectangle in the owner's viewport DIPs. The keyboard starts on the first command.
    void show(composia::ElementWindow& owner, composia::layout::Rect anchor, std::wstring name, std::vector<MenuEntry>, bool keyboard);
    void close();
    [[nodiscard]] bool is_open() const noexcept { return window_ && window_->is_open(); }
    [[nodiscard]] const std::vector<MenuEntry>& entries() const noexcept { return entries_; }
    [[nodiscard]] Menu* submenu() const noexcept { return child_ && child_->is_open() ? child_.get() : nullptr; }
    // Runs a command as Enter does, or opens its submenu.
    void choose(std::size_t row);

    std::function<void(unsigned id)> chosen;        // After the whole menu has closed.
    std::function<void(bool forward)> sideways;     // Left or Right with no submenu to open or leave.
    std::function<void(composia::PopupWindow::CloseReason)> closed;

private:
    void open_child(std::size_t row, bool keyboard);
    bool key(const composia::KeyEvent&);
    void hover(std::size_t row, bool inside);
    Menu& root() noexcept { return parent_ ? parent_->root() : *this; }

    const Theme& theme_;
    Menu* parent_;
    std::vector<MenuEntry> entries_;
    std::shared_ptr<ui::StyleScope> scope_;
    std::shared_ptr<ui::List> list_;
    std::unique_ptr<composia::PopupWindow> window_;
    std::unique_ptr<Menu> child_;
    std::optional<composia::Timer> delay_;
    std::optional<std::size_t> hovered_, opened_;
    composia::Connection activation_, keys_, closing_;
};

[[nodiscard]] std::wstring without_access_key(std::wstring_view label);
[[nodiscard]] wchar_t access_key(std::wstring_view label) noexcept;   // Upper case, or 0.
}
