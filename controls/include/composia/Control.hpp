#pragma once
#include <composia/Appearance.hpp>
#include <composia/Command.hpp>
#include <composia/Element.hpp>
#include <cstdint>

namespace composia {
class TextBox;
}

namespace composia::controls {

// focusVisible: focused while the window shows keyboard focus (Window::focus_visible), when a
// renderer draws its focus ring.
// selected is a control's toggle state or a selection; checked is only the toggle state, for a
// list row that is both, such as a checked menu item that is highlighted.
struct State { bool hovered{}, pressed{}, focused{}, disabled{}, selected{}, focusVisible{}, checked{}; };
// The colors and metrics a renderer draws with. Colors are 0xRRGGBB.
struct StyleTokens {
    std::uint32_t foreground{0x202020}, background{0xffffff}, accent{0x0067c0};
    float padding{6}, radius{4};
    std::uint32_t accentForeground{0xffffff};         // Text and glyphs on the accent.
    std::uint32_t hover{0xf0f0f0}, pressed{0xe4e4e4}; // Backgrounds under the pointer and while pressed.
    std::uint32_t border{0x8a8a8a}, focus{0x000000};  // Outlines, and the keyboard focus ring.
    std::uint32_t disabled{0x9e9e9e};                 // Text and glyphs of a disabled control.
    float fontSize{14};                               // DIPs.
    bool operator==(const StyleTokens&) const = default;

    // A starting point for an application that follows the system appearance: light or dark
    // neutrals around its accent, or under high contrast the theme's own colors, with the font
    // size scaled by the text size setting. Controls use it only when the application passes it.
    [[nodiscard]] static StyleTokens from(const Appearance&);
};

// Gives the controls inside it that have no tokens of their own the same tokens, such as an
// application's theme. A scope without tokens passes on what it inherits.
class StyleScope : public Element {
public:
    explicit StyleScope(std::optional<StyleTokens> tokens = std::nullopt, ElementLayout layout = {});
    void set_tokens(std::optional<StyleTokens>);
    [[nodiscard]] const std::optional<StyleTokens>& tokens() const noexcept { return tokens_; }
private:
    std::optional<StyleTokens> tokens_;
};

using TextBox = composia::TextBox;
[[nodiscard]] State state_of(const TextBox&);

// A control draws only through its renderer, which receives its tokens: its own, else those of
// the nearest ancestor control or StyleScope that has some, else StyleTokens{}.
class Control : public Element {
public:
    using Renderer = std::function<void(ScopedSurfaceDraw&, const Control&, State, const StyleTokens&)>;
    void set_renderer(Renderer);
    // nullopt inherits tokens again.
    void set_tokens(std::optional<StyleTokens>);
    [[nodiscard]] StyleTokens tokens() const;
    [[nodiscard]] const std::optional<StyleTokens>& own_tokens() const noexcept { return tokens_; }
    [[nodiscard]] virtual State state() const;
    [[nodiscard]] std::wstring_view name() const noexcept;
    // Update the renderer label and UI Automation name together.
    virtual void set_name(std::wstring);
    // Optional intrinsic size in DIPs for the current name, including any padding.
    // Capture the font by value and replace this function when the font changes.
    // Runs during measurement on the UI thread. Leave the control and tree unchanged.
    using LabelMeasure = std::function<layout::Size(std::wstring_view)>;
    void set_label_measure(LabelMeasure);
    // A context menu request on the control or inside it. While a callback is connected, the
    // control handles the request, so it goes no further up.
    Connection on_context_requested(std::function<void(const ContextMenuEvent&)> f) { return contextMenu_.connect(std::move(f)); }
protected:
    Control(std::wstring name, long role, ElementLayout = {});
    layout::Size measure_content(layout::Size) const override;
    bool on_context_menu(const ContextMenuEvent&) override;
    void paint(ScopedSurfaceDraw&) override;
    void on_hover_changed(bool) override { invalidate(); }
    void on_capture_lost() noexcept override;
    void on_focus_changed(bool) override;
    void set_pressed(bool);
    [[nodiscard]] bool has_renderer() const noexcept { return static_cast<bool>(renderer_); }
private:
    bool pressed_{};
    Renderer renderer_;
    std::unique_ptr<LabelMeasure> measure_;
    std::optional<StyleTokens> tokens_;
    Signal<const ContextMenuEvent&> contextMenu_;
};

class Pressable : public Control {
protected:
    using Control::Control;
    virtual void activate() = 0;
    bool on_pointer(const PointerEvent&) override;
    bool on_key(const KeyEvent&) override;
    void on_capture_lost() noexcept override;
    void on_hover_changed(bool) override;
private:
    bool pointerArmed_{};
};

class Button final : public Pressable {
public:
    Button(std::wstring name, std::shared_ptr<Command>);
    Button(std::wstring name, std::function<void()>);
private:
    void activate() override;
    std::shared_ptr<Command> command_;
    Connection availability_;
};

class Toggle final : public Pressable {
public:
    explicit Toggle(std::wstring name, bool checked = false);
    ~Toggle() override;
    // Enable horizontal dragging with the distance in DIPs between the off
    // and on positions. Zero (the default) restores ordinary click behaviour.
    void set_drag_travel(float dips);
    // The thumb's provisional position from 0 (off) to 1 (on), only during
    // a drag. The checked value changes on release, never on a move.
    [[nodiscard]] std::optional<float> drag_position() const noexcept;
    [[nodiscard]] bool checked() const noexcept;
    void set_checked(bool);
    Connection on_change(std::function<void(bool)> f) { return changed_.connect(std::move(f)); }
private:
    void activate() override;
    bool on_pointer(const PointerEvent&) override;
    bool on_key(const KeyEvent&) override;
    void on_hover_changed(bool) override;
    void on_capture_lost() noexcept override;
    struct Drag;
    std::unique_ptr<Drag> drag_;
    Signal<bool> changed_;
};

// One Tab stop and one selection among a fixed set of radio buttons. Set a renderer,
// size or enabled state on each option. Arrows wrap and pass disabled options.
class RadioGroup final : public Control {
public:
    RadioGroup(std::wstring name, std::vector<std::wstring> labels, std::size_t selected = 0,
               layout::Axis = layout::Axis::vertical);
    [[nodiscard]] Control& option(std::size_t) const;
    [[nodiscard]] std::size_t selected() const;
    // False for a disabled option or group. A collapsed group accepts a choice, so a hidden page
    // can be filled in. Choosing the same option again raises nothing.
    bool select(std::size_t);
    Connection on_selection(std::function<void(std::size_t)> f) { return changed_.connect(std::move(f)); }
private:
    class Radio;
    bool on_key(const KeyEvent&) override;
    std::size_t disabled_{};
    Signal<std::size_t> changed_;
};

class Slider final : public Control {
public:
    Slider(std::wstring name, double minimum, double maximum, double value,
           double smallChange = 1, double largeChange = 10, layout::Axis = layout::Axis::horizontal);
    [[nodiscard]] double value() const noexcept;
    void set_value(double);
    [[nodiscard]] layout::Axis axis() const noexcept { return axis_; }
    // Inset in DIPs at each end of the track (e.g. a thumb radius drawn by a custom renderer)
    // so pressing on the thumb at an endpoint maps to minimum/maximum without shifting value.
    void set_track_inset(float inset);
    [[nodiscard]] float track_inset() const noexcept { return trackInset_; }
    // Every change, those of set_value and each step of a drag included. state().pressed tells a
    // step of a drag, also the last one, where the button goes up.
    Connection on_change(std::function<void(double)> f) { return changed_.connect(std::move(f)); }
    // The user has settled on the value: a drag that changed it ended, or a key or UI Automation
    // changed it otherwise. For what is too much for each step of a drag, such as saving. It runs
    // after on_change; set_value does not raise it. A drag that loses the capture ends too, as its
    // value stays. The next update reports that, if the slider is still shown and still has that
    // value. A drag ended by closing the window is not reported.
    Connection on_commit(std::function<void(double)> f) { return committed_.connect(std::move(f)); }
private:
    bool on_pointer(const PointerEvent&) override;
    void on_capture_lost() noexcept override;
    void on_layout_updated() override;
    void on_detaching() noexcept override { lost_.reset(); }
    void edit(double);
    layout::Axis axis_;
    float trackInset_{};
    bool moved_{};   // The drag has changed the value.
    // One that ended without a release, to be reported by the first layout update after it.
    struct Lost { double value; std::uint64_t updates; };
    std::optional<Lost> lost_;
    Signal<double> changed_, committed_;
};

// A divider that moves along the given axis. Its value is the size of the pane before it.
class Splitter final : public Control {
public:
    Splitter(std::wstring name, double minimum, double maximum, double value,
             layout::Axis = layout::Axis::horizontal, double step = 16);
    [[nodiscard]] double value() const noexcept;
    [[nodiscard]] layout::Axis axis() const noexcept { return axis_; }
    // Reflect the space available and the size the pane took, without raising on_resize.
    void set_range(double minimum, double maximum, double value);
    // The size in DIPs and whether to keep it. A drag reports changes, then its final
    // size on release. Losing capture cancels the final notification.
    Connection on_resize(std::function<void(double, bool)> f) { return resized_.connect(std::move(f)); }
private:
    bool on_pointer(const PointerEvent&) override;
    bool on_key(const KeyEvent&) override;
    void resize(double);
    layout::Axis axis_;
    double offset_{}, last_{};
    bool moved_{};
    Signal<double, bool> resized_;
};

// Scrolls its content on one axis. While the content overflows, a scrollbar lies over its far
// edge: it widens under the pointer, its thumb can be dragged, and a press on its track pages
// towards the press. A scrollbar renderer draws it; without one it is a thin bar in the
// foreground color.
class ScrollView : public Control {
public:
    // The scrollbar as its renderer draws it, in the view's local DIPs: the track and the thumb
    // at the current thickness, wider while hovered or dragged.
    struct Scrollbar {
        layout::Rect track{}, thumb{};
        bool hovered{}, dragging{};
    };
    using ScrollbarRenderer = std::function<void(ScopedSurfaceDraw&, const ScrollView&, const Scrollbar&, const StyleTokens&)>;

    // Where the view is scrolled to, how far it can scroll, and how long its viewport is, in DIPs.
    struct ScrollPosition {
        double offset{}, limit{};
        float viewport{};
        bool operator==(const ScrollPosition&) const = default;
    };

    explicit ScrollView(std::wstring name, layout::Axis = layout::Axis::vertical, float viewportLength = 160);
    void set_content(std::shared_ptr<Element>);
    // After layout settles a new offset, limit or viewport length: from the wheel, the keys, the
    // scrollbar, UI Automation, set_scroll_offset, or content or a view that changed size. A
    // handler may scroll again, which raises it once more.
    Connection on_scroll(std::function<void(const ScrollPosition&)> f) { return scrolled_.connect(std::move(f)); }
    // An empty renderer restores the thin bar.
    void set_scrollbar_renderer(ScrollbarRenderer);
    // Draws on the canvas in viewport DIPs after the children and any scrollbar,
    // even when the content fits. A hosted visual such as List::set_overlay stays
    // above the canvas. An empty renderer clears the viewport overlay.
    void set_overlay_renderer(Renderer);
    // Hides or shows the scrollbar; scrolling by wheel, keyboard and automation is unaffected.
    void set_scrollbar(bool visible);
    [[nodiscard]] bool scrollbar() const noexcept { return scrollbar_; }
    // Breadth claimed by the scrollbar for pointer input while it is present.
    [[nodiscard]] float scrollbar_gutter() const;
protected:
    bool on_key(const KeyEvent&) override;
    bool on_pointer(const PointerEvent&) override;
    void on_hover_changed(bool) override;
    void on_layout_updated() override;
    void on_capture_lost() noexcept override;
    void paint_over(ScopedSurfaceDraw&) override;
    [[nodiscard]] bool claims_pointer(layout::Point) const override;
private:
    struct Thumb { float start, length, track; };
    [[nodiscard]] std::optional<Thumb> thumb() const;
    [[nodiscard]] layout::Rect scrollbar_rect() const noexcept;
    void invalidate_scrollbar();
    void set_bar_hovered(bool);
    void paint_scrollbar(ScopedSurfaceDraw&);
    ScrollbarRenderer scrollbarRenderer_;
    std::unique_ptr<Renderer> overlayRenderer_;
    layout::Axis axis_;
    bool scrollbar_{true}, barHovered_{}, dragging_{};
    float grab_{};
    ScrollPosition last_{};
    Signal<const ScrollPosition&> scrolled_;
};

} // namespace composia::controls
