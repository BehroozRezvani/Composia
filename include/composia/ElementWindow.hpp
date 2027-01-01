#pragma once

#include <composia/CompositionWindowTarget.hpp>
#include <composia/Element.hpp>
#include <composia/Timer.hpp>
#include <composia/Window.hpp>

namespace composia {

// A window or child pane that hosts one retained tree on one Composition drawing surface.
// Composition-backed windows use shared hosting when top-level or when the parent has a shared target.
// It shows element tooltips in a native tooltip window: below the pointer once it rests on an
// element for the system's hover time, and below the element when keyboard focus reaches it.
// A press, a key, the wheel, or the pointer leaving the element hides it; it shows again only
// after the pointer or focus moves to another element.
class ElementWindow : public Window {
public:
    ElementWindow(Application&, std::wstring_view title, int widthDip, int heightDip,
        std::shared_ptr<Element> root, HWND parent = nullptr);
    // Use Content::native to keep the HWND backing bitmap for a Win32 menu bar.
    // The retained tree still draws into its own standalone Composition target.
    ElementWindow(Application&, std::wstring_view title, int widthDip, int heightDip,
        Content, std::shared_ptr<Element> root, HWND parent = nullptr);
    // With the window's style, extended style and owner (Window::Options). The content is
    // composition, whatever the options say; use the Content overload for native content.
    ElementWindow(Application&, std::wstring_view title, int widthDip, int heightDip,
        std::shared_ptr<Element> root, const Options&, HWND parent = nullptr);
    ~ElementWindow() override;
    // For Frame::extended. Designate a dedicated element at the top of the tree as the
    // title bar. This sets its overlay layout, padding and minimum height for the current
    // frame and installs the frame hit test. Empty space drags the window. Children take
    // input as usual: set_hit_testable(false) on decorative elements and layout containers.
    // The tree owns the bar. Pass {} to clear the designation and the hit test. Clearing
    // or replacing the bar leaves its last layout, preferred size and no-shrink setting.
    void set_title_bar(const std::shared_ptr<Element>& bar);
    // Gives keyboard focus to this window and reveals the requested retained tab stop. For a
    // HostedWindow element, the focus goes to its window. Called during a layout callback, it
    // queues the move until layout settles and returns true if queued.
    bool focus_element(Element&);
    // Present pending tree damage and the placement of hosted visuals in the same dispatcher
    // update. Requests coalesce; useful when one animation moves painted and hosted content.
    void request_frame();
    // Before a partial paint, after layout, include pixels that depend on the damage.
    // The callback receives and returns viewport DIPs. The original damage is always
    // included. Return the complete expansion, including dependencies of other effects
    // reached by the update. The result is not expanded again. Observe layout only,
    // as in a painter. Pass {} to remove the callback.
    using DamageExpander = std::function<layout::Rect(layout::Rect)>;
    void set_damage_expander(DamageExpander);
    [[nodiscard]] ElementTree& elements() noexcept { return tree_; }
    // An element's viewport_bounds in screen pixels, as PopupWindow::show_below takes them, with each
    // edge rounded on its own. As of the last layout: after a change, call update_layout first.
    // Empty for an element that is not in this window's tree.
    [[nodiscard]] RECT screen_bounds(const Element&, bool clipped = false) const;
    // A picture of an area of the tree (viewport DIPs) as it draws now: a sprite with a surface of
    // its own, painted once. The surface brush uses CompositionStretch::Fill and the sprite's size
    // is its whole-pixel surface size divided by the window scale, so surface pixels map 1:1 to
    // screen pixels when placed on a whole-pixel offset (at fractional areas this can exceed area
    // by less than one device pixel; reuse sprite.Size() if sharing the brush, and clip to area if
    // an exact DIP bound is needed). It holds the tree's own drawing, not hosted windows or
    // visuals, and does not follow later changes. Place it in a HostedVisual and animate it in the
    // compositor while the tree changes underneath, as in a transition, then drop it. A graphics
    // device loss can empty it.
    [[nodiscard]] composition::SpriteVisual snapshot(layout::Rect area);
    [[nodiscard]] CompositionWindowTarget& composition_target() noexcept { return target_; }
    // Draws element tooltips in Windows' dark style, as set_dark_title_bar does the title bar. It
    // applies now and to a tooltip window made later (one is made when first needed).
    void set_dark_tooltips(bool dark);
    // The native tooltip window, once a tooltip has shown; null before.
    [[nodiscard]] HWND tooltip_hwnd() const noexcept { return tooltip_.get(); }

protected:
    // False keeps the window out of the keyboard focus, as a popup that leaves it with its owner
    // does: presses neither focus the window nor an element in it, and focus_element refuses.
    // Keys reach the tree only through the owner, which forwards them.
    [[nodiscard]] virtual bool takes_focus() const noexcept { return true; }
    void on_resize() override;
    void on_paint() override;
    // Lay out and draw at a proposed client size in pixels before Windows applies it.
    // The caller controls when to commit the prepared frame.
    void paint_at_size(SIZE pixels);
    void on_focus(bool) override;
    void on_enabled(bool) override;
    void on_focus_visible(bool) override;
    void on_hover(bool) override;
    void on_capture_lost() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;

private:
    ElementWindow(Application&, std::wstring_view title, int widthDip, int heightDip,
        std::shared_ptr<Element> root, Options, Content, HWND parent);
    friend class Element;
    friend class ElementTree;
    friend class TextBox;
    friend struct ElementAutomation;
    friend class HostedWindow;
    // The tab stop outside this window that Tab or Shift+Tab reaches from it, skipping windows
    // its tree hosts; null when there is none.
    [[nodiscard]] HWND outside_tab_stop(bool backwards) const;
    void hand_focus_to_hosted_window();
    void lose_hosted_focus(HostedWindow&) noexcept;   // It has the keyboard, and hands it back.
    void save_focus();   // Remember the focused element for the return, and clear the focus.
    void sync_ime() noexcept;
    // Starts the tooltip delay for an element, or hides the tooltip when it changes.
    void follow_tooltip(Element* source, bool keyboard);
    void show_tooltip();
    void hide_tooltip() noexcept;
    void refresh_tooltip();
    void layout_title_bar();
    void release_graphics_resources() noexcept final;
    std::weak_ptr<Element> titleBar_;
    winrt::com_ptr<struct ElementAutomation> automation_;
    bool automationClosed_{};
    ElementTree tree_;
    CompositionWindowTarget target_;
    std::shared_ptr<DamageExpander> expandDamage_;
    bool pointerFocus_{}, frameRequested_{};
    std::weak_ptr<Element> previousFocus_;
    std::optional<unsigned> left_;   // The showing in which it last lost the focus.
    bool focusSaved_{};   // By disabling the window, ahead of losing the focus.
    bool handedBack_{};   // The next focus comes from a hosted window that cannot keep it, not by Tab.
    wil::unique_hwnd tooltip_;
    Timer tipDelay_{application(), [this] { show_tooltip(); }};
    std::weak_ptr<Element> tipSource_;
    std::wstring tipText_;
    struct TipPlacement { RECT work{}; POINT at{}; LONG aboveY{}; };
    std::optional<TipPlacement> tipPlacement_;
    layout::Point lastPointer_{};
    bool tipShown_{}, tipKeyboard_{}, darkTooltips_{}, imeEnabled_{true};
    wchar_t pendingSurrogate_{};
    std::uint64_t surrogateFocus_{};
    Connection destroying_;
};

}
