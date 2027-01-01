#pragma once

#include <composia/Input.hpp>
#include <composia/Layout.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace composia {

class Element;
class ElementTree;
class ElementWindow;
class HostedWindow;
class ScopedSurfaceDraw;
struct ElementAccessibility;
enum class SelectionAction { select, add, remove };

struct ElementLayout {
    enum class Kind { overlay, stack, flex, grid, scroll, canvas };
    Kind kind{Kind::overlay};
    layout::Axis axis{layout::Axis::vertical}; // Stack, flex and scroll direction.
    float gap{};                              // Both axes for a grid.
    std::size_t columns{1};                   // Equal width, row-major grid.
    std::optional<float> viewportLength{};    // Intrinsic length of a scroll viewport.
    layout::Insets padding{};                 // Space between the element's edges and its children.
    layout::Align crossAlign{layout::Align::stretch}; // Stack and flex: children across the axis.
    layout::Align mainAlign{layout::Align::start};    // Stack and flex: the children along the axis, with room left.
    bool operator==(const ElementLayout&) const = default;
};

// A UI-thread element. A parent owns its children. Siblings lay out and take focus in
// insertion order, and paint in stable z order. All drawing and input clip to each ancestor.
class Element {
public:
    explicit Element(ElementLayout = {});
    virtual ~Element();
    Element(const Element&) = delete;
    Element& operator=(const Element&) = delete;

    void add(std::shared_ptr<Element>);
    void insert(std::size_t index, std::shared_ptr<Element>);
    void remove(Element&);
    [[nodiscard]] std::span<const std::shared_ptr<Element>> children() const noexcept { return children_; }
    [[nodiscard]] Element* parent() const noexcept { return parent_; }

    void set_layout(ElementLayout);
    void set_preferred_size(layout::Size);     // Intrinsic size, before constraints and children.
    void set_flex_grow(float weight);
    // False reserves the intrinsic length before siblings share a deficit in a flex row or column.
    void set_flex_shrink(bool);
    // Where the element sits across its stack or flex parent's axis, instead of the parent's
    // crossAlign; nullopt (the default) follows the parent.
    void set_align(std::optional<layout::Align>);
    [[nodiscard]] std::optional<layout::Align> align() const noexcept { return align_; }
    void set_offset(layout::Point);            // Translation after layout, in parent DIPs.
    // Optional local clip, shared by painting, pointer hit testing and hosted descendants.
    // Layout keeps the full size, including the part outside the clip.
    void set_clip(std::optional<layout::Rect>);
    // Keep this subtree attached but omit it from layout, painting, input and automation
    // navigation. Collapsing releases focus and capture. The flag is local to this element.
    void set_collapsed(bool);
    [[nodiscard]] bool collapsed() const noexcept { return collapsed_; }
    void set_z_index(int);
    void set_focusable(bool);
    [[nodiscard]] bool focusable() const noexcept { return focusable_; }
    // False keeps a focusable element out of the focus a left press gives, as a splitter or a
    // toolbar button that should not take the keyboard from a list: the press leaves the focus
    // where it was. The keyboard still reaches the element.
    void set_focus_on_press(bool value) noexcept { focusOnPress_ = value; }
    // False lets the pointer through this element to what lies under it, as a container that only
    // arranges content above other elements should. Its children still take the pointer where they
    // are, and their input bubbles through it. claims_pointer still wins. Hover, the cursor, tooltips,
    // context menus and UI Automation's hit test follow. The flag is local to this element. A
    // HostedVisual in a container lets the pointer through whatever its flag. Do not let the flag
    // follow the element's own hover, which it ends.
    void set_hit_testable(bool);
    [[nodiscard]] bool hit_testable() const noexcept { return hitTestable_; }
    void set_enabled(bool);
    [[nodiscard]] bool enabled() const noexcept; // False under a disabled or collapsed ancestor, or when collapsed.
    [[nodiscard]] bool interactive() const noexcept; // Also checks the host HWND.
    void set_accessibility(ElementAccessibility);
    void clear_accessibility();
    void set_accessible_value(double);         // Update RangeValue and notify clients.
    void set_accessible_value(std::wstring);   // Update Value and notify clients.
    // Text an ElementWindow shows in a tooltip after the pointer rests on the element, or on a
    // descendant without a tooltip of its own, and after keyboard focus reaches it. It is also
    // the element's UI Automation help text when the accessibility description has none.
    // Empty for no tooltip.
    void set_tooltip(std::wstring);
    // The pointer's shape over the element, or nullopt (the default) to take its parent's. The
    // window shows the shape of the element under the pointer, or of the one that captured it.
    void set_cursor(std::optional<Cursor> cursor) noexcept { cursor_ = cursor; }
    [[nodiscard]] std::optional<Cursor> cursor() const noexcept { return cursor_; }
    [[nodiscard]] const std::wstring& tooltip() const noexcept { return tooltip_; }
    [[nodiscard]] const ElementAccessibility* accessibility() const noexcept { return accessibility_.get(); }
    // The item's one-based position and the size of its set, or {0, 0} for none. A virtualized
    // tree can count siblings on the first request without reading them during layout.
    [[nodiscard]] std::pair<int, int> position_in_set() const;
    // False if the item cannot change that way, or it or an ancestor is disabled. Code can
    // choose in a collapsed subtree, which the user cannot reach.
    bool select_item(SelectionAction);
    // Notify UI Automation after a model-backed container has updated its selection.
    void notify_selection_changed();
    // Scroll containers have at most one child. Scroll distance is clamped during layout.
    void set_scroll_offset(double);
    [[nodiscard]] double scroll_offset() const noexcept { return scrollOffset_; }
    [[nodiscard]] double scroll_limit() const noexcept { return scrollLimit_; }
    // Scrolls ancestor scroll containers minimally so this element is visible in the viewport.
    // Updates scroll offsets against the last arranged bounds (call update_layout before reading
    // updated viewport_bounds; inside on_layout_updated it uses the current pass's arrangement
    // without reentering layout). Returns false if detached, collapsed, clipped out of view,
    // detaching, or hosted in a closed window.
    bool scroll_into_view();
    [[nodiscard]] bool focused() const noexcept;
    // True when this element or any descendant holds focus in its tree.
    [[nodiscard]] bool contains_focus() const noexcept;
    // Focused, and the window shows keyboard focus (Window::focus_visible): draw a focus ring.
    [[nodiscard]] bool focus_visible() const noexcept;
    bool request_focus();
    [[nodiscard]] bool hovered() const noexcept;
    [[nodiscard]] layout::Rect bounds() const noexcept { return bounds_; } // In parent DIPs.
    [[nodiscard]] layout::Size desired_size() const noexcept { return desired_; }
    // Bounds in viewport DIPs, optionally intersected with all ancestor clips.
    [[nodiscard]] layout::Rect viewport_bounds(bool clipped = false) const noexcept;

    void invalidate();
    void invalidate(layout::Rect local);
    void invalidate_measure();

protected:
    // Validate ownership before removing a child that has focus or capture.
    void validate_child(const Element* child) const;
    struct SelectionUpdate { std::shared_ptr<Element> item; bool selected; };
    // Project a model change onto the affected selection items before notifying automation.
    // Omit the individual action for a batch and call notify_selection_changed afterwards.
    void apply_selection(std::span<const SelectionUpdate>, std::optional<SelectionAction> action);
    // A composite can keep one Tab stop and route automation focus to its current item.
    // The container notifies after changing the item. Its children can forward focus requests.
    void notify_current_changed();
    virtual bool automation_focusable() const noexcept { return focusable(); }
    virtual bool request_automation_focus() { return request_focus(); }
    // Advances whenever the tree's focused element changes; 0 when detached.
    [[nodiscard]] std::uint64_t focus_revision() const noexcept;
    // True while dispatching a pointer move whose viewport position changed from the prior pointer event.
    [[nodiscard]] bool pointer_moved() const noexcept;
    // True while dispatching a pointer event whose hover state was superseded by a nested
    // pointer dispatch or leave (such as a captured release interrupted by a nested move).
    [[nodiscard]] bool pointer_superseded() const noexcept;
    [[nodiscard]] ElementWindow* host_window() const noexcept;
    void update_host_layout();
    // Additional enabled gate for controls bound to a command.
    void set_available(bool);
    // As enabled(), but passes over collapsed elements: whether code may change what the user
    // could if it showed. Check enabled() before acting for the user.
    [[nodiscard]] bool enabled_when_shown() const noexcept;
    // A change to this element's own enabled flag, independent of its ancestors.
    virtual void on_enabled_changed(bool) {}
    bool capture_pointer();
    void release_pointer() noexcept;
    virtual void on_capture_lost() noexcept {}
    // Hover enters from the root and leaves from the deepest hit. Either hook may remove elements.
    virtual void on_hover_changed(bool) {}
    // Opt in to a callback after arrangement, when child membership may safely change. An
    // ElementWindow runs layout before it opens its surface for a paint or a snapshot, so the
    // callback may draw surfaces of its own.
    void observe_layout(bool value = true) noexcept { observeLayout_ = value; }
    // Schedule an arrangement pass once focus leaves this subtree (used by virtualized rows
    // retained offscreen only while a descendant holds focus).
    void relayout_on_focus_exit(bool value = true) noexcept { relayoutOnFocusExit_ = value; }
    [[nodiscard]] bool layout_pending() const noexcept { return arrangeDirty_; }
    virtual void on_layout_updated() {}
    // Completed layout updates of the current tree, or 0 when detached. During on_layout_updated
    // the current update is still in progress.
    [[nodiscard]] std::uint64_t layout_updates() const noexcept;
    // The space for children in local DIPs, inside the layout padding.
    [[nodiscard]] layout::Rect content_viewport() const noexcept;
    // A virtualized scroller can lay out its children near the viewport. The extent and the
    // content coordinate at the child's origin stay precise even for a very long document.
    struct ScrollLayout { double extent, origin; };
    virtual ScrollLayout scroll_layout(float length) const noexcept { return {length, 0}; }
    // When revealing a descendant, a virtualized item can give its position directly in the
    // scroller, before the intermediate layout containers clip it to their current window.
    virtual std::optional<double> scroll_item_start() const noexcept { return {}; }
    // Host lifecycle hooks may invalidate paint. Leave tree structure and focus unchanged.
    virtual void on_focus_changed(bool) {}
    virtual void on_detaching() noexcept {}
    // Drop cached device-dependent resources when the graphics device is replaced.
    virtual void on_graphics_recreated() noexcept {}
    // Available dimensions can be +infinity. Return finite nonnegative DIPs. Layout and paint
    // hooks must leave the tree structurally unchanged. Input handlers may edit the tree.
    virtual layout::Size measure_content(layout::Size available) const;
    // Origin is local (0,0). The clip includes the surface update and all ancestor bounds.
    virtual void paint(ScopedSurfaceDraw&) {}
    // Draws above the children, with the same origin and clip as paint: a scrollbar over content.
    virtual void paint_over(ScopedSurfaceDraw&) {}
    // True to receive pointer input at this local point itself rather than through a child
    // there, such as a scrollbar over content. Hit-testing asks before it looks at children.
    [[nodiscard]] virtual bool claims_pointer(layout::Point) const { return false; }
    // The pointer's shape at a local point: by default the one set_cursor gave. Override it for
    // parts with a shape of their own, such as a link inside a label; nullopt takes the parent's.
    [[nodiscard]] virtual std::optional<Cursor> cursor_at(layout::Point) const { return cursor_; }
    // The deepest hit or focused element is called first. Return true to stop bubbling.
    virtual bool on_pointer(const PointerEvent&) { return false; }
    virtual bool on_key(const KeyEvent&) { return false; }
    // A context menu request, from the element under the pointer or the focused element up.
    virtual bool on_context_menu(const ContextMenuEvent&) { return false; }
    // Complete UTF-16 code points delivered by ElementWindow (reassembling surrogate pairs on
    // WM_CHAR, supporting WM_UNICHAR, and dropping control characters including 0x7F and
    // unpaired surrogates).
    virtual bool on_text_input(std::wstring_view) { return false; }
    // True if an ElementWindow should keep the Windows input method enabled while this element
    // holds keyboard focus (such as an editable TextBox or a custom text editor). Controls that
    // use on_text_input only for type-ahead leave this false so single-key shortcuts and type-ahead
    // still receive virtual keys under CJK input methods. Call update_ime() if this changes while focused.
    [[nodiscard]] virtual bool accepts_ime() const noexcept { return false; }
    void update_ime() noexcept;

private:
    friend class ElementTree;
    friend class ElementWindow;
    friend class TextBox;
    friend class HostedWindow;
    friend class HostedVisual;
    friend struct ElementAutomation;
    friend struct ElementProvider;
    virtual std::pair<int, int> automation_position() const { return {}; }
    void attach(ElementTree*) noexcept;
    void notify_graphics_recreated() noexcept;
    void check_mutation() const;
    bool accessibility_key(const KeyEvent&);
    void enabled_changed();
    void mark_layout(bool measure);
    static void validate_layout(ElementLayout);
    void arrange(layout::Rect);
    layout::Size measure(layout::Size);
    layout::Size layout_children(layout::Size, bool arranging, layout::Point origin = {});
    struct PaintContext;
    std::span<Element* const> visible_children(layout::Rect local, bool point = false);
    void draw(ScopedSurfaceDraw&, layout::Point origin, layout::Rect clip, const PaintContext&);
    Element* hit(layout::Point local);
    [[nodiscard]] layout::Rect local_clip() const noexcept;
    [[nodiscard]] float scroll_viewport() const noexcept;
    bool reveal(bool scroll);
    Element* last_descendant() noexcept;
    Element* adjacent(bool backwards) noexcept;

    bool observeLayout_{}, relayoutOnFocusExit_{}, hover_{}, available_{true}, collapsed_{}, shrink_{true};
    Element* parent_{};
    std::unique_ptr<ElementAccessibility> accessibility_;
    std::wstring tooltip_;
    ElementTree* tree_{};
    std::size_t siblingIndex_{};
    std::vector<std::shared_ptr<Element>> children_;
    std::vector<Element*> order_;
    std::uint64_t orderRevision_{};
    ElementLayout layout_;
    layout::Rect bounds_{};
    std::optional<layout::Rect> clip_;
    layout::Size preferred_{}, desired_{}, constraint_{};
    layout::Point offset_{};
    float grow_{}, basis_{}, basisCross_{};
    double scrollOffset_{}, scrollLimit_{}, arrangedScrollOffset_{};
    int z_{};
    bool measureDirty_{true}, arrangeDirty_{true}, orderDirty_{true}, orderedBands_{}, focusable_{}, enabled_{true}, detaching_{};
    bool focusOnPress_{true}, hitTestable_{true};
    std::optional<Cursor> cursor_;
    std::optional<layout::Align> align_;
    bool hostsWindow_{}, hostsVisual_{};
};

// Independent of HWND and graphics device lifetime. requestUpdate should enqueue work on the
// owning thread. It runs once until take_dirty_bounds() drains the accumulated surface damage.
class ElementTree {
public:
    explicit ElementTree(std::shared_ptr<Element> root, std::function<void()> requestUpdate = {});
    ~ElementTree();
    ElementTree(const ElementTree&) = delete;
    ElementTree& operator=(const ElementTree&) = delete;
    [[nodiscard]] Element& root() const noexcept { return *root_; }

    void set_viewport(layout::Size);
    // Optional opaque base color for the window canvas. By default its gaps are transparent.
    // Isolated snapshots keep their transparent background for compositing.
    void set_background(std::optional<std::uint32_t> rgb);
    void update_layout();
    [[nodiscard]] std::optional<layout::Rect> take_dirty_bounds();
    // Reconstructs the entire update_bounds(), including transparent gaps and overlapping layers.
    void paint(ScopedSurfaceDraw&);
    // Notifies every element in the tree, including collapsed subtrees, to release device-dependent resources.
    void notify_graphics_recreated() noexcept;
    // Paints an area of the viewport into the whole surface, with the area's top-left corner at
    // the surface's origin: a picture of part of the tree, such as for a snapshot.
    void paint(ScopedSurfaceDraw&, layout::Rect area);
    // Null outside the viewport, and where neither the root nor a descendant is hit testable.
    [[nodiscard]] Element* hit_test(layout::Point);
    // Whether a left press at a point (viewport DIPs) leaves the focus where it is: the element the
    // press would focus keeps out of it (Element::set_focus_on_press).
    [[nodiscard]] bool press_keeps_focus(layout::Point);
    // The pointer's shape at a point (viewport DIPs): that of the element that captured the
    // pointer, or else of the one under it, or of its nearest ancestor with one. For hosts that
    // set the cursor themselves; ElementWindow does it on WM_SETCURSOR.
    [[nodiscard]] Cursor cursor_at(layout::Point);
    bool pointer(PointerEvent);                // Input position in viewport DIPs.
    void pointer_leave();
    bool key(const KeyEvent&);
    bool text_input(std::wstring_view);
    // Offers a context menu request to the element at a viewport position, or without one to the
    // focused element, then to their ancestors until one handles it.
    bool context_menu(std::optional<layout::Point> position);
    // nullptr clears focus, and Tab starts at the first stop again. When the focused element is
    // disabled, collapsed, removed, clipped away or no longer focusable, nothing has the focus and
    // Tab goes on from where it was.
    bool focus(Element*);
    [[nodiscard]] Element* focused() const noexcept { return focused_; }
    [[nodiscard]] Element* next_focus(bool backwards = false, bool wrap = true);
    bool move_focus(bool backwards = false, bool wrap = true);

private:
    friend class Element;
    friend class ElementWindow;
    friend class TextBox;
    friend class HostedWindow;
    friend class HostedVisual;
    friend struct ElementAutomation;
    friend struct ElementProvider;
    void release_window() noexcept;
    void draw_surface(ScopedSurfaceDraw&, bool clear);
    void draw_area(ScopedSurfaceDraw&, layout::Rect area, bool clear);
    Element* next_focus_from(Element*, bool backwards, bool wrap);
    // By the layout as it is, starting with the element itself if inclusive.
    Element* find_focus(Element* from, bool backwards, bool wrap, bool inclusive);
    bool focus_impl(Element*, bool scroll);
    bool scroll_into_view(Element&);
    void remove_child(Element& parent, Element& child);
    void change_focus(Element*);
    void lose_focus();
    // Moves each hosted window and visual to its element's place in the window, after layout.
    void place_windows();
    std::shared_ptr<Element> reference(Element*) const noexcept;
    struct Recipient { std::shared_ptr<Element> element; layout::Point origin; };
    template<class Handler> bool bubble(Element&, Handler&&);
    void schedule();
    bool update_hover(Element*);
    void leave_hover(Element* ancestor);
    void release_capture() noexcept;
    void damage(layout::Rect);
    std::shared_ptr<Element> root_;
    std::function<void()> requestUpdate_;
    std::vector<Recipient> route_;
    Element* focused_{};
    std::uint64_t focusRevision_{};
    // Where the focused element was when it could no longer have the focus: at an element that is
    // still in the tree, or after the one that came before it.
    struct LostFocus { std::weak_ptr<Element> at; bool after{}; } lostFocus_;
    Element* hovered_{};
    std::size_t hoverRevision_{};
    std::size_t pointerRevision_{};
    std::size_t activePointerRevision_{};
    std::size_t captureRevision_{};
    std::size_t buttonRevisions_[6]{};
    bool pressFocus_{true};   // A left press focuses the focusable element under it.
    Element* captured_{};
    std::optional<layout::Point> pointerAt_;   // Where the pointer rests over the viewport, if it does.
    bool pointerMoved_{};
    bool updatingLayout_{};
    std::uint64_t layoutUpdates_{};   // Completed: neither ended by an exception nor left unsettled.
    std::weak_ptr<Element> pendingFocus_;   // Asked for from a layout hook; given once layout settles.
    bool pendingFocusWindow_{};             // Pending focus came through ElementWindow::focus_element.
    bool pendingFocusScroll_{true};         // Whether the deferred focus move should reveal its target.
    std::vector<std::shared_ptr<Element>> layoutCallbacks_;
    std::vector<HostedWindow*> hosted_;
    std::vector<HostedVisual*> visuals_;
    ElementWindow* window_{};
    ElementWindow* ownerWindow_{};
    bool windowReleased_{};
    layout::Size viewport_{};
    std::optional<std::uint32_t> background_;
    std::optional<layout::Rect> dirty_;
    bool scheduled_{}, traversing_{};
    bool changedSince_{};   // The layout, after the last pass had settled.
    unsigned repeats_{};    // Such changes in a row, without a pointer event.
    bool releasing_{};   // The window is letting go of the tree; elements are detaching.
};

}
