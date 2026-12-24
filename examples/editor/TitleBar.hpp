#pragma once

#include "Theme.hpp"
#include <composia/ElementAccessibility.hpp>
#include <vector>

namespace editor {
class TitleBar;

// One document's tab. The strip keeps the active one in the Tab order, where the arrows
// move between tabs. A press leaves the keyboard in the document.
class Tab final : public ui::Control {
public:
    explicit Tab(const Theme&);
    void set_title(std::wstring);
    void set_modified(bool);
    [[nodiscard]] const std::wstring& title() const noexcept { return title_; }
    [[nodiscard]] bool modified() const noexcept { return modified_; }
    [[nodiscard]] bool active() const noexcept { return active_; }
    [[nodiscard]] const Theme& theme() const noexcept { return theme_; }

private:
    friend class TitleBar;
    void describe();
    void set_active(bool);
    void paint(composia::ScopedSurfaceDraw&) override;
    bool on_pointer(const composia::PointerEvent&) override;
    bool on_key(const composia::KeyEvent&) override;
    bool on_context_menu(const composia::ContextMenuEvent&) override;
    void on_capture_lost() noexcept override;
    void on_layout_updated() override;
    composia::layout::Point in_window(composia::layout::Point local) const noexcept;

    const Theme& theme_;
    TitleBar* bar_{};
    std::shared_ptr<ui::Button> close_;
    std::wstring title_;
    Label label_;
    composia::layout::Point press_{};
    bool modified_{}, active_{}, pressed_{}, dragging_{};
};

// The window's own title bar: tabs, a drag area and the caption buttons. Windows moves,
// snaps and maximizes the window from the parts frame_hit gives back to it.
class TitleBar final : public composia::Element {
public:
    struct Actions {
        std::function<void()> add;
        std::function<void(Tab&)> select, close;
        std::function<void(std::size_t from, std::size_t to)> moved;
        std::function<void(Tab&, composia::layout::Point)> dropped;   // Outside the bar, in viewport DIPs.
        std::function<void(Tab&, composia::layout::Rect anchor, bool keyboard)> menu;
    };
    static constexpr float height = 40;

    TitleBar(const Theme&, Actions);
    void insert(std::size_t index, std::shared_ptr<Tab>);
    void remove(Tab&);
    void activate(Tab&);
    [[nodiscard]] std::span<const std::shared_ptr<Tab>> tabs() const noexcept { return tabs_; }
    // The place in the strip for a tab dropped at a viewport position.
    [[nodiscard]] std::size_t index_at(float x) const noexcept;
    void arrange(float width, bool maximized);
    [[nodiscard]] LRESULT frame_hit(const composia::Element* hit) const noexcept;

private:
    friend class Tab;
    void layout_tabs();
    void reveal(std::size_t index);
    void step(int by);
    void drag(Tab&, composia::layout::Point pointer);
    void finish(Tab&, composia::layout::Point pointer, bool cancelled);
    void restore_order();
    [[nodiscard]] std::size_t index_of(const Tab&) const noexcept;
    bool on_pointer(const composia::PointerEvent&) override;
    void paint(composia::ScopedSurfaceDraw&) override;

    const Theme& theme_;
    Actions actions_;
    std::vector<std::shared_ptr<Tab>> tabs_;
    std::shared_ptr<composia::Element> view_, row_;
    std::shared_ptr<ui::Button> add_, left_, right_, minimize_, maximize_, close_;
    float barWidth_{}, tabWidth_{240};
    std::size_t dragFrom_{};
};
}
