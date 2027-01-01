#include "support/Playback.hpp"
#include "support/TestSupport.hpp"
#include <cmath>
#include <limits>
#include <map>
#include <composia/ElementAccessibility.hpp>
#include <composia/HostedVisual.hpp>
#include <dwmapi.h>
#include <thread>
#include <vector>

using namespace composia;
using testing::require;

namespace {
void flush(ElementWindow& window) {
    MSG message{};
    while (PeekMessageW(&message, window.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) {
        DispatchMessageW(&message);
    }
    UpdateWindow(window.hwnd());
    window.rethrow_callback_error();
}
using Node = wil::com_ptr<IUIAutomationElement>;
Node named(IUIAutomation* client, IUIAutomationElement* parent, const wchar_t* name) {
    VARIANT v{};
    v.vt = VT_BSTR;
    wil::unique_bstr label{SysAllocString(name)};
    v.bstrVal = label.get();
    wil::com_ptr<IUIAutomationCondition> condition;
    THROW_IF_FAILED(client->CreatePropertyCondition(UIA_NamePropertyId, v, condition.put()));
    Node result;
    THROW_IF_FAILED(parent->FindFirst(TreeScope_Descendants, condition.get(), result.put()));
    require(!!result, "Control missing from UI Automation");
    return result;
}
template <class T> wil::com_ptr<T> pattern(IUIAutomationElement* node, PATTERNID id) {
    wil::com_ptr<T> result;
    THROW_IF_FAILED(node->GetCurrentPatternAs(id, IID_PPV_ARGS(result.put())));
    require(!!result, "Missing control pattern");
    return result;
}

// A retained maximize button still gets hover, capture and activation when the shell sees
// a non-client button. Keyboard and automation take the same path as for any other Button.
int caption_button(const testing::Options& options) {
    Application app{options.warp};
    unsigned clicks{};
    auto button = std::make_shared<controls::Button>(L"Maximize", [&] { ++clicks; });
    Window::Options settings;
    settings.frame = Window::Frame::resizable_borderless;
    ElementWindow window{app, L"Caption", 320, 120, button, settings};
    window.set_frame_hit_test([](layout::Point p) { return p.x < 80 ? HTCAPTION : HTMAXBUTTON; });
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    const auto handle = window.hwnd();
    POINT point{MulDiv(160, window.dpi(), 96), MulDiv(30, window.dpi(), 96)};
    const auto client = MAKELPARAM(point.x, point.y);
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &point));
    const auto screen = MAKELPARAM(point.x, point.y);
    require(SendMessageW(handle, WM_NCHITTEST, 0, screen) == HTMAXBUTTON, "The shell missed the maximize button");
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, screen);
    require(button->hovered(), "The maximize button missed hover");
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
    require(!button->hovered(), "The maximize button kept hover outside the window");
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, screen);
    SendMessageW(handle, WM_MOUSEMOVE, 0, client);
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
    require(button->hovered(), "A late caption leave cleared client hover");
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, screen);
    SendMessageW(handle, WM_NCMOUSEMOVE, HTCAPTION, screen);
    require(!button->hovered(), "The maximize button kept hover over the caption");
    SendMessageW(handle, WM_NCLBUTTONDOWN, HTMAXBUTTON, screen);
    require(button->state().pressed && window.pointer_captured(), "The maximize button missed the press");
    SendMessageW(handle, WM_CANCELMODE, 0, 0);
    require(!button->state().pressed && !clicks, "Cancelling activated the button");
    SendMessageW(handle, WM_NCLBUTTONDOWN, HTMAXBUTTON, screen);
    SendMessageW(handle, WM_LBUTTONUP, 0, client);
    require(clicks == 1 && !window.pointer_captured(), "Releasing the maximize button missed or repeated a click");
    require(window.focus_element(*button), "The maximize button could not take the focus");
    testing::reset_keyboard();
    SendMessageW(handle, WM_KEYDOWN, VK_SPACE, 0);
    SendMessageW(handle, WM_KEYUP, VK_SPACE, 0);
    require(clicks == 2, "Space missed the maximize button");
    THROW_IF_FAILED(automation_peer(*button).query<IInvokeProvider>()->Invoke());
    require(app.post([&] { DestroyWindow(handle); }), "Could not schedule close after Invoke");
    require(app.run() == 0 && clicks == 3, "UI Automation missed the maximize button");
    window.rethrow_callback_error();
    return 0;
}

int row_drag(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    ui::Items items{100, [](std::size_t i) { return std::to_wstring(i); }};
    int clicks{};
    items.content = [&](std::size_t i) -> std::shared_ptr<Element> {
        return i == 4 ? std::make_shared<ui::Button>(L"Play", [&] { ++clicks; }) : nullptr;
    };
    auto list = std::make_shared<ui::List>(L"Tracks", items, 24, 120, ui::ListRole::list, ui::ListSelection::multiple);
    auto root = std::make_shared<Element>(ElementLayout{.padding = {10, 12, 10, 12}});
    root->add(list);
    ElementWindow window(app, L"Row drag", 320, 220, root);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    list->set_scroll_offset(48);
    window.elements().update_layout();
    const auto send = [&](UINT message, WPARAM keys, float x, float y) {
        const auto b = list->viewport_bounds();
        const auto scale = window.scale();
        SendMessageW(window.hwnd(), message, keys, MAKELPARAM(std::lround((b.x + x) * scale), std::lround((b.y + y) * scale)));
        window.rethrow_callback_error();
    };
    const float threshold = std::abs(GetSystemMetricsForDpi(SM_CXDRAG, window.dpi())) / window.scale();
    const float beyond = 12 + threshold + 2;
    const auto down = [&](float y) { send(WM_LBUTTONDOWN, MK_LBUTTON, 12, y); };
    const auto move = [&](float x, float y) { send(WM_MOUSEMOVE, MK_LBUTTON, x, y); };
    const auto up = [&](float y) { send(WM_LBUTTONUP, 0, 12, y); };
    list->select(2);
    list->select(3, SelectionAction::add);
    int drags{}, activations{};
    std::size_t dragged{};
    auto activated = list->on_activate([&](std::size_t) { ++activations; });
    auto connection = list->on_drag_started([&](std::size_t row, layout::Point start) {
        require(GetCapture() != window.hwnd() && !window.pointer_captured(), "Drag callback still owned native capture");
        require(std::abs(start.x - 12) <= 1 && list->index_at(start) == row, "Drag origin was not the list-local press");
        dragged = row;
        ++drags;
    });
    down(10);
    require(GetCapture() == window.hwnd(), "Drag press did not take native capture");
    move(12 + threshold / 2, 10);
    require(!drags && list->selected_rows().size() == 2, "Sub-threshold move started a drag or collapsed the group");
    move(beyond, 10); move(beyond + 10, 10); up(10);
    require(drags == 1 && dragged == 2 && list->current() == 2 && list->selected_rows().size() == 2 && !activations,
            "Drag repeated, activated, or lost its group");
    down(10); up(10);
    require(list->selected_rows().size() == 1 && list->selected() == 2, "Ordinary click did not collapse the group");
    down(34); move(beyond, 34); up(34);
    require(drags == 2 && dragged == 3 && list->selected() == 3, "Dragging an unselected row left the wrong payload");
    down(10);
    SendMessageW(window.hwnd(), WM_CANCELMODE, 0, 0);
    move(beyond, 10); up(10);
    require(drags == 2 && list->selected() == 3, "A cancelled gesture started a drag or clicked");
    down(58); move(beyond, 58); up(58);
    require(drags == 2 && clicks == 1, "The row stole its child button's gesture");
    auto reset = list->on_selection([&](ui::List::Index row) { if (row == 2) { list->set_items({}); } });
    down(10); move(beyond, 10); up(10);
    require(drags == 2 && !list->items().count, "The drag used a row invalidated by its selection callback");

    // Navigating a list in an unfocused window from row content transfers tree focus to the list
    // without stealing native focus from another window.
    {
        auto otherRoot = std::make_shared<Element>();
        otherRoot->set_focusable(true);
        ElementWindow otherWin(app, L"Active owner", 160, 100, otherRoot);
        otherWin.show(SW_SHOWNOACTIVATE);
        flush(otherWin);
        std::shared_ptr<ui::Button> row0Btn;
        ui::Items navItems{20, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
        navItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            if (i != 0) { return nullptr; }
            row0Btn = std::make_shared<ui::Button>(L"Act", [] {});
            return row0Btn;
        };
        auto navList = std::make_shared<ui::List>(L"Nav", std::move(navItems), 24, 120);
        ElementWindow listWin(app, L"Unfocused list", 200, 140, navList);
        listWin.show(SW_SHOWNOACTIVATE);
        flush(listWin);
        navList->select(0);
        listWin.elements().update_layout();
        require(otherWin.focus_element(*otherRoot) && otherWin.focused(), "Focus active window");
        require(listWin.elements().focus(row0Btn.get()) && row0Btn->focused() && !listWin.focused(),
            "Seed tree focus on row 0 button while listWin is unfocused");
        require(listWin.elements().key({VK_DOWN, true}) && navList->current() == 1 &&
            navList->focused() && otherWin.focused() && !listWin.focused(),
            "take_focus_from_row stole native focus from another window or failed to transfer tree focus");
    }
    return 0;
}

std::vector<LONG> runtime_id(const wil::com_ptr<IRawElementProviderSimple>& peer) {
    wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy> id;
    THROW_IF_FAILED(peer.query<IRawElementProviderFragment>()->GetRuntimeId(id.put()));
    require(id && id.get()->rgsabound[0].cElements, "Missing row identity");
    const auto first = static_cast<const LONG*>(id.get()->pvData);
    return {first, first + id.get()->rgsabound[0].cElements};
}

// Retain providers across model operations on the UI thread. The client test below
// exercises the same selection through COM from another apartment.
void provider_lifetime(ElementWindow& window, controls::ListSelection mode) {
    constexpr auto gone = static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    float height = 24;
    controls::Items items{1000, [](std::size_t i) { return L"Track " + std::to_wstring(i); }};
    items.height = [&](std::size_t i) { return i == 500 ? height : 24.f; };
    auto command = std::make_shared<controls::Command>([] {});
    items.command = [&](std::size_t i) { return i == 500 ? command : nullptr; };
    items.accelerator = [](std::size_t i) { return i == 500 ? std::wstring{L"Ctrl+5"} : std::wstring{}; };
    auto list = std::make_shared<controls::List>(L"Library", items, 24, 120, controls::ListRole::list, mode);
    auto& tree = window.elements();
    tree.root().add(list);
    list->replace_items(items, 500, 0);
    tree.update_layout();
    const auto selected = [&] {
        auto peers = list->accessibility()->selection->providers();
        require(peers.size() == 1 && peers.front(), "Missing selected row");
        return peers.front();
    };
    const auto row = selected();
    const auto id = runtime_id(row);
    const auto item = row.query<ISelectionItemProvider>();
    const auto fragment = row.query<IRawElementProviderFragment>();
    UiaRect bounds{};
    THROW_IF_FAILED(fragment->get_BoundingRectangle(&bounds));
    require(!bounds.height, "Offscreen row exposed visible bounds");
    wil::com_ptr<IRawElementProviderSimple> owner;
    THROW_IF_FAILED(item->get_SelectionContainer(owner.put()));
    require(owner.get() == automation_peer(*list).get(), "Wrong selection container");
    wil::unique_variant name, offscreen;
    THROW_IF_FAILED(row->GetPropertyValue(UIA_NamePropertyId, name.addressof()));
    THROW_IF_FAILED(row->GetPropertyValue(UIA_IsOffscreenPropertyId, offscreen.addressof()));
    require(name.vt == VT_BSTR && name.bstrVal && std::wstring_view{name.bstrVal} == L"Track 500" &&
        offscreen.vt == VT_BOOL && offscreen.boolVal == VARIANT_TRUE, "Offscreen selection metadata");
    // Offscreen virtual items must expose FrameworkId, set position/size and AcceleratorKey, and
    // return S_OK with VT_EMPTY for unhandled properties instead of UIA_E_ELEMENTNOTAVAILABLE.
    {
        wil::unique_variant framework, pos, size, accel;
        THROW_IF_FAILED(row->GetPropertyValue(UIA_FrameworkIdPropertyId, framework.addressof()));
        THROW_IF_FAILED(row->GetPropertyValue(UIA_PositionInSetPropertyId, pos.addressof()));
        THROW_IF_FAILED(row->GetPropertyValue(UIA_SizeOfSetPropertyId, size.addressof()));
        THROW_IF_FAILED(row->GetPropertyValue(UIA_AcceleratorKeyPropertyId, accel.addressof()));
        require(framework.vt == VT_BSTR && framework.bstrVal && std::wstring_view{framework.bstrVal} == L"Composia" &&
            pos.vt == VT_I4 && pos.lVal == 501 && size.vt == VT_I4 && size.lVal == 1000 &&
            accel.vt == VT_BSTR && accel.bstrVal && std::wstring_view{accel.bstrVal} == L"Ctrl+5",
            "Offscreen virtual item missed FrameworkId, set position/size, or AcceleratorKey");
        for (auto prop : {UIA_AutomationIdPropertyId, UIA_ClassNamePropertyId, UIA_HelpTextPropertyId,
                          UIA_ItemStatusPropertyId, UIA_LocalizedControlTypePropertyId, UIA_AccessKeyPropertyId,
                          UIA_IsPasswordPropertyId}) {
            wil::unique_variant value;
            require(row->GetPropertyValue(prop, value.addressof()) == S_OK,
                "Offscreen virtual item failed an unhandled property read with an error");
        }
    }
    // Selection2 and ItemContainer direct provider contracts.
    {
        const auto listPeer = automation_peer(*list);
        const auto sel2 = listPeer.query<ISelectionProvider2>();
        int selCount{};
        wil::com_ptr<IRawElementProviderSimple> firstSel, lastSel, curSel;
        THROW_IF_FAILED(sel2->get_ItemCount(&selCount));
        THROW_IF_FAILED(sel2->get_FirstSelectedItem(firstSel.put()));
        THROW_IF_FAILED(sel2->get_LastSelectedItem(lastSel.put()));
        THROW_IF_FAILED(sel2->get_CurrentSelectedItem(curSel.put()));
        // current is 0 (unselected) while row 500 is selected.
        require(selCount == 1 && firstSel && runtime_id(firstSel) == id &&
            lastSel && runtime_id(lastSel) == id && !curSel,
            "List Selection2 disagreed with offscreen selection and unselected current row");
        const auto container = listPeer.query<IItemContainerProvider>();
        wil::com_ptr<IRawElementProviderSimple> found;
        VARIANT v{};
        THROW_IF_FAILED(container->FindItemByProperty(nullptr, 0, v, found.put()));
        require(found && runtime_id(found) != id, "ItemContainer failed to enumerate first item");
        wil::unique_bstr targetName{SysAllocString(L"Track 500")};
        v.vt = VT_BSTR; v.bstrVal = targetName.get();
        THROW_IF_FAILED(container->FindItemByProperty(nullptr, UIA_NamePropertyId, v, found.put()));
        require(found && runtime_id(found) == id, "ItemContainer did not locate Track 500 by Name");
        v.vt = VT_BOOL; v.boolVal = VARIANT_TRUE;
        THROW_IF_FAILED(container->FindItemByProperty(nullptr, UIA_SelectionItemIsSelectedPropertyId, v, found.put()));
        require(found && runtime_id(found) == id, "ItemContainer did not locate selected row 500");
        wil::com_ptr<IRawElementProviderSimple> afterFound;
        THROW_IF_FAILED(container->FindItemByProperty(found.get(), UIA_SelectionItemIsSelectedPropertyId, v, afterFound.put()));
        require(!afterFound, "ItemContainer found a second selected row when only one was selected");
        // Invalid property, mismatched VARIANT, and foreign startAfter return E_INVALIDARG.
        VARIANT bad{};
        bad.vt = VT_I4; bad.lVal = 1;
        require(container->FindItemByProperty(nullptr, 0, bad, found.put()) == E_INVALIDARG &&
                container->FindItemByProperty(nullptr, UIA_NamePropertyId, bad, found.put()) == E_INVALIDARG &&
                container->FindItemByProperty(nullptr, UIA_SelectionItemIsSelectedPropertyId, bad, found.put()) == E_INVALIDARG &&
                container->FindItemByProperty(nullptr, UIA_HelpTextPropertyId, VARIANT{}, found.put()) == E_INVALIDARG &&
                container->FindItemByProperty(listPeer.get(), 0, VARIANT{}, found.put()) == E_INVALIDARG,
            "ItemContainer accepted an invalid property, VARIANT, or foreign startAfter");
    }

    const auto check_metadata = [&] {
        wil::unique_variant role;
        THROW_IF_FAILED(row->GetPropertyValue(UIA_ControlTypePropertyId, role.addressof()));
        require(role.vt == VT_I4 && role.lVal == UIA_ListItemControlTypeId, "The selected row lost its role");
        for (auto propertyId : {UIA_SelectionItemIsSelectedPropertyId, UIA_IsEnabledPropertyId, UIA_IsKeyboardFocusablePropertyId}) {
            wil::unique_variant property;
            THROW_IF_FAILED(row->GetPropertyValue(propertyId, property.addressof()));
            require(property.vt == VT_BOOL && property.boolVal == VARIANT_TRUE, "Missing selected row state");
        }
    };
    const auto can_invoke = [&] {
        wil::com_ptr<IUnknown> invoke;
        THROW_IF_FAILED(row->GetPatternProvider(UIA_InvokePatternId, invoke.put()));
        return !!invoke;
    };
    check_metadata();
    wil::com_ptr<IRawElementProviderFragment> sibling;
    if (mode == controls::ListSelection::multiple) {
        for (auto property : {UIA_IsVirtualizedItemPatternAvailablePropertyId, UIA_IsSelectionItemPatternAvailablePropertyId,
                              UIA_IsContentElementPropertyId, UIA_IsControlElementPropertyId}) {
            wil::unique_variant value;
            THROW_IF_FAILED(row->GetPropertyValue(property, value.addressof()));
            require(value.vt == VT_BOOL && value.boolVal == VARIANT_TRUE, "Missing virtual selection metadata");
        }
        for (bool disableList : {false, true}) {
            list->set_enabled(!disableList);
            command->enabled.set(disableList);
            wil::unique_variant enabled;
            THROW_IF_FAILED(row->GetPropertyValue(UIA_IsEnabledPropertyId, enabled.addressof()));
            require(enabled.vt == VT_BOOL && enabled.boolVal == VARIANT_FALSE &&
                fragment->SetFocus() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED) && list->current() == 0 &&
                item->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED) && list->selected() == 500,
                "A disabled virtual item allowed selection changes");
        }
        list->set_enabled(true);
        auto state = *list->accessibility();
        state.selection->required = true;
        list->set_accessibility(std::move(state));
        require(item->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION) && list->selected() == 500,
            "A virtual selection removed the last required row");
        THROW_IF_FAILED(fragment->Navigate(NavigateDirection_PreviousSibling, sibling.put()));
        require(!sibling && !can_invoke(), "An unrealized row exposed a sibling or Invoke");
    }

    height = 36;
    require(list->refresh_heights({500, 501}), "Offscreen resize ignored");
    tree.update_layout();
    require(runtime_id(selected()) == id && list->current() == 0, "Resizing changed row identity or keyboard row");
    THROW_IF_FAILED(fragment->SetFocus());
    require(list->focused() && list->current() == 500 && tree.next_focus() == list.get(),
            "Row focus did not keep the list as the only Tab stop");
    wil::com_ptr<IRawElementProviderFragmentRoot> host;
    THROW_IF_FAILED(fragment->get_FragmentRoot(host.put()));
    const auto focused = [&] {
        wil::com_ptr<IRawElementProviderFragment> target;
        THROW_IF_FAILED(host->GetFocus(target.put()));
        require(!!target, "The list lost automation focus");
        return target.query<IRawElementProviderSimple>();
    };
    const auto has_focus = [](const auto& peer) {
        wil::unique_variant value;
        THROW_IF_FAILED(peer->GetPropertyValue(UIA_HasKeyboardFocusPropertyId, value.addressof()));
        return value.vt == VT_BOOL && value.boolVal == VARIANT_TRUE;
    };
    require(runtime_id(focused()) == id && has_focus(row) && !has_focus(owner),
            "UI Automation did not focus the requested row exclusively");
    THROW_IF_FAILED(fragment->get_BoundingRectangle(&bounds));
    require(runtime_id(selected()) == id && std::abs(bounds.height - height * window.scale()) < 0.1,
        "Retained provider lost the resized row during realization");
    check_metadata();
    THROW_IF_FAILED(fragment->Navigate(NavigateDirection_PreviousSibling, sibling.put()));
    require(sibling && can_invoke(), "The realized row did not expose its previous sibling and Invoke");
    wil::unique_variant previousName;
    THROW_IF_FAILED(sibling.query<IRawElementProviderSimple>()->GetPropertyValue(UIA_NamePropertyId, previousName.addressof()));
    require(previousName.vt == VT_BSTR && previousName.bstrVal && std::wstring_view{previousName.bstrVal} == L"Track 499",
        "Row navigation skipped the preceding item");
    THROW_IF_FAILED(sibling->SetFocus());
    require(list->current() == 499 && list->selected() == 500 && !has_focus(row) &&
            has_focus(sibling.query<IRawElementProviderSimple>()), "Focusing a row changed selection");
    if (mode == controls::ListSelection::multiple) {
        require(list->navigate({VK_DOWN, true, false, true}) && runtime_id(focused()) == id && has_focus(row),
                "Ctrl+Down left automation focus on the old row");
        require(list->navigate({VK_END, true, false, true}), "Ctrl+End failed");
        const auto last = runtime_id(focused());
        tree.update_layout();
        require(list->current() == 999 && list->selected() == 500 && has_focus(focused()) && !has_focus(row) &&
                runtime_id(focused()) == last && list->selection_anchor() == 500,
                "Focus did not follow the current row after scrolling");
    }
    THROW_IF_FAILED(item->Select());
    require(list->current() == 500, "Selecting through a retained provider did not move the keyboard");
    list->reveal(500);
    tree.update_layout();

    list->replace_items(items, 500, 0);
    tree.update_layout();
    const auto replacement = selected();
    require(runtime_id(replacement) != id && item->RemoveFromSelection() == gone &&
        list->selected() == 500, "An old provider acted on a replacement at the same index");
    if (mode == controls::ListSelection::multiple) {
        wil::com_ptr<IRawElementProviderFragmentRoot> root;
        wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy> identity;
        wil::com_ptr<IUnknown> pattern;
        wil::unique_variant value;
        require(row->GetPropertyValue(UIA_NamePropertyId, value.addressof()) == gone &&
            row->GetPatternProvider(UIA_SelectionItemPatternId, pattern.put()) == gone &&
            fragment->GetRuntimeId(identity.put()) == gone && fragment->get_FragmentRoot(root.put()) == gone &&
            fragment->get_BoundingRectangle(&bounds) == gone &&
            fragment->Navigate(NavigateDirection_Parent, sibling.put()) == gone &&
            fragment->SetFocus() == gone && item->get_SelectionContainer(owner.put()) == gone,
            "A stale virtual item exposed its replacement");
    }
    // Scroll the replacement away. The geometry request itself runs layout and detaches it.
    list->set_scroll_offset(0);
    list->select(0);
    if (mode == controls::ListSelection::multiple) {
        wil::unique_variant value;
        require(replacement->GetPropertyValue(UIA_IsOffscreenPropertyId, value.addressof()) == gone,
            "A property query used a row discarded during layout");
    } else {
        require(replacement.query<IRawElementProviderFragment>()->get_BoundingRectangle(&bounds) == gone,
            "A bounds query used a row discarded during layout");
    }
    if (mode == controls::ListSelection::multiple) {
        auto resetting = items;
        resetting.command = [&](std::size_t i) {
            if (i == 500) { list->set_items(controls::Items::strings({L"New"})); }
            return std::shared_ptr<controls::Command>{};
        };
        list->replace_items(resetting, 500, 0);
        wil::unique_variant value;
        require(selected()->GetPropertyValue(UIA_IsEnabledPropertyId, value.addressof()) == gone && value.vt == VT_EMPTY,
            "A command lookup exposed the replacement row through a property query");
        list->replace_items(resetting, 500, 0);
        auto old = selected().query<ISelectionItemProvider>();
        require(old->Select() == gone && list->items().count == 1 && !list->selected() && !list->current(),
            "A command lookup allowed a virtual selection to act on a replacement list");
        // Reentrant accelerator or label lookup during VirtualItem / FindItemByProperty must fail safely.
        auto accelReset = items;
        accelReset.accelerator = [&](std::size_t i) {
            if (i == 500) { list->set_items({}); }
            return std::wstring{L"Ctrl+5"};
        };
        list->replace_items(accelReset, 500, 0);
        require(selected()->GetPropertyValue(UIA_AcceleratorKeyPropertyId, value.addressof()) == gone && value.vt == VT_EMPTY,
            "A reentrant accelerator lookup exposed a replaced virtual item");
        auto findReset = items;
        findReset.label = [&](std::size_t i) {
            if (i == 5) { list->set_items({}); }
            return L"Track " + std::to_wstring(i);
        };
        list->replace_items(findReset, 500, 0);
        wil::unique_bstr missing{SysAllocString(L"Track 999")};
        VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = missing.get();
        wil::com_ptr<IRawElementProviderSimple> found;
        require(automation_peer(*list).query<IItemContainerProvider>()->FindItemByProperty(
                    nullptr, UIA_NamePropertyId, v, found.put()) == gone && !found,
            "FindItemByProperty continued after a label lookup replaced the model");
        // Menu virtual item exposes MenuItem control type, separator virtual/realized items share
        // the same 5-part runtime ID, and ItemContainer enumerates all 30 items past both visible
        // and offscreen separators without failing.
        auto menuItems = controls::Items{30, [](std::size_t i) { return L"Cmd " + std::to_wstring(i); }};
        menuItems.separator = [](std::size_t i) { return i == 2 || i == 20; };
        menuItems.accelerator = [](std::size_t i) { return i == 25 ? std::wstring{L"Ctrl+M"} : std::wstring{}; };
        auto menuList = std::make_shared<controls::List>(L"Menu", menuItems, 24, 96, controls::ListRole::menu);
        tree.root().add(menuList);
        tree.update_layout();
        const auto menuContainer = automation_peer(*menuList).query<IItemContainerProvider>();
        {
            std::size_t walked{};
            wil::com_ptr<IRawElementProviderSimple> cursor;
            for (;;) {
                wil::com_ptr<IRawElementProviderSimple> next;
                THROW_IF_FAILED(menuContainer->FindItemByProperty(cursor.get(), 0, VARIANT{}, next.put()));
                if (!next) { break; }
                cursor = std::move(next);
                ++walked;
            }
            require(walked == 30, "ItemContainer enumeration stopped at a visible or offscreen separator");
        }
        wil::unique_bstr cmd25{SysAllocString(L"Cmd 25")};
        v.vt = VT_BSTR; v.bstrVal = cmd25.get();
        THROW_IF_FAILED(menuContainer->FindItemByProperty(nullptr, UIA_NamePropertyId, v, found.put()));
        require(!!found, "ItemContainer missed offscreen menu item");
        wil::unique_variant mRole, mAccel, mPos, mSize;
        THROW_IF_FAILED(found->GetPropertyValue(UIA_ControlTypePropertyId, mRole.addressof()));
        THROW_IF_FAILED(found->GetPropertyValue(UIA_AcceleratorKeyPropertyId, mAccel.addressof()));
        THROW_IF_FAILED(found->GetPropertyValue(UIA_PositionInSetPropertyId, mPos.addressof()));
        THROW_IF_FAILED(found->GetPropertyValue(UIA_SizeOfSetPropertyId, mSize.addressof()));
        require(mRole.vt == VT_I4 && mRole.lVal == UIA_MenuItemControlTypeId &&
            mAccel.vt == VT_BSTR && std::wstring_view{mAccel.bstrVal} == L"Ctrl+M" &&
            mPos.vt == VT_I4 && mPos.lVal == 24 && mSize.vt == VT_I4 && mSize.lVal == 28,
            "Offscreen menu virtual item reported wrong role, accelerator, or separator-adjusted position");
        // Find the first separator (realized row 2), then the second (offscreen row 20), verify its
        // virtual properties, realize it, confirm identical 5-part runtime ID, and continue walking.
        wil::unique_bstr emptyName{SysAllocString(L"")};
        v.vt = VT_BSTR; v.bstrVal = emptyName.get();
        wil::com_ptr<IRawElementProviderSimple> sep2, sep20;
        THROW_IF_FAILED(menuContainer->FindItemByProperty(nullptr, UIA_NamePropertyId, v, sep2.put()));
        require(!!sep2, "ItemContainer missed realized separator row 2");
        const auto realizedSep2Id = runtime_id(sep2);
        THROW_IF_FAILED(menuContainer->FindItemByProperty(sep2.get(), UIA_NamePropertyId, v, sep20.put()));
        require(!!sep20, "ItemContainer missed offscreen separator row 20");
        wil::unique_variant sRole, sContent, sSelPat;
        THROW_IF_FAILED(sep20->GetPropertyValue(UIA_ControlTypePropertyId, sRole.addressof()));
        THROW_IF_FAILED(sep20->GetPropertyValue(UIA_IsContentElementPropertyId, sContent.addressof()));
        THROW_IF_FAILED(sep20->GetPropertyValue(UIA_IsSelectionItemPatternAvailablePropertyId, sSelPat.addressof()));
        require(sRole.vt == VT_I4 && sRole.lVal == UIA_SeparatorControlTypeId &&
            sContent.vt == VT_BOOL && sContent.boolVal == VARIANT_FALSE &&
            sSelPat.vt == VT_BOOL && sSelPat.boolVal == VARIANT_FALSE,
            "Offscreen separator virtual item reported wrong control type or selection capability");
        const auto virtualSepId = runtime_id(sep20);
        THROW_IF_FAILED(sep20.query<IVirtualizedItemProvider>()->Realize());
        wil::com_ptr<IRawElementProviderSimple> sep2Virtual, sep20Realized;
        THROW_IF_FAILED(menuContainer->FindItemByProperty(nullptr, UIA_NamePropertyId, v, sep2Virtual.put()));
        require(!!sep2Virtual && runtime_id(sep2Virtual) == realizedSep2Id,
            "Virtualizing a previously realized separator changed its runtime ID");
        THROW_IF_FAILED(menuContainer->FindItemByProperty(sep2Virtual.get(), UIA_NamePropertyId, v, sep20Realized.put()));
        require(!!sep20Realized && runtime_id(sep20Realized) == virtualSepId,
            "Realizing an offscreen separator changed its runtime ID");
        wil::com_ptr<IRawElementProviderSimple> afterSep20;
        THROW_IF_FAILED(menuContainer->FindItemByProperty(sep20Realized.get(), 0, VARIANT{}, afterSep20.put()));
        wil::unique_variant afterName;
        require(!!afterSep20 && SUCCEEDED(afterSep20->GetPropertyValue(UIA_NamePropertyId, afterName.addressof())) &&
            afterName.vt == VT_BSTR && std::wstring_view{afterName.bstrVal} == L"Cmd 21",
            "ItemContainer could not continue past a realized separator");
        tree.root().remove(*menuList);
    }
    list->replace_items(items, 500, 0);
    const auto detached = selected().query<ISelectionItemProvider>();
    tree.root().remove(*list);
    BOOL on{};
    require(detached->get_IsSelected(&on) == gone, "A selection provider survived detachment");
    list.reset();
    require(detached->get_IsSelected(&on) == gone, "A selection provider survived its list");
}

void tree_positions(ElementWindow& window) {
    auto& tree = window.elements();
    auto list = std::make_shared<controls::List>(L"Folders", controls::Items{}, 24, 120);
    tree.root().add(list);
    std::size_t levels{};
    controls::Items items{1000, [](std::size_t i) { return std::to_wstring(i); }};
    items.level = [&](std::size_t i) { ++levels; return i ? 1u : 0u; };
    list->replace_items(items, 500);
    tree.update_layout();
    auto row = list->accessibility()->selection->providers().front();
    const auto property = [&](PROPERTYID id) {
        wil::unique_variant value;
        THROW_IF_FAILED(row->GetPropertyValue(id, value.addressof()));
        require(value.vt == VT_I4, "Missing tree property");
        return value.lVal;
    };
    require(property(UIA_LevelPropertyId) == 2 && levels == list->realized_count(),
        "Reading a tree level counted the siblings");
    levels = 0;
    require(property(UIA_SizeOfSetPropertyId) == 999 && property(UIA_PositionInSetPropertyId) == 500 &&
        levels == items.count - 1, "Automation missed a sibling or counted the same group twice");

    // A level query on either side of the row can leave the provider detached.
    enum class Change { replace, detach, release };
    for (auto change : {Change::replace, Change::detach, Change::release}) {
        items.level = [&, change](std::size_t i) {
            if (change == Change::replace && i == 499) { list->set_items({}); }
            if (change != Change::replace && i == 501) {
                tree.root().remove(*list);
                if (change == Change::release) { list.reset(); }
            }
            return 0u;
        };
        list->replace_items(items, 500);
        tree.update_layout();
        row = list->accessibility()->selection->providers().front();
        wil::unique_variant value;
        require(row->GetPropertyValue(UIA_PositionInSetPropertyId, value.addressof()) ==
            static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE) && value.vt == VT_EMPTY,
            "A position query survived removal of its tree");
        if (change == Change::detach) { tree.root().add(list); }
    }
    // Offscreen virtual tree item exposes Level, PositionInSet and SizeOfSet without realizing.
    {
        auto multi = std::make_shared<controls::List>(L"TreeMulti", controls::Items{}, 24, 120,
            controls::ListRole::list, controls::ListSelection::multiple);
        tree.root().add(multi);
        std::size_t treeLevels{};
        controls::Items treeItems{1000, [](std::size_t i) { return L"Node " + std::to_wstring(i); }};
        treeItems.level = [&](std::size_t i) { ++treeLevels; return i ? 1u : 0u; };
        multi->replace_items(treeItems, {500}, 0, 500);
        tree.update_layout();
        require(multi->realized_count() <= 6, "Offscreen virtual tree list realized too many rows");
        const auto virtualNode = multi->accessibility()->selection->providers().front();
        wil::unique_variant vLevel, vPos, vSize;
        treeLevels = 0;
        THROW_IF_FAILED(virtualNode->GetPropertyValue(UIA_LevelPropertyId, vLevel.addressof()));
        require(vLevel.vt == VT_I4 && vLevel.lVal == 2 && treeLevels == 1 && multi->realized_count() <= 6,
            "Offscreen virtual tree item reported wrong Level, scanned siblings, or realized extra rows");
        treeLevels = 0;
        THROW_IF_FAILED(virtualNode->GetPropertyValue(UIA_PositionInSetPropertyId, vPos.addressof()));
        THROW_IF_FAILED(virtualNode->GetPropertyValue(UIA_SizeOfSetPropertyId, vSize.addressof()));
        require(vPos.vt == VT_I4 && vPos.lVal == 500 &&
            vSize.vt == VT_I4 && vSize.lVal == 999 &&
            treeLevels == treeItems.count + 1 && multi->realized_count() <= 6,
            "Offscreen virtual tree item reported wrong PositionInSet, SizeOfSet, scanned twice, or realized extra rows");
        tree.root().remove(*multi);
    }
}

struct RowFocus : winrt::implements<RowFocus, IUIAutomationFocusChangedEventHandler> {
    wil::unique_event reached;
    RowFocus() { reached.create(); }
    HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement* sender) noexcept override {
        wil::unique_bstr name;
        if (sender && SUCCEEDED(sender->get_CachedName(name.put())) && name && std::wstring_view{name.get()} == L"Track 1") {
            SetEvent(reached.get());
        }
        return S_OK;
    }
};

void radio_selection(ElementWindow& window) {
    auto group = std::make_shared<controls::RadioGroup>(L"Order", std::vector<std::wstring>{L"First", L"Last"},
        0, layout::Axis::horizontal);
    auto& tree = window.elements();
    tree.root().add(group);
    tree.update_layout();
    auto selection = automation_peer(*group).query<ISelectionProvider2>();
    auto last = automation_peer(group->option(1)).query<ISelectionItemProvider>();
    BOOL required{}, multiple{};
    THROW_IF_FAILED(selection->get_IsSelectionRequired(&required));
    THROW_IF_FAILED(selection->get_CanSelectMultiple(&multiple));
    require(required && !multiple && group->option(1).accessibility()->controlType == UIA_RadioButtonControlTypeId,
        "Automation did not see the radio group");
    int radioCount{};
    wil::com_ptr<IRawElementProviderSimple> radioFirst, radioLast, radioCur;
    THROW_IF_FAILED(selection->get_ItemCount(&radioCount));
    THROW_IF_FAILED(selection->get_FirstSelectedItem(radioFirst.put()));
    THROW_IF_FAILED(selection->get_LastSelectedItem(radioLast.put()));
    THROW_IF_FAILED(selection->get_CurrentSelectedItem(radioCur.put()));
    const auto opt0Peer = automation_peer(group->option(0));
    require(radioCount == 1 && radioFirst.get() == opt0Peer.get() &&
            radioLast.get() == opt0Peer.get() && radioCur.get() == opt0Peer.get(),
        "RadioGroup Selection2 did not report the chosen option");
    THROW_IF_FAILED(last->Select());
    require(group->selected() == 1 && last->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION),
        "Automation missed or cleared the radio selection");
    auto first = automation_peer(group->option(0)).query<IRawElementProviderFragment>();
    THROW_IF_FAILED(first->SetFocus());
    require(group->focused() && group->selected() == 0 && group->option(0).position_in_set() == std::pair{1, 2},
        "Automation focus did not follow the radio button");
    // The option goes away while the focus is on its way to it.
    struct Leaving final : Element {
        std::function<void()> left;
        void on_focus_changed(bool focused) override { if (!focused && left) { left(); } }
    };
    auto leaving = std::make_shared<Leaving>();
    leaving->set_focusable(true);
    leaving->left = [&] { group->option(1).set_collapsed(true); };
    tree.root().add(leaving);
    tree.update_layout();
    require(window.focus_element(*leaving), "Nothing to take the focus from");
    auto target = automation_peer(group->option(1)).query<IRawElementProviderFragment>();
    require(target->SetFocus() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION) && group->selected() == 0,
        "Automation focus chose an option that had just been hidden");
    leaving->left = {};
    tree.root().remove(*leaving);
    group->option(1).set_collapsed(false);
    group->set_collapsed(true);
    require(last->Select() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED) && group->selected() == 0,
        "Automation selected a hidden radio button");
    group->set_collapsed(false);
    group->option(1).set_enabled(false);
    require(last->Select() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED) && group->selected() == 0,
        "Automation selected a disabled radio button");
    tree.root().remove(*group);
}

int selection_providers(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    std::size_t labels{}, largeLabels{}, searchLabels{};
    bool countingSearch{};
    ui::Items trackItems{1000, [&](std::size_t i) {
        if (countingSearch) { ++searchLabels; } else { ++labels; }
        return L"Track " + std::to_wstring(i);
    }};
    trackItems.accelerator = [](std::size_t i) { return i == 0 ? std::wstring{L"Ctrl+0"} : std::wstring{}; };
    auto list = std::make_shared<ui::List>(L"Tracks", std::move(trackItems), 24, 120, ui::ListRole::list, ui::ListSelection::multiple);
    auto root = std::make_shared<Element>();
    ElementWindow window(app, L"Selected tracks", 240, 140, root);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
    radio_selection(window);
    auto divider = std::make_shared<ui::Splitter>(L"Pane width", 40, 120, 60);
    root->add(divider);
    auto range = automation_peer(*divider).query<IRangeValueProvider>();
    bool finished{};
    auto resized = divider->on_resize([&](double value, bool done) { finished = done && value == 72.5; });
    THROW_IF_FAILED(range->SetValue(72.5));
    require(finished && divider->value() == 72.5 && range->SetValue(130) == E_INVALIDARG,
        "Automation did not resize the pane within its limits");
    double step{}, page{};
    THROW_IF_FAILED(range->get_SmallChange(&step));
    THROW_IF_FAILED(range->get_LargeChange(&page));
    divider->set_enabled(false);
    require(step == 16 && page == 64 && divider->accessibility()->controlType == UIA_ThumbControlTypeId &&
        range->SetValue(90) == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED) && divider->value() == 72.5,
        "Automation missed the splitter steps or ignored its disabled state");
    root->remove(*divider);
    provider_lifetime(window, ui::ListSelection::single);
    provider_lifetime(window, ui::ListSelection::multiple);
    tree_positions(window);
    root->add(list);
    window.elements().update_layout();
    SendMessageW(window.hwnd(), WM_KEYDOWN, VK_F8, 0);
    window.elements().focus(nullptr);
    require(window.focus_element(*list) && list->current() == 0 && !list->selected(),
            "Keyboard entry did not focus a row independently of selection");
    list->select(0);
    list->navigate({VK_END, true, false, true});
    list->navigate({VK_SPACE, true, false, true});
    window.elements().update_layout();
    require(list->visible_rows().first > 0, "First selected row still visible");
    const auto hwnd = window.hwnd();
    // UI callbacks posted by the inspector can finish after a wait times out.
    wil::unique_event startSearch, selectedAll, restored;
    startSearch.create();
    selectedAll.create();
    restored.create();
    std::exception_ptr error;
    std::jthread inspector([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto cleanup = wil::scope_exit([] { winrt::uninit_apartment(); });
            wil::com_ptr<IUIAutomation> client;
            THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(client.put())));
            Node pane;
            THROW_IF_FAILED(client->ElementFromHandle(hwnd, pane.put()));
            auto container = named(client.get(), pane.get(), L"Tracks");
            auto selection = pattern<IUIAutomationSelectionPattern>(container.get(), UIA_SelectionPatternId);
            BOOL multiple{};
            THROW_IF_FAILED(selection->get_CurrentCanSelectMultiple(&multiple));
            require(multiple, "Multi-select unavailable to automation");
            wil::com_ptr<IUIAutomationElementArray> selected;
            THROW_IF_FAILED(selection->GetCurrentSelection(selected.put()));
            int count{};
            THROW_IF_FAILED(selected->get_Length(&count));
            require(count == 2, "Automation lost an offscreen selection");
            Node first;
            THROW_IF_FAILED(selected->GetElement(0, first.put()));
            // Verify offscreen virtual item property reads succeed through a real UIA client.
            wil::unique_bstr fwId, locType, autoId, className, helpText, itemStatus, accel, accessKey;
            BOOL isPwd{};
            VARIANT posProp{}, sizeProp{};
            THROW_IF_FAILED(first->get_CurrentFrameworkId(fwId.put()));
            THROW_IF_FAILED(first->get_CurrentLocalizedControlType(locType.put()));
            THROW_IF_FAILED(first->get_CurrentAutomationId(autoId.put()));
            THROW_IF_FAILED(first->get_CurrentClassName(className.put()));
            THROW_IF_FAILED(first->get_CurrentHelpText(helpText.put()));
            THROW_IF_FAILED(first->get_CurrentItemStatus(itemStatus.put()));
            THROW_IF_FAILED(first->get_CurrentAcceleratorKey(accel.put()));
            THROW_IF_FAILED(first->get_CurrentAccessKey(accessKey.put()));
            THROW_IF_FAILED(first->get_CurrentIsPassword(&isPwd));
            THROW_IF_FAILED(first->GetCurrentPropertyValue(UIA_PositionInSetPropertyId, &posProp));
            THROW_IF_FAILED(first->GetCurrentPropertyValue(UIA_SizeOfSetPropertyId, &sizeProp));
            require(fwId && std::wstring_view{fwId.get()} == L"Composia" &&
                locType && SysStringLen(locType.get()) > 0 && !isPwd &&
                accel && std::wstring_view{accel.get()} == L"Ctrl+0" &&
                posProp.vt == VT_I4 && posProp.lVal == 1 && sizeProp.vt == VT_I4 && sizeProp.lVal == 1000,
                "Offscreen virtual item failed UIA client property reads");
            // SelectionPattern2 exposes count and endpoints without calling GetSelection.
            auto selection2 = pattern<IUIAutomationSelectionPattern2>(container.get(), UIA_SelectionPattern2Id);
            int count2{};
            Node first2, last2, cur2;
            THROW_IF_FAILED(selection2->get_CurrentItemCount(&count2));
            THROW_IF_FAILED(selection2->get_CurrentFirstSelectedItem(first2.put()));
            THROW_IF_FAILED(selection2->get_CurrentLastSelectedItem(last2.put()));
            THROW_IF_FAILED(selection2->get_CurrentCurrentSelectedItem(cur2.put()));
            BOOL sameFirst{};
            THROW_IF_FAILED(client->CompareElements(first.get(), first2.get(), &sameFirst));
            wil::unique_bstr lastName;
            THROW_IF_FAILED(last2->get_CurrentName(lastName.put()));
            require(count2 == 2 && sameFirst && lastName && std::wstring_view{lastName.get()} == L"Track 999" && cur2,
                "SelectionPattern2 disagreed with multi-selection");
            // ItemContainerPattern finds an offscreen item by Name and Selected state without realizing it.
            auto itemContainer = pattern<IUIAutomationItemContainerPattern>(container.get(), UIA_ItemContainerPatternId);
            require(app.post([&] { countingSearch = true; startSearch.SetEvent(); }), "Start search label count");
            require(WaitForSingleObject(startSearch.get(), 5000) == WAIT_OBJECT_0, "Start search label count timed out");
            VARIANT wanted{};
            wil::unique_bstr t500{SysAllocString(L"Track 500")};
            wanted.vt = VT_BSTR; wanted.bstrVal = t500.get();
            Node found500;
            THROW_IF_FAILED(itemContainer->FindItemByProperty(nullptr, UIA_NamePropertyId, wanted, found500.put()));
            require(!!found500, "ItemContainerPattern missed offscreen Track 500");
            wil::unique_bstr foundName;
            THROW_IF_FAILED(found500->get_CurrentName(foundName.put()));
            require(foundName && std::wstring_view{foundName.get()} == L"Track 500", "ItemContainerPattern returned wrong item");
            // Ctrl+A on 100,000 rows: SelectionPattern2 answers count/first/last/current without realizing rows.
            require(app.post([&] {
                countingSearch = false;
                auto large = ui::Items{100000, [&](std::size_t i) {
                    ++largeLabels; return L"Big " + std::to_wstring(i);
                }};
                list->set_items(std::move(large));
                window.elements().update_layout();
                list->navigate({'A', true, false, true});
                list->navigate({VK_DOWN, true, false, true}); // current = 0 (selected)
                selectedAll.SetEvent();
            }), "Post large Ctrl+A");
            require(WaitForSingleObject(selectedAll.get(), 5000) == WAIT_OBJECT_0, "Large Ctrl+A timed out");
            THROW_IF_FAILED(selection2->get_CurrentItemCount(&count2));
            THROW_IF_FAILED(selection2->get_CurrentFirstSelectedItem(first2.put()));
            THROW_IF_FAILED(selection2->get_CurrentLastSelectedItem(last2.put()));
            THROW_IF_FAILED(selection2->get_CurrentCurrentSelectedItem(cur2.put()));
            wil::unique_bstr bigFirst, bigLast;
            THROW_IF_FAILED(first2->get_CurrentName(bigFirst.put()));
            THROW_IF_FAILED(last2->get_CurrentName(bigLast.put()));
            require(count2 == 100000 && bigFirst && std::wstring_view{bigFirst.get()} == L"Big 0" &&
                bigLast && std::wstring_view{bigLast.get()} == L"Big 99999" && cur2,
                "SelectionPattern2 failed on 100,000-row Ctrl+A");
            // Restore original 1,000-row multi-selection state for the remaining assertions below.
            require(app.post([&] {
                ui::Items orig{1000, [&](std::size_t i) {
                    ++labels; return L"Track " + std::to_wstring(i);
                }};
                orig.accelerator = [](std::size_t i) { return i == 0 ? std::wstring{L"Ctrl+0"} : std::wstring{}; };
                list->set_items(std::move(orig));
                list->select(0);
                list->navigate({VK_END, true, false, true});
                list->navigate({VK_SPACE, true, false, true});
                window.elements().update_layout();
                restored.SetEvent();
            }), "Restore 1,000-row selection");
            require(WaitForSingleObject(restored.get(), 5000) == WAIT_OBJECT_0, "Restore timed out");
            THROW_IF_FAILED(selection->GetCurrentSelection(selected.put()));
            THROW_IF_FAILED(selected->GetElement(0, first.put()));
            auto item = pattern<IUIAutomationSelectionItemPattern>(first.get(), UIA_SelectionItemPatternId);
            BOOL on{};
            THROW_IF_FAILED(item->RemoveFromSelection());
            THROW_IF_FAILED(item->get_CurrentIsSelected(&on));
            require(!on, "Removing an offscreen selection had no effect");
            THROW_IF_FAILED(item->AddToSelection());
            THROW_IF_FAILED(item->get_CurrentIsSelected(&on));
            require(on, "Adding an offscreen selection had no effect");
            auto virtualItem = pattern<IUIAutomationVirtualizedItemPattern>(first.get(), UIA_VirtualizedItemPatternId);
            THROW_IF_FAILED(virtualItem->Realize());
            auto row = named(client.get(), pane.get(), L"Track 0");
            BOOL same{};
            THROW_IF_FAILED(client->CompareElements(first.get(), row.get(), &same));
            require(same, "Realization changed the virtual item's identity");
            THROW_IF_FAILED(pattern<IUIAutomationSelectionItemPattern>(row.get(), UIA_SelectionItemPatternId)->Select());
            THROW_IF_FAILED(selection->GetCurrentSelection(selected.put()));
            THROW_IF_FAILED(selected->get_Length(&count));
            require(count == 1, "Exclusive automation selection left an offscreen row selected");
            auto listener = winrt::make_self<RowFocus>();
            wil::com_ptr<IUIAutomationCacheRequest> cache;
            THROW_IF_FAILED(client->CreateCacheRequest(cache.put()));
            THROW_IF_FAILED(cache->AddProperty(UIA_NamePropertyId));
            THROW_IF_FAILED(client->AddFocusChangedEventHandler(cache.get(), listener.get()));
            const auto remove = wil::scope_exit([&] { client->RemoveFocusChangedEventHandler(listener.get()); });
            require(app.post([list] { list->navigate({VK_DOWN, true, false, true}); }), "Could not queue Ctrl+Down");
            require(WaitForSingleObject(listener->reached.get(), 5000) == WAIT_OBJECT_0,
                    "Automation missed the focus event on an unselected row");
        } catch (...) { error = std::current_exception(); }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    app.run();
    inspector.join();
    if (error) { std::rethrow_exception(error); }
    require(list->selected_rows().size() == 1 && list->selected() == 0 && list->current() == 1 &&
            labels < 64 && searchLabels == 502 && largeLabels < 32,
            "Automation and the model disagreed or realized the source");
    return 0;
}

int interaction(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    playback::Playback panel(app);
    ElementWindow window(app, L"Playback controls", 344, 184, panel.root);
    window.show(SW_SHOWNOACTIVATE);
    require(panel.output->request_focus(), "Initial focus");
    flush(window);
    auto pixel = [&](float x, float y) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(x * window.scale()),
                                      LONG(y * window.scale()));
    };
    require(testing::matches(pixel(28, 55), 0x234043), "Custom dropdown face");
    auto hwnd = window.hwnd();
    SendMessageW(hwnd, WM_KEYDOWN, VK_F4, 1);
    flush(window);
    require(panel.output->expanded() && testing::matches(pixel(10, 84), 0x8ee0c1),
            "Selected popup row did not paint");
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 1);
    flush(window);
    require(!panel.output->expanded() && testing::matches(pixel(10, 84), 0x15282a),
            "Popup pixels survived dismissal");
    auto position = [&](float x, float y) {
        return MAKELPARAM(LONG(x * window.scale()), LONG(y * window.scale()));
    };
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, position(120, 105));
    require(GetCapture() == hwnd && panel.volume->state().pressed, "Slider did not acquire HWND capture");
    SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
    require(!panel.volume->state().pressed && GetCapture() != hwnd, "Cancelled drag retained capture");

    panel.mute->set_drag_travel(16);
    const auto box = panel.mute->viewport_bounds();
    const auto knob = position(box.x + box.width - 45, box.y + 20);
    const auto track = position(box.x + box.width - 35, box.y + 20);
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, knob);
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, track);
    require(GetCapture() == hwnd && panel.mute->drag_position().value_or(0) > .5f &&
        !panel.mute->checked(), "Switch did not preview a captured drag");
    SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
    require(!panel.mute->drag_position() && !panel.mute->state().pressed && !panel.mute->checked() &&
        GetCapture() != hwnd, "Cancelled switch drag retained its preview or changed the value");

    std::exception_ptr error;
    std::jthread inspector([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto cleanup = wil::scope_exit([] { winrt::uninit_apartment(); });
            wil::com_ptr<IUIAutomation> client;
            THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                             IID_PPV_ARGS(client.put())));
            Node pane;
            THROW_IF_FAILED(client->ElementFromHandle(hwnd, pane.put()));
            auto dropdown = named(client.get(), pane.get(), L"Output device");
            auto expand = pattern<IUIAutomationExpandCollapsePattern>(dropdown.get(), UIA_ExpandCollapsePatternId);
            THROW_IF_FAILED(expand->Expand());
            ExpandCollapseState state{};
            THROW_IF_FAILED(expand->get_CurrentExpandCollapseState(&state));
            require(state == ExpandCollapseState_Expanded, "Expanded state missing");
            auto item = named(client.get(), pane.get(), L"Desk speakers");
            auto choice = pattern<IUIAutomationSelectionItemPattern>(item.get(), UIA_SelectionItemPatternId);
            THROW_IF_FAILED(choice->Select());
            auto value = pattern<IUIAutomationValuePattern>(dropdown.get(), UIA_ValuePatternId);
            wil::unique_bstr selected;
            THROW_IF_FAILED(value->get_CurrentValue(selected.put()));
            require(std::wstring_view(selected.get()) == L"Desk speakers",
                    "Popup selection did not update the trigger");
            THROW_IF_FAILED(expand->Collapse());
            require(FAILED(choice->Select()), "Stale popup item");
            auto toggle = pattern<IUIAutomationTogglePattern>(named(client.get(), pane.get(), L"Mute audio").get(),
                                                              UIA_TogglePatternId);
            THROW_IF_FAILED(toggle->Toggle());
            ToggleState checked{};
            THROW_IF_FAILED(toggle->get_CurrentToggleState(&checked));
            require(checked == ToggleState_On, "Automation toggle did not change state");
        } catch (...) { error = std::current_exception(); }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    app.run();
    inspector.join();
    if (error) {
        std::rethrow_exception(error);
    }
    return 0;
}
// A renderer receives the tokens its control inherits and repaints when they change; a control
// without a renderer draws nothing.
int tokens(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    ui::StyleTokens theme{0xf0f0f0, 0x204060, 0xc03020};
    auto scope = std::make_shared<ui::StyleScope>(theme, ElementLayout{ElementLayout::Kind::stack});
    auto drawn = std::make_shared<ui::Button>(L"Apply", [] {});
    drawn->set_renderer([](ScopedSurfaceDraw& d, const ui::Control& c, ui::State, const ui::StyleTokens& t) {
        d.context()->FillRectangle({0, 0, c.bounds().width, c.bounds().height}, d.solid_brush(t.background));
    });
    auto bare = std::make_shared<ui::Button>(L"Cancel", [] {});
    scope->add(drawn);
    scope->add(bare);
    ElementWindow window(app, L"Style tokens", 200, 100, scope);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    auto pixel = [&](float x, float y) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(x * window.scale()),
                                      LONG(y * window.scale()));
    };
    require(testing::matches(pixel(10, 10), 0x204060), "The renderer did not receive the scope's tokens");
    require(pixel(10, 40).a == 0, "A control without a renderer drew something");
    theme.background = 0x408020;
    scope->set_tokens(theme);
    flush(window);
    require(testing::matches(pixel(10, 10), 0x408020), "Changing the scope's tokens did not repaint");
    scope->set_tokens(std::nullopt);
    flush(window);
    require(testing::matches(pixel(10, 10), ui::StyleTokens{}.background), "Without a scope the renderer did not get StyleTokens{}");
    return 0;
}
bool pump_until(const std::function<bool()>& condition) {
    const auto end = GetTickCount64() + 2000;
    while (!condition()) {
        if (GetTickCount64() > end) { return false; }
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(5);
    }
    return true;
}

int auto_suggest(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    using Suggest = controls::AutoSuggest;
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto editor = std::make_shared<TextBox>(TextBox::Options{.name = L"City"});
    auto other = std::make_shared<controls::Toggle>(L"Nearby");
    root->add(editor);
    root->add(other);
    ElementWindow window(app, L"Suggestions", 240, 120, root);
    window.show(SW_SHOWNORMAL);
    flush(window);
    require(window.focus_element(*editor), "The editor did not take focus");
    std::vector<Suggest::Reply> replies;
    auto query = [&](std::wstring text, Suggest::Reply reply) {
        require(text == editor->text(), "The query missed the current text");
        replies.push_back(std::move(reply));
    };
    require(testing::throws<std::invalid_argument>([&] { Suggest missing(window, {}, query); }) &&
        testing::throws<std::invalid_argument>([&] { Suggest missing(window, editor, {}); }) &&
        testing::throws<std::invalid_argument>([&] { Suggest shortList(window, editor, query, 24, 0); }) &&
        testing::throws<std::invalid_argument>([&] {
            Suggest secret(window, std::make_shared<TextBox>(TextBox::Options{.name = L"Secret", .passwordChar = L'*'}), query);
        }), "Suggestions accepted an invalid editor, query or popup height");
    editor->set_accessibility({.automationId = L"city", .controlType = UIA_EditControlTypeId, .controllerFor = {other}});
    auto suggest = std::make_unique<Suggest>(window, editor, query, 24, 72);
    std::vector<std::size_t> chosen;
    auto watch = suggest->on_accept([&](std::size_t i) {
        require(!suggest->expanded() && editor->focused(), "Accepting left the popup open or took focus");
        chosen.push_back(i);
    });
    const auto edit = [&](std::wstring_view text) {
        const auto before = replies.size();
        editor->select(0, -1);
        editor->replace_selection(text);
        require(pump_until([&] { return replies.size() > before; }), "An edit did not ask for suggestions");
    };
    // Preview runs in the application loop, before Rich Edit sees the key.
    const auto press = [&](unsigned key) {
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, key, 1));
        PostQuitMessage(0);
        app.run();
    };
    edit(L"B");
    edit(L"Be");
    replies[0]({L"Bonn"});
    require(!suggest->expanded(), "A late answer opened the popup");
    replies[1]({L"Bern", L"Berlin"});
    require(suggest->expanded() && editor->focused() && GetFocus() == window.hwnd(), "Suggestions took the keyboard");
    replies[1]({L"Belgrade"});
    const auto* a = editor->accessibility();
    require(a->automationId == L"city" && a->controllerFor.size() == 2 &&
        a->controllerFor.back().lock().get() == &suggest->popup(), "The editor did not point to the suggestions");
    RECT popupBox{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(suggest->popup_window()->hwnd(), &popupBox));
    require(std::abs(popupBox.right - popupBox.left - std::lround(editor->bounds().width * window.scale())) <= 1,
        "The popup did not match the editor width");
    press(VK_DOWN);
    press(VK_DOWN);
    require(suggest->popup().current() == 1 && editor->text() == L"Be", "A preview edited the text");
    press(VK_RETURN);
    require(editor->text() == L"Berlin" && chosen == std::vector<std::size_t>{1}, "Enter missed the suggestion");
    require(editor->undo() && editor->text() == L"Be", "Accepting a suggestion lost the edit history");
    require(pump_until([&] { return replies.size() == 3; }), "Undo did not start a new query");
    replies[2]({L"Bern"});
    press(VK_ESCAPE);
    require(!suggest->expanded() && editor->text() == L"Be" && chosen.size() == 1, "Escape committed a suggestion");
    edit(L"Lo");
    replies.back()({L"London", L"Lodz"});
    const auto popup = suggest->popup_window()->hwnd();
    SendMessageW(popup, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8, 8));
    SendMessageW(popup, WM_LBUTTONUP, 0, MAKELPARAM(8, 8));
    require(editor->text() == L"London" && chosen == std::vector<std::size_t>{1, 0}, "Click missed the suggestion");
    require(testing::throws<std::invalid_argument>([&] { suggest->set_vertical_padding(-1); }), "Suggestions accepted an impossible space");
    suggest->set_vertical_padding(5);
    edit(L"Lo");
    replies.back()({L"London", L"Lodz"});
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(popup, &popupBox));
    const auto open = suggest->popup().viewport_bounds();
    require(open.y == 5 && std::abs(open.height - 48) <= 1 && std::abs(popupBox.bottom - popupBox.top - std::lround(58 * window.scale())) <= 1,
        "Suggestions did not leave space around their rows");
    suggest->set_vertical_padding(20000);
    edit(L"Li");
    replies.back()({L"Lisbon", L"Lima"});
    require(suggest->expanded() && std::abs(suggest->popup().viewport_bounds().height - 48) <= 1, "The space pushed the rows out of the suggestions");
    suggest->set_vertical_padding(0);
    edit(L"Lu");
    require(window.focus_element(*other), "Could not leave the editor");
    replies.back()({L"Luton"});
    require(!suggest->expanded(), "A late answer followed the focus");
    editor->set_text(L"");
    require(window.focus_element(*editor), "Could not return to the editor");
    edit(L"Lu");
    replies.back()({L"Luton"});
    SendMessageW(suggest->popup_window()->hwnd(), WM_CANCELMODE, 0, 0);
    require(!suggest->expanded() && editor->accessibility()->controllerFor.size() == 1 &&
        editor->accessibility()->controllerFor.front().lock() == other, "Dismissal changed the editor's other links");
    edit(L"Ly");
    press(VK_ESCAPE);
    replies.back()({L"Lyon"});
    require(!suggest->expanded(), "Escape let a pending answer open the popup");
    edit(L"Ma");
    replies.back()({});
    require(!suggest->expanded(), "An empty reply opened the popup");
    edit(L"Mi");
    replies.back()({L"Milan"});
    press(VK_RETURN);
    require(!suggest->expanded() && editor->text() == L"Mi", "Enter accepted without a preview");
    edit(L"Mo");
    replies.back()({L"Monaco"});
    press(VK_TAB);
    require(!suggest->expanded() && other->focused() && editor->text() == L"Mo", "Tab without a preview took focus");
    require(window.focus_element(*editor), "Could not focus the field after Tab");
    edit(L"Mu");
    replies.back()({L"Munich"});
    press(VK_DOWN);
    // The queued Tab reaches preview before the edit's posted notification.
    THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 1));
    editor->replace_selection(L"x");
    PostQuitMessage(0);
    app.run();
    require(other->focused() && editor->text() != L"Munich", "An obsolete preview swallowed Tab");
    require(window.focus_element(*editor), "Could not focus the field after an edit");

    const auto accepted = chosen.size();
    edit(L"Be");
    replies.back()({L"Berlin"});
    press(VK_DOWN);
    editor->set_max_length(3);
    press(VK_RETURN);
    require(!suggest->expanded() && editor->text() == L"Be" && chosen.size() == accepted,
        "A suggestion bypassed a limit set during preview");
    edit(L"B");
    replies.back()({L"Berlin", L"Ber"});
    press(VK_DOWN);
    press(VK_DOWN);
    press(VK_RETURN);
    require(editor->text() == L"Ber" && chosen.size() == accepted + 1 && chosen.back() == 1,
        "A suggestion at the limit lost its place in the reply");
    editor->set_max_length(0);
    for (const auto c : {L'\n', L'\r', L'\v', L'\f', L'\x85', L'\u2028', L'\u2029', L'\0'}) {
        const auto text = editor->text() == L"Be" ? L"B" : L"Be";
        edit(text);
        editor->select(0, 1);
        replies.back()({std::wstring{L"Berlin"} + c + L"Germany"});
        require(suggest->expanded(), "Missing suggestion to click");
        SendMessageW(popup, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8, 8));
        SendMessageW(popup, WM_LBUTTONUP, 0, MAKELPARAM(8, 8));
        const auto selection = editor->selection();
        require(!suggest->expanded() && editor->text() == text && selection.start == 0 && selection.end == 1 &&
            chosen.size() == accepted + 1, "Clicking an invalid suggestion changed the editor or accepted the label");
    }

    edit(L"Li");
    suggest.reset();
    replies.back()({L"Lima"});
    require(editor->text() == L"Li", "A late answer changed the released editor");
    suggest = std::make_unique<Suggest>(window, editor, [](std::wstring, Suggest::Reply reply) { reply({L"Paris"}); });
    auto release = suggest->on_accept([&](std::size_t) { suggest.reset(); });
    editor->select(0, -1);
    editor->replace_selection(L"Pa");
    require(pump_until([&] { return suggest->expanded(); }), "A synchronous answer was lost");
    press(VK_DOWN);
    press(VK_TAB);
    require(!suggest && editor->focused() && editor->text() == L"Paris", "Tab did not accept the preview");
    return 0;
}

// Without a PopupHost, a dropdown's list shows in a popup window below the trigger, as wide as
// it, while the trigger keeps the keyboard.
int dropdown_window(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto dropdown = std::make_shared<ui::Dropdown>(L"Output", ui::Items::strings({L"Stereo", L"Mono", L"Surround"}), 20, 60);
        dropdown->set_selected(0);
        root->add(dropdown);
        root->add(std::make_shared<ui::Button>(L"Other", [] {}));
        ElementWindow window(app, L"Dropdown window", 220, 160, root);
        window.show(SW_SHOWNORMAL);
        flush(window);
        require(window.focus_element(*dropdown), "The dropdown did not take the focus");
        const float scale = window.scale();
        std::optional<ui::State> first;   // How the current row is drawn first, which can be the only time.
        dropdown->set_row_renderer([&](ScopedSurfaceDraw&, std::size_t i, std::wstring_view, layout::Size, ui::State s, const ui::StyleTokens&) {
            if (i == 0 && !first) { first = s; }
        });
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_F4, 0);
        auto* popup = dropdown->popup_window();
        require(dropdown->expanded() && popup && IsWindowVisible(popup->hwnd()), "F4 did not show the list in a popup window");
        require(first && first->selected && first->focused && first->focusVisible, "The popup window opened without a focus cue");
        const auto box = dropdown->viewport_bounds();
        POINT origin{};
        ClientToScreen(window.hwnd(), &origin);
        RECT placed{};
        GetWindowRect(popup->hwnd(), &placed);
        require(placed.left == origin.x + std::lround(box.x * scale) &&
            placed.top == origin.y + std::lround((box.y + box.height) * scale) + static_cast<LONG>(std::ceil(4 * scale)) &&
            placed.right - placed.left == std::lround((box.x + box.width) * scale) - std::lround(box.x * scale),
            "The popup window was not below the trigger and as wide as it");
        require(GetFocus() == window.hwnd() && dropdown->focused(), "Opening the popup window took the trigger's focus");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_DOWN, 0);
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        require(!dropdown->expanded() && dropdown->selected_text() == L"Mono" && !IsWindowVisible(popup->hwnd()),
            "Down and Enter did not commit and close");

        // A press on a row commits it, without the popup window taking the keyboard.
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_F4, 0);
        const auto row = MAKELPARAM(5, static_cast<int>(50 * scale));
        SendMessageW(popup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, row);
        SendMessageW(popup->hwnd(), WM_LBUTTONUP, 0, row);
        require(!dropdown->expanded() && dropdown->selected_text() == L"Surround" && GetFocus() == window.hwnd(),
            "A press on a row did not commit it, or took the focus");

        // A press on the trigger while it is open closes it and does not open it again.
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_F4, 0);
        const auto trigger = MAKELPARAM(static_cast<int>((box.x + 5) * scale), static_cast<int>((box.y + 5) * scale));
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, trigger);
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, trigger);
        require(pump_until([&] { return !dropdown->expanded(); }) && !IsWindowVisible(popup->hwnd()),
            "A press on the trigger reopened the list or left it open");

        // A row that cannot be drawn ends the opening, and the next one starts afresh.
        dropdown->set_row_renderer([](auto&&...) { throw std::runtime_error("Cannot draw"); });
        require(testing::throws<std::runtime_error>([&] { dropdown->open(); }), "Opening hid the failure of a row renderer");
        require(!dropdown->expanded() && !popup->is_open() && !IsWindowVisible(popup->hwnd()) && !dropdown->popup().parent(),
            "A dropdown that failed to open left its popup window");
        dropdown->set_row_renderer({});
        require(dropdown->open() && popup->is_open(), "A dropdown did not open after a failure");
        // The same while the popup window still reports that it closed.
        bool failed{};
        auto again = popup->on_closed([&](PopupWindow::CloseReason) {
            if (std::exchange(failed, true)) { return; }
            dropdown->set_row_renderer([](auto&&...) { throw std::runtime_error("Cannot draw"); });
            require(testing::throws<std::runtime_error>([&] { dropdown->open(); }), "Opening again hid the failure of a row renderer");
        });
        dropdown->close();
        window.rethrow_callback_error();
        require(failed && !dropdown->expanded() && !popup->is_open() && !dropdown->popup().parent(),
            "A dropdown that failed to open again left its popup window");
        again.disconnect();
        dropdown->set_row_renderer({});

        // The list must not float at an old screen position when the trigger moves.
        for (Element* moved : {static_cast<Element*>(dropdown.get()), root.get()}) {
            require(dropdown->open(), "Dropdown could not reopen before moving");
            moved->set_offset({0, 8});
            flush(window);
            require(dropdown->viewport_bounds().y == box.y + 8, "The trigger did not move");
            require(!dropdown->expanded() && !IsWindowVisible(popup->hwnd()),
                moved == root.get() ? "Moving a parent kept the popup open" : "Moving a trigger kept the popup open");
            moved->set_offset({});
            flush(window);
        }

        require(dropdown->open(), "Dropdown could not reopen before clipping");
        root->set_clip(layout::Rect{10, 0, 200, 160});
        flush(window);
        require(!dropdown->expanded() && !IsWindowVisible(popup->hwnd()), "Clipping the trigger left its popup open");
        root->set_clip({});
        flush(window);

        // The regular trigger stays the keyboard owner with an aligned, padded window too.
        dropdown->set_popup_presentation({.prepareWindow = [&](PopupWindow&) {
            dropdown->set_popup_presentation({});
        }});
        require(!dropdown->open() && !popup->is_open(), "A replaced presentation still opened its popup");
        bool prepared{};
        dropdown->set_popup_presentation({.padding = 5, .alignSelection = true, .prepareWindow = [&](PopupWindow& w) {
            prepared = &w == popup && !w.is_open();
        }, .verticalPadding = 3});
        dropdown->set_selected(0);
        require(dropdown->open() && prepared, "The detached popup was not prepared before opening");
        GetWindowRect(popup->hwnd(), &placed);
        const auto list = dropdown->popup().viewport_bounds();
        require(std::abs(placed.right - placed.left - std::ceil((box.width + 10) * scale)) <= 1 &&
                std::abs(placed.bottom - placed.top - std::ceil(76 * scale)) <= 1 &&
                std::abs(placed.top + 18 * scale - origin.y - (box.y + box.height / 2) * scale) <= 1 &&
                list.x == 5 && list.y == 8 && GetFocus() == window.hwnd(), "Detached popup frame or alignment");

        // Popup tokens must style the popup window's frame, background, and dark mode on open,
        // live while open, and when changed inside prepareWindow (without clobbering custom styling).
        const auto paint_popup = [](PopupWindow& w) {
            MSG message{};
            while (PeekMessageW(&message, w.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) {
                DispatchMessageW(&message);
            }
            UpdateWindow(w.hwnd());
        };
        const auto dark_frame = [](HWND hwnd) -> std::optional<bool> {
            BOOL value{};
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value)))) {
                return std::nullopt;
            }
            return value != FALSE;
        };
        const ui::StyleTokens lightTokens{.background = 0xfafafa};
        const ui::StyleTokens darkTokens{.background = 0x101820};
        const ui::StyleTokens updatedTokens{.background = 0x204060};
        dropdown->set_tokens(lightTokens);
        dropdown->set_popup_tokens(darkTokens);
        dropdown->close();
        require(dropdown->open() && popup->is_open(), "Dropdown with popup tokens did not open");
        paint_popup(*popup);
        const auto popupScope = dynamic_cast<const ui::StyleScope*>(dropdown->popup().parent());
        const auto frame_pixel = [&] {
            return testing::surface_pixel(app, popup->composition_target().surface(), 1, 1);
        };
        require(popupScope && popupScope->tokens() == darkTokens &&
            testing::matches(frame_pixel(), darkTokens.background) &&
            dark_frame(popup->hwnd()).value_or(true), "Popup frame ignored popup tokens on open");
        dropdown->set_popup_tokens(updatedTokens);
        paint_popup(*popup);
        require(popupScope->tokens() == updatedTokens &&
            testing::matches(frame_pixel(), updatedTokens.background) &&
            dark_frame(popup->hwnd()).value_or(true), "Live set_popup_tokens did not update open popup frame");
        dropdown->set_popup_tokens(std::nullopt);
        paint_popup(*popup);
        require(popupScope->tokens() == lightTokens &&
            testing::matches(frame_pixel(), lightTokens.background) &&
            !dark_frame(popup->hwnd()).value_or(false), "Clearing popup tokens did not restore trigger tokens on open popup");
        dropdown->close();

        // Changing popup tokens inside prepareWindow updates the popup window, while subsequent
        // custom window styling in prepareWindow is preserved.
        dropdown->set_popup_presentation({.padding = 5, .prepareWindow = [&](PopupWindow&) {
            dropdown->set_popup_tokens(darkTokens);
        }});
        require(dropdown->open() && popup->is_open(), "Dropdown with prepareWindow popup tokens did not open");
        paint_popup(*popup);
        require(popupScope->tokens() == darkTokens &&
            testing::matches(frame_pixel(), darkTokens.background) &&
            dark_frame(popup->hwnd()).value_or(true), "prepareWindow set_popup_tokens left stale popup window styling");
        dropdown->close();
        dropdown->set_popup_presentation({.padding = 5, .prepareWindow = [&](PopupWindow& w) {
            dropdown->set_popup_tokens(lightTokens);
            w.set_background(0x305070);
        }});
        require(dropdown->open() && popup->is_open(), "Dropdown with custom prepareWindow styling did not open");
        paint_popup(*popup);
        require(testing::matches(frame_pixel(), 0x305070), "Custom prepareWindow background was overwritten");
        dropdown->close();
        dropdown->set_popup_tokens(std::nullopt);
        dropdown->set_popup_presentation({});

        // Clicking the exact fractional bottom edge of the trigger must dismiss as an anchor press without reopening.
        const auto edgeY = std::lround(30 * scale);
        dropdown->set_preferred_size({box.width, (edgeY + .25f) / scale});
        flush(window);
        require(dropdown->open() && popup->is_open(), "Fractional-edge dropdown did not open");
        const auto clickEdge = MAKELPARAM(static_cast<int>(10 * scale), edgeY);
        PostMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, clickEdge);
        PostMessageW(window.hwnd(), WM_LBUTTONUP, 0, clickEdge);
        require(pump_until([&] { return !dropdown->expanded(); }), "Edge click did not dismiss dropdown");
        flush(window);
        require(!dropdown->expanded() && !popup->is_open() && popup->closed_by_anchor_press(),
            "Fractional edge click was not recognized as an anchor press or reopened the dropdown");
        dropdown->set_preferred_size({box.width, box.height});
        flush(window);

        // Removing the trigger while it is open closes it.
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_F4, 0);
        require(dropdown->expanded(), "The list did not open again");
        root->remove(*dropdown);
        flush(window);
        require(!dropdown->expanded() && !IsWindowVisible(popup->hwnd()), "A detached trigger left its popup window open");

        // Under a PopupHost the list stays in the window.
        auto inner = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto hosted = std::make_shared<ui::Dropdown>(L"Mode", ui::Items::strings({L"A", L"B"}), 20, 60);
        inner->add(hosted);
        ElementWindow second(app, L"Hosted dropdown", 200, 160, std::make_shared<ui::PopupHost>(inner));
        second.show(SW_SHOWNORMAL);
        flush(second);
        require(second.focus_element(*hosted) && hosted->open() && !hosted->popup_window(), "A dropdown under a PopupHost used a popup window");
        hosted->close();
    }
    app.close();
    return 0;
}

// A menu in a popup window passes its disabled command, and closes before the chosen one runs.
int menu_window(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        int actions{};
        bool closedFirst{};
        std::shared_ptr<ui::Menu> menu;
        auto unavailable = std::make_shared<ui::Command>([] {});
        unavailable->enabled.set(false);
        auto apply = std::make_shared<ui::Command>([&] {
            ++actions;
            closedFirst = !menu->expanded() && !menu->popup_window()->is_open();
        });
        auto items = ui::Items::strings({L"Unavailable", L"Apply"});
        items.command = [&](std::size_t i) { return i ? apply : unavailable; };
        menu = std::make_shared<ui::Menu>(L"Actions", items, 20, 60);
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        root->add(menu);
        ElementWindow window(app, L"Menu window", 200, 120, root);
        window.show(SW_SHOWNORMAL);
        flush(window);
        require(window.focus_element(*menu), "The menu did not take the focus");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        require(menu->expanded() && menu->popup_window() && menu->popup().current() == 1, "Enter did not open the menu on its first command");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        require(actions == 1 && closedFirst, "The command did not run once, after the menu closed");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
        require(!menu->expanded() && actions == 1, "Escape did not close the menu without running anything");
    }
    app.close();
    return 0;
}

// A menu takes the size that its rows need for their text, but not less than its own.
int menu_measure(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        ElementWindow window(app, L"Menu size", 240, 160, std::make_shared<Element>());
        window.show(SW_SHOWNORMAL);
        flush(window);
        auto items = ui::Items::strings({L"Pin", L"", L"Resize"});
        items.separator = [](std::size_t i) { return i == 1; };
        ui::ContextMenu menu(L"Options", items, 20, 200, 120);
        const auto check = [&](float width, float height, const char* message) {
            require(menu.show(window, {10, 10}), "The menu did not show");
            flush(*menu.popup_window());
            const auto last = menu.list().row_bounds(2);
            const auto view = menu.list().viewport_bounds();
            require(std::abs(view.width - width) < 1 && last.height == height && last.y == height + ui::List::separatorHeight &&
                std::abs(view.height - (last.y + last.height)) < 1, message);
            menu.close();
        };
        check(120, 20, "A menu without a measurement did not keep its size");
        unsigned asked{};
        layout::Size needed{180, 30};
        menu.set_measure([&](const ui::List& list) {
            ++asked;
            require(list.items().count == 3 && list.items().label(2) == L"Resize", "The measurement did not get the items");
            return needed;
        });
        check(180, 30, "The menu did not take the size its rows need");
        needed = {60, 10};
        check(120, 20, "A menu became smaller than its own size");
        require(asked == 2, "The rows were not measured once for each showing");
        needed.width = std::numeric_limits<float>::infinity();
        require(testing::throws<std::invalid_argument>([&] { (void)menu.show(window, {10, 10}); }) && !menu.is_open(), "An endless menu showed");
        menu.set_measure([&](const ui::List&) { menu.close(); return layout::Size{}; });
        require(!menu.show(window, {10, 10}) && !menu.is_open(), "A menu that was closed while it was measured showed");
        menu.set_measure([&](const ui::List&) { menu.set_items(ui::Items::strings({L"Other"})); return layout::Size{}; });
        require(testing::throws<std::logic_error>([&] { (void)menu.show(window, {10, 10}); }) && !menu.is_open(),
            "A menu showed other items than it measured");
        menu.set_items(items);
        menu.set_measure({});
        check(120, 20, "A menu kept the last measurement");
        auto brief = std::make_unique<ElementWindow>(app, L"Brief owner", 100, 100, std::make_shared<Element>());
        brief->show(SW_SHOWNOACTIVATE);
        menu.set_measure([&](const ui::List&) { brief.reset(); return layout::Size{}; });
        require(!menu.show(*brief, {10, 10}) && !brief && !menu.is_open(), "A menu showed without its owner");
        menu.set_measure({});
        auto released = std::make_unique<ui::ContextMenu>(L"Released", items, 20.f, 200.f, 120.f);
        released->set_measure([&](const ui::List&) { released.reset(); return layout::Size{180, 30}; });
        require(!released->show(window, {10, 10}) && !released, "A menu that its measurement released still showed");
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

// A menu that a button opens goes below the button, and a second click there only closes it.
int menu_below(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        auto root = std::make_shared<Element>(ElementLayout{.kind = ElementLayout::Kind::stack, .padding = {30, 10, 60, 10}});
        std::function<void()> show;
        auto more = std::make_shared<ui::Button>(L"More", [&] { show(); });
        more->set_preferred_size({0, 30});
        root->add(more);
        ElementWindow window(app, L"Menu below", 240, 160, root);
        window.show(SW_SHOWNORMAL);
        flush(window);
        ui::ContextMenu menu(L"Options", ui::Items::strings({L"Pin", L"Resize"}), 20, 200, 120);
        std::vector<PopupWindow::CloseReason> closes;
        const auto closed = menu.on_closed([&](PopupWindow::CloseReason reason) { closes.push_back(reason); });
        unsigned shows{};
        show = [&] { ++shows; require(menu.show_below(window, *more), "The menu did not show below its button"); };
        const auto click = [&](float x, float y) {
            const auto point = MAKELPARAM(std::lround(x * window.scale()), std::lround(y * window.scale()));
            for (const auto message : {WM_LBUTTONDOWN, WM_LBUTTONUP}) {
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), message, message == WM_LBUTTONDOWN ? MK_LBUTTON : 0, point));
            }
            // Both messages are through once a call posted after them ran, and what they posted after another.
            bool done{};
            app.post([&] { app.post([&] { done = true; }); });
            require(pump_until([&] { return done; }), "The click was not handled");
        };
        click(50, 20);
        require(shows == 1 && menu.is_open() && !menu.list().current(), "A click did not open the menu without a current row");
        RECT placed{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(menu.popup_window()->hwnd(), &placed));
        const auto button = window.screen_bounds(*more);
        require(placed.left == button.left && std::abs(placed.top - button.bottom - 4 * window.scale()) <= 1,
            "The menu was not below its button");
        click(50, 20);
        require(shows == 1 && !menu.is_open() && closes == std::vector{PopupWindow::CloseReason::anchor_press},
            "A second click on the button did not close the menu for good");
        click(50, 20);
        require(shows == 2 && menu.is_open(), "A third click did not open the menu again");
        click(10, 150);
        require(!menu.is_open() && closes.back() == PopupWindow::CloseReason::outside_press, "A press elsewhere did not close the menu");

        require(window.focus_element(*more), "The button did not take the focus");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_SPACE, 0);
        SendMessageW(window.hwnd(), WM_KEYUP, VK_SPACE, 0);
        require(shows == 3 && menu.is_open() && menu.list().current() == 0, "A key did not open the menu on its first row");
        menu.close();
        // The rows of the last showing go first, and the content of one takes the button away.
        struct Last final : Element {
            std::function<void()> gone;
            ~Last() override { if (gone) { gone(); } }
        };
        std::function<void()> gone = [&] { root->remove(*more); };
        ui::Items drawn{1, [](std::size_t) { return std::wstring{L"Row"}; }};
        drawn.content = [&](std::size_t) {
            auto content = std::make_shared<Last>();
            content->gone = std::exchange(gone, {});
            return content;
        };
        ui::ContextMenu brief(L"Brief", drawn, 20, 200, 120);
        require(brief.show_below(window, *more), "The menu with drawn rows did not show");
        flush(*brief.popup_window());
        require(!brief.show_below(window, *more) && !brief.is_open() && !more->parent(), "A menu showed below a button that was removed");
        // Nobody else keeps this one.
        root->add(std::make_shared<ui::Button>(L"Lone", [] {}));
        auto& lone = *root->children().back();
        lone.set_preferred_size({0, 30});
        flush(window);
        gone = [&] { root->remove(lone); };
        ui::ContextMenu last(L"Last", drawn, 20, 200, 120);
        require(last.show_below(window, lone), "The menu below the lone button did not show");
        flush(*last.popup_window());
        require(!last.show_below(window, lone) && !last.is_open() && root->children().empty(), "A menu showed below a button that is gone");
        root->add(more);
        flush(window);
        // Too high for the room below and above a button in the middle of the screen, but not for the screen.
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(window.hwnd(), MONITOR_DEFAULTTONEAREST), &monitor));
        const auto& work = monitor.rcWork;
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, work.left, (work.top + work.bottom) / 2, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        const float room = static_cast<float>(work.bottom - work.top) / window.scale() * .75f;
        ui::ContextMenu high(L"High", ui::Items::strings(std::vector<std::wstring>(10, L"Row")), room / 10, room, 120);
        require(high.show_below(window, *more), "The high menu did not show");
        flush(*high.popup_window());
        const auto end = high.list().row_bounds(9);
        require(end.y + end.height <= high.list().viewport_bounds().height + 1, "A high menu does not show all its rows");
        const auto trigger = window.screen_bounds(*more);
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(high.popup_window()->hwnd(), &placed));
        require(placed.left >= trigger.right && placed.top >= work.top && placed.bottom <= work.bottom,
            "A high menu is not beside its button on the screen");
        high.close();
        more->set_collapsed(true);
        flush(window);
        require(!menu.show_below(window, *more) && !menu.is_open(), "A menu showed below a button that is not there");
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

// A context menu shows at a point, makes the first enabled command current for the keyboard,
// and closes before raising a choice and running its command.
int context_menu(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto source = std::make_shared<ui::Button>(L"Source", [] {});
        root->add(source);
        ElementWindow window(app, L"Context menu", 240, 160, root);
        window.show(SW_SHOWNORMAL);
        flush(window);
        int copies{};
        std::vector<std::wstring> order;
        auto unavailable = std::make_shared<ui::Command>([] {});
        unavailable->enabled.set(false);
        auto copy = std::make_shared<ui::Command>([&] { ++copies; order.push_back(L"command"); });
        auto items = ui::Items::strings({L"Cut", L"Copy", L"Paste"});
        items.command = [&](std::size_t i) { return i == 0 ? unavailable : copy; };
        ui::ContextMenu menu(L"Edit", items, 20, 200, 120);
        std::vector<PopupWindow::CloseReason> closes;
        auto watchClosed = menu.on_closed([&](PopupWindow::CloseReason reason) { closes.push_back(reason); });
        auto watchChosen = menu.on_activate([&](std::size_t i) {
            order.push_back(menu.is_open() ? L"open" : L"chosen " + std::to_wstring(i));
        });
        require(menu.show(window, {10, 20}), "The menu did not show");
        auto* popup = menu.popup_window();
        RECT placed{};
        GetWindowRect(popup->hwnd(), &placed);
        POINT at{std::lround(10 * window.scale()), std::lround(20 * window.scale())};
        ClientToScreen(window.hwnd(), &at);
        require(IsWindowVisible(popup->hwnd()) && placed.left == at.x && placed.top == at.y, "The menu was not at its point");
        require(!menu.list().current(), "A pointer request made a row current");
        const auto checkBackground = [&](std::optional<ui::StyleTokens> tokens) {
            menu.set_tokens(tokens);
            flush(*popup);
            const auto pixel = testing::surface_pixel(app, popup->composition_target().surface(), 5, 5);
            require(testing::matches(pixel, tokens.value_or(ui::StyleTokens{}).background),
                "An open menu kept its previous background");
        };
        checkBackground(ui::StyleTokens{.background = 0x182430});
        checkBackground(std::nullopt);
        require(menu.list().accessibility()->controlType == UIA_MenuControlTypeId, "The menu's list was not a Menu");
        SendMessageW(popup->hwnd(), WM_KEYDOWN, VK_DOWN, 0);
        require(menu.list().current() == 1, "Down did not pass the disabled command");
        SendMessageW(popup->hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        require(order == std::vector<std::wstring>{L"chosen 1", L"command"} && copies == 1 && !menu.is_open(),
            "The menu did not close, raise the choice, then run the command");
        require(!closes.empty() && closes.back() == PopupWindow::CloseReason::requested, "Choosing did not close the menu");

        // From the keyboard, the first enabled command is current; Escape closes.
        flush(window);
        require(window.focus_element(*source), "The source did not take the focus back");
        require(menu.show(window, *source, ContextMenuEvent{{0, 32}, true}), "The menu did not show for the keyboard");
        require(menu.list().current() == 1, "A keyboard request did not make the first enabled command current");
        SendMessageW(menu.popup_window()->hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
        require(!menu.is_open() && closes.back() == PopupWindow::CloseReason::escape, "Escape did not close the menu");

        // Space above and below the rows comes on top of them, and takes no press.
        for (const float wrong : {-1.f, INFINITY}) {
            require(testing::throws<std::invalid_argument>([&] { menu.set_vertical_padding(wrong); }), "A menu accepted an impossible space");
        }
        menu.set_vertical_padding(6);
        unavailable->enabled.set(true);
        require(menu.show(window, {10, 20}), "The padded menu did not show");
        GetWindowRect(popup->hwnd(), &placed);
        require(menu.list().viewport_bounds() == layout::Rect{0, 6, 120, 60} && placed.left == at.x && placed.top == at.y &&
            std::abs(placed.bottom - placed.top - std::ceil(72 * window.scale())) <= 1, "The menu did not leave space around its rows");
        const auto press = [&](float y) {
            const auto point = MAKELPARAM(std::lround(20 * popup->scale()), std::lround(y * popup->scale()));
            SendMessageW(popup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, point);
            SendMessageW(popup->hwnd(), WM_LBUTTONUP, 0, point);
        };
        press(3);
        press(6 + 60 + 3);
        require(menu.is_open() && copies == 1, "The space around the rows chose one");
        press(6 + 57);
        require(!menu.is_open() && copies == 2 && order.at(order.size() - 2) == L"chosen 2", "The last row did not take a press");

        // A resting synthetic WM_MOUSEMOVE right after opening a keyboard ContextMenu must not
        // steal the keyboard row from Enter, while subsequent real movement updates current for
        // arrow navigation and press-drag-release chooses the row under the release.
        const auto pt = [&](float x, float y) {
            return MAKELPARAM(std::lround(x * popup->scale()), std::lround(y * popup->scale()));
        };
        flush(window);
        require(window.focus_element(*source), "Refocus source for keyboard ContextMenu");
        require(menu.show(window, *source, ContextMenuEvent{{0, 32}, true}) && menu.list().current() == 0,
            "Keyboard ContextMenu did not start on row 0");
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, 0, pt(20, 6 + 50)); // synthetic move at resting cursor over row 2
        require(menu.list().current() == 0, "Initial resting WM_MOUSEMOVE stole the keyboard menu row");
        SendMessageW(popup->hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        require(!menu.is_open() && copies == 2 && order.back() == L"chosen 0",
            "Enter after a resting WM_MOUSEMOVE chose the hovered row instead of the keyboard row");

        require(menu.show(window, {10, 20}) && !menu.list().current(), "Menu reopen for hover/drag");
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, 0, pt(20, 6 + 30)); // initial resting position over row 1
        require(!menu.list().current(), "Initial resting WM_MOUSEMOVE over a pointer-opened menu set current");
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, 0, pt(22, 6 + 30)); // real movement over row 1
        require(menu.list().current() == 1, "Moving the pointer in ContextMenu did not update current");
        // Re-presenting an already-open hovered ContextMenu resets hover so the new resting move is ignored.
        require(menu.show(window, {16, 24}) && !menu.list().current(), "Menu re-present while open failed");
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, 0, pt(20, 6 + 50)); // resting move at new location
        require(!menu.list().current(), "Resting WM_MOUSEMOVE after re-presenting an open menu set current");
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, 0, pt(20, 6 + 30)); // real movement over row 1
        require(menu.list().current() == 1, "Real movement after re-presenting an open menu did not update current");
        SendMessageW(popup->hwnd(), WM_KEYDOWN, VK_DOWN, 0);
        require(menu.list().current() == 2, "Down after hovering row 1 did not advance to row 2");
        SendMessageW(popup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pt(20, 6 + 10)); // press on row 0
        SendMessageW(popup->hwnd(), WM_MOUSEMOVE, MK_LBUTTON, pt(20, 6 + 50));   // drag to row 2
        SendMessageW(popup->hwnd(), WM_LBUTTONUP, 0, pt(20, 6 + 50));            // release on row 2
        require(!menu.is_open() && copies == 3 && order.at(order.size() - 2) == L"chosen 2" && order.back() == L"command",
            "Press-drag-release in ContextMenu did not choose the released row");

        // More than there is room for leaves at least half of the popup to the rows, or all that they need.
        const auto roomy = [&](const PopupWindow& shown, const ui::List& list, float rows, const char* message) {
            const float height = shown.client_bounds().height;
            const auto box = list.viewport_bounds();
            require(shown.is_open() && std::abs(box.height - std::min(rows, height / 2)) <= 1 &&
                std::abs(box.y - (height - box.height) / 2) <= 1, message);
        };
        menu.set_vertical_padding(20000);
        require(menu.show(window, {10, 20}), "The menu with too much space did not show");
        roomy(*popup, menu.list(), 60, "The space pushed the rows out of a menu");
        menu.close();
        menu.set_vertical_padding(6);
        require(menu.show(window, {10, 20}) && menu.list().viewport_bounds() == layout::Rect{0, 6, 120, 60}, "A menu kept the space of a shorter one");
        menu.close();
        auto many = std::make_shared<ui::Menu>(L"Many", ui::Items{1000, [](std::size_t i) { return std::to_wstring(i); }}, 20.f, 20000.f);
        many->set_popup_presentation({.verticalPadding = 20000});
        root->add(many);
        flush(window);
        require(window.focus_element(*many) && many->open(), "The long menu did not open");
        roomy(*many->popup_window(), many->popup(), 20000, "The space pushed the rows out of a long menu");
        many->close();

        // The window loses the focus while a menu shows. A handler of that can replace the menu or release it.
        std::function<void()> act;
        const auto left = window.on_focus_changed([&](bool focused) {
            if (!focused) { if (const auto once = std::exchange(act, {})) { once(); } }
        });
        require(window.focus_element(*source), "The source did not take the focus back");
        act = [&] { menu.close(); require(menu.show(window, {30, 40}), "The menu did not show again"); };
        require(menu.show(window, *source, ContextMenuEvent{{0, 32}, true}) && menu.is_open() && !menu.list().current(),
            "A menu that was shown again from a handler got the first row of the one before");
        menu.close();
        auto brief = std::make_unique<ui::ContextMenu>(L"Brief", items, 20.f, 200.f, 120.f);
        require(window.focus_element(*source), "The source did not take the focus back");
        act = [&] { brief.reset(); };
        require(!brief->show(window, {10, 20}) && !brief, "A menu that a handler released still showed");
        flush(window);
        // Showing a menu again drops the rows it had, and the content of one can release the menu.
        struct Last final : Element {
            std::function<void()> gone;
            ~Last() override { if (gone) { gone(); } }
        };
        ui::Items drawn{2, [](std::size_t) { return std::wstring{L"Row"}; }};
        std::function<void()> gone;
        drawn.content = [&](std::size_t i) {
            auto content = std::make_shared<Last>();
            content->set_preferred_size({40, 20});
            if (i == 0) { content->gone = std::exchange(gone, {}); }
            return content;
        };
        gone = [&] { brief.reset(); };
        brief = std::make_unique<ui::ContextMenu>(L"Brief", drawn, 20.f, 200.f, 120.f);
        require(brief->show(window, {10, 20}), "The menu with drawn rows did not show");
        flush(*brief->popup_window());
        brief->close();
        require(!brief->show(window, {10, 20}) && !brief, "A menu that a row released still showed");
        flush(window);
        // The same content can close the menu, which must not open after that.
        brief = std::make_unique<ui::ContextMenu>(L"Brief", drawn, 20.f, 200.f, 120.f);
        gone = [&] { brief->close(); };
        require(brief->show(window, {10, 20}), "The menu with drawn rows did not show again");
        flush(*brief->popup_window());
        require(!brief->show(window, {30, 40}) && !brief->is_open(), "A menu that a row closed opened after that");
        require(brief->show(window, {10, 20}), "A closed menu did not show any more");
        brief.reset();
        flush(window);
        // A menu moves to another window. Closing it there activates the first, whose handler releases it.
        ElementWindow another(app, L"Another owner", 160, 120, std::make_shared<Element>());
        another.show(SW_SHOWNORMAL);
        brief = std::make_unique<ui::ContextMenu>(L"Brief", items, 20.f, 200.f, 120.f);
        require(window.focus_element(*source) && brief->show(window, {10, 20}), "The menu to move did not show");
        const auto back = window.on_focus_changed([&](bool focused) { if (focused) { brief.reset(); } });
        require(!brief->show(another, {10, 20}) && !brief, "A menu that was released while it moved still showed");
        flush(window);

        // Replacing a menu List's items while a menu press holds native capture can trigger
        // WM_CAPTURECHANGED synchronously: removing a sole-owned List or replacing its items
        // reentrantly inside WM_CAPTURECHANGED must keep the List alive through capture-loss
        // and prevent the outer assignment from touching freed memory or clobbering the inner model.
        struct CaptureMenuWindow final : ElementWindow {
            using ElementWindow::ElementWindow;
            std::function<void()> onCaptureChanged;
            std::optional<LRESULT> on_message(UINT msg, WPARAM w, LPARAM l) override {
                if (msg == WM_CAPTURECHANGED && onCaptureChanged) {
                    if (auto once = std::exchange(onCaptureChanged, {})) { once(); }
                }
                return ElementWindow::on_message(msg, w, l);
            }
        };
        enum class CapCase { removeList, reentrantSet, reentrantReplace, reentrantRowHeight };
        for (const auto mode : {CapCase::removeList, CapCase::reentrantSet, CapCase::reentrantReplace, CapCase::reentrantRowHeight}) {
            auto hostRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            auto menuList = std::make_shared<ui::List>(L"CapMenu", ui::Items::strings({L"Alpha", L"Beta"}),
                24.f, 96.f, ui::ListRole::menu);
            auto* rawList = menuList.get();
            std::weak_ptr<ui::List> weakList = menuList;
            hostRoot->add(std::move(menuList));
            CaptureMenuWindow capWin(app, L"CaptureMenu", 160, 120, hostRoot);
            capWin.show(SW_SHOWNORMAL);
            flush(capWin);
            const auto pressPt = MAKELPARAM(std::lround(20 * capWin.scale()), std::lround(12 * capWin.scale()));
            SendMessageW(capWin.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pressPt);
            require(capWin.pointer_captured() && rawList->selected() == 0, "Menu row press did not capture and select row 0");
            std::vector<ui::List::Index> notifications;
            auto watchSel = rawList->on_selection([&](ui::List::Index i) { notifications.push_back(i); });
            bool fired{}, aliveDuring{};
            capWin.onCaptureChanged = [&] {
                fired = true;
                switch (mode) {
                case CapCase::removeList:
                    if (const auto live = weakList.lock(); live && live->parent() == hostRoot.get()) {
                        hostRoot->remove(*live);
                    }
                    aliveDuring = !weakList.expired();
                    break;
                case CapCase::reentrantSet:
                    rawList->set_items(ui::Items::strings({L"Inner"}));
                    break;
                case CapCase::reentrantReplace:
                    rawList->replace_items(ui::Items::strings({L"Inner"}), 0);
                    break;
                case CapCase::reentrantRowHeight:
                    rawList->set_default_row_height(40.f);
                    break;
                }
            };
            auto replacement = ui::Items::strings({L"Outer A", L"", L"Outer C"});
            if (mode == CapCase::reentrantRowHeight) {
                replacement.separator = [](std::size_t i) { return i == 1; };
            }
            rawList->set_items(std::move(replacement));
            if (mode == CapCase::removeList) {
                require(fired && aliveDuring && weakList.expired() && notifications.empty(),
                    "Removing a sole-owned menu List during WM_CAPTURECHANGED freed it early, kept it alive, or emitted stale selection");
            } else if (mode == CapCase::reentrantSet) {
                require(fired && rawList->items().count == 1 && rawList->items().label(0) == L"Inner" &&
                    notifications == std::vector<ui::List::Index>{std::nullopt},
                    "Outer set_items clobbered or double-notified after reentrant set_items in WM_CAPTURECHANGED");
            } else if (mode == CapCase::reentrantReplace) {
                require(fired && rawList->items().count == 1 && rawList->items().label(0) == L"Inner" &&
                    rawList->selected() == 0 && notifications.empty(),
                    "Outer set_items clobbered or emitted stale empty selection after reentrant replace_items in WM_CAPTURECHANGED");
            } else {
                flush(capWin);
                // Row 0 = updated 40 DIP, row 1 = 9 DIP separator -> row 2 starts at 49 DIP
                // (would be 33 DIP if cached Heights kept the stale 24 DIP row height).
                require(fired && rawList->items().count == 3 && rawList->row_bounds(2).y == 49.f &&
                    notifications == std::vector<ui::List::Index>{std::nullopt},
                    "Outer set_items kept stale cached Heights after set_default_row_height in WM_CAPTURECHANGED");
            }
        }

        // ContextMenu honors Items::staysOpen for rows that toggle in place and still closes
        // before emitting on_activate for ordinary rows (handling reentrancy inside staysOpen).
        {
            bool wrapLines{};
            std::vector<std::size_t> stayed;
            auto toggleItems = ui::Items::strings({L"Word wrap", L"Copy"});
            toggleItems.checked = [&](std::size_t i) -> std::optional<bool> {
                return i == 0 ? std::optional<bool>{wrapLines} : std::nullopt;
            };
            toggleItems.staysOpen = [](std::size_t i) { return i == 0; };
            ui::ContextMenu toggleMenu(L"Options", toggleItems, 24.f, 120.f, 140.f);
            auto watchToggle = toggleMenu.on_activate([&](std::size_t i) {
                stayed.push_back(i);
                if (i == 0) {
                    require(toggleMenu.is_open(), "ContextMenu closed before emitting staysOpen row");
                    wrapLines = !wrapLines;
                } else {
                    require(!toggleMenu.is_open(), "ContextMenu stayed open for an ordinary row");
                }
            });
            require(toggleMenu.show(window, {10, 20}) && toggleMenu.is_open(), "Show staysOpen ContextMenu");
            auto* tPopup = toggleMenu.popup_window();
            const auto clickRow = [&](std::size_t row) {
                const auto p = MAKELPARAM(std::lround(20 * tPopup->scale()),
                    std::lround((row * 24 + 12) * tPopup->scale()));
                SendMessageW(tPopup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, p);
                SendMessageW(tPopup->hwnd(), WM_LBUTTONUP, 0, p);
            };
            clickRow(0);
            require(toggleMenu.is_open() && wrapLines && stayed == std::vector<std::size_t>{0},
                "ContextMenu did not stay open or toggle state for staysOpen row");
            SendMessageW(tPopup->hwnd(), WM_KEYDOWN, VK_RETURN, 0);
            require(toggleMenu.is_open() && !wrapLines && stayed == std::vector<std::size_t>{0, 0},
                "Enter on a staysOpen ContextMenu row closed the menu or missed toggling back");
            clickRow(1);
            require(!toggleMenu.is_open() && stayed == std::vector<std::size_t>{0, 0, 1},
                "Ordinary ContextMenu row did not close and activate");

            // Releasing the ContextMenu inside staysOpen must not touch freed state, emit,
            // run the row's command, or query checked state afterward.
            std::unique_ptr<ui::ContextMenu> doomed;
            bool emittedAfterDelete{}, commandRanAfterDelete{}, checkedAfterDelete{};
            auto doomedCmd = std::make_shared<ui::Command>([&] { commandRanAfterDelete = true; });
            auto dItems = ui::Items::strings({L"Self"});
            dItems.command = [&](std::size_t) { return doomedCmd; };
            dItems.checked = [&](std::size_t) -> std::optional<bool> {
                if (!doomed) { checkedAfterDelete = true; }
                return false;
            };
            dItems.staysOpen = [&](std::size_t) { doomed.reset(); return true; };
            doomed = std::make_unique<ui::ContextMenu>(L"Doomed", std::move(dItems), 24.f, 120.f, 140.f);
            auto watchDoomed = doomed->on_activate([&](std::size_t) { emittedAfterDelete = true; });
            require(doomed->show(window, {10, 20}), "Show doomed ContextMenu");
            auto* dPopup = doomed->popup_window();
            const auto dp = MAKELPARAM(std::lround(20 * dPopup->scale()), std::lround(12 * dPopup->scale()));
            SendMessageW(dPopup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, dp);
            SendMessageW(dPopup->hwnd(), WM_LBUTTONUP, 0, dp);
            require(!doomed && !emittedAfterDelete && !commandRanAfterDelete && !checkedAfterDelete,
                "ContextMenu continued activation, command, or checked refresh after staysOpen destroyed it");

            // Freeing an ordinary ContextMenu from on_closed or on_activate must still run its row's command
            // (and must not query checked state afterward).
            for (const bool inClosed : {true, false}) {
                std::unique_ptr<ui::ContextMenu> ephemeral;
                int cmdRuns{};
                bool checkedAfter{};
                auto cmd = std::make_shared<ui::Command>([&] { ++cmdRuns; });
                auto eItems = ui::Items::strings({L"Run"});
                eItems.command = [&](std::size_t) { return cmd; };
                eItems.checked = [&](std::size_t) -> std::optional<bool> {
                    if (!ephemeral) { checkedAfter = true; }
                    return false;
                };
                ephemeral = std::make_unique<ui::ContextMenu>(L"Ephemeral", std::move(eItems), 24.f, 120.f, 140.f);
                auto watchClose = ephemeral->on_closed([&](PopupWindow::CloseReason) {
                    if (inClosed) { ephemeral.reset(); }
                });
                auto watchAct = ephemeral->on_activate([&](std::size_t) {
                    if (!inClosed) { ephemeral.reset(); }
                });
                require(ephemeral->show(window, {10, 20}), "Show ephemeral ContextMenu");
                auto* ePopup = ephemeral->popup_window();
                const auto ep = MAKELPARAM(std::lround(20 * ePopup->scale()), std::lround(12 * ePopup->scale()));
                SendMessageW(ePopup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, ep);
                SendMessageW(ePopup->hwnd(), WM_LBUTTONUP, 0, ep);
                require(!ephemeral && cmdRuns == 1 && !checkedAfter,
                    "Freeing ContextMenu in on_closed or on_activate dropped its command or queried checked afterward");
            }

            // Destroying a staysOpen ContextMenu inside post-activation refresh() must stop before
            // consulting accelerator or checked callbacks on the destroyed menu.
            {
                std::unique_ptr<ui::ContextMenu> refreshDoomed;
                bool activatedOnce{}, accelAfterDelete{}, checkedAfterRefreshDelete{};
                ui::Items rItems;
                rItems.count = 1;
                rItems.label = [&](std::size_t) {
                    if (activatedOnce) { refreshDoomed.reset(); }
                    return std::wstring{L"Toggle"};
                };
                rItems.accelerator = [&](std::size_t) {
                    if (!refreshDoomed) { accelAfterDelete = true; }
                    return std::wstring{L"Ctrl+T"};
                };
                rItems.checked = [&](std::size_t) -> std::optional<bool> {
                    if (!refreshDoomed) { checkedAfterRefreshDelete = true; }
                    return activatedOnce;
                };
                rItems.staysOpen = [](std::size_t) { return true; };
                refreshDoomed = std::make_unique<ui::ContextMenu>(L"RefreshDoomed", std::move(rItems), 24.f, 120.f, 140.f);
                auto watchRef = refreshDoomed->on_activate([&](std::size_t) { activatedOnce = true; });
                require(refreshDoomed->show(window, {10, 20}), "Show refresh-doomed ContextMenu");
                auto* rPopup = refreshDoomed->popup_window();
                const auto rp = MAKELPARAM(std::lround(20 * rPopup->scale()), std::lround(12 * rPopup->scale()));
                SendMessageW(rPopup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, rp);
                SendMessageW(rPopup->hwnd(), WM_LBUTTONUP, 0, rp);
                require(!refreshDoomed && !accelAfterDelete && !checkedAfterRefreshDelete,
                    "List::refresh continued querying accelerator or checked after label destroyed ContextMenu");
            }

            // Destroying the ContextMenu inside Items::selectable during mouse-up (either move_to's
            // first call or change_row's second call) must abort before querying command, emitting
            // on_activate, executing the command, or querying checked state.
            for (const int killOn : {1, 2}) {
                std::unique_ptr<ui::ContextMenu> selectDoomed;
                bool armed{}, cmdQueriedAfter{}, emittedAfter{}, cmdRanAfter{}, checkedAfter{};
                int armedCalls{};
                auto sCmd = std::make_shared<ui::Command>([&] { cmdRanAfter = true; });
                auto sItems = ui::Items::strings({L"KillInSelectable"});
                sItems.command = [&](std::size_t) -> std::shared_ptr<ui::Command> {
                    if (!selectDoomed) { cmdQueriedAfter = true; }
                    return sCmd;
                };
                sItems.checked = [&](std::size_t) -> std::optional<bool> {
                    if (!selectDoomed) { checkedAfter = true; }
                    return false;
                };
                sItems.selectable = [&](std::size_t) {
                    if (armed && ++armedCalls == killOn) { selectDoomed.reset(); }
                    return true;
                };
                selectDoomed = std::make_unique<ui::ContextMenu>(L"SelectDoomed", std::move(sItems), 24.f, 120.f, 160.f);
                auto watchSel = selectDoomed->on_activate([&](std::size_t) { emittedAfter = true; });
                require(selectDoomed->show(window, {10, 20}), "Show selectable-doomed ContextMenu");
                auto* sPopup = selectDoomed->popup_window();
                const auto sp = MAKELPARAM(std::lround(20 * sPopup->scale()), std::lround(12 * sPopup->scale()));
                SendMessageW(sPopup->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, sp);
                armed = true;
                SendMessageW(sPopup->hwnd(), WM_LBUTTONUP, 0, sp);
                require(!selectDoomed && armedCalls >= killOn && !cmdQueriedAfter &&
                        !emittedAfter && !cmdRanAfter && !checkedAfter,
                    "Destroying ContextMenu inside selectable during mouse-up still queried command or continued");
            }
        }
    }
    app.close();
    return 0;
}

// A separator row draws a line in the border color across its middle, or through its renderer.
int separator_drawing(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    ui::StyleTokens theme;
    theme.border = 0xc03020;
    auto scope = std::make_shared<ui::StyleScope>(theme, ElementLayout{ElementLayout::Kind::stack});
    auto items = ui::Items::strings({L"Reply", L"", L"Delete"});
    items.separator = [](std::size_t i) { return i == 1; };
    auto list = std::make_shared<ui::List>(L"Actions", items, 32, 100);
    scope->add(list);
    ElementWindow window(app, L"Separators", 200, 120, scope);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    auto pixel = [&](float x, float y) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(x * window.scale()),
                                      LONG(y * window.scale()));
    };
    // The separator spans 32 to 41; its line is the DIP at 36.
    require(testing::matches(pixel(100, 36.5f), 0xc03020), "The separator's line was not drawn in the border color");
    list->set_separator_renderer([](ScopedSurfaceDraw& d, std::size_t, layout::Size size, const ui::StyleTokens&) {
        d.context()->FillRectangle({0, 0, size.width, size.height}, d.solid_brush(0x204060));
    });
    flush(window);
    require(testing::matches(pixel(100, 33), 0x204060), "The separator renderer did not draw the separator");
    return 0;
}
// A checked row's renderer gets State::checked, and State::selected only while it is highlighted.
int menu_states(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    auto items = ui::Items::strings({L"Reply", L"Wrap lines"});
    items.checked = [](std::size_t i) { return i == 1 ? std::optional<bool>{true} : std::nullopt; };
    auto list = std::make_shared<ui::List>(L"View", items, 32, 100);
    std::map<std::size_t, ui::State> states;
    list->set_row_renderer([&](ScopedSurfaceDraw&, std::size_t i, std::wstring_view, layout::Size, ui::State s, const ui::StyleTokens&) {
        states[i] = s;
    });
    ElementWindow window(app, L"Menu states", 200, 120, list);
    window.show(SW_SHOWNOACTIVATE);
    list->select(0);
    flush(window);
    require(states.contains(1) && states[1].checked && !states[1].selected, "A checked row was painted as selected");
    require(states.contains(0) && states[0].selected && !states[0].checked, "The selected row was painted as checked");
    list->select(1);
    states.clear();
    flush(window);
    require(states[1].checked && states[1].selected, "A checked, selected row lost either state");
    return 0;
}
// Shortcuts on plain keys leave the controls theirs, and an open dropdown all of them.
int shortcuts(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto button = std::make_shared<ui::Button>(L"Play", [] {});
        auto slider = std::make_shared<ui::Slider>(L"Volume", 0, 10, 10);
        auto list = std::make_shared<ui::List>(L"Files", ui::Items::strings({L"Alpha", L"Mike", L"Zulu"}), 20, 60);
        auto dropdown = std::make_shared<ui::Dropdown>(L"Speed", ui::Items::strings({L"Fast", L"Medium", L"Slow"}), 20, 60);
        for (const std::shared_ptr<Element>& each : {std::shared_ptr<Element>(button), std::shared_ptr<Element>(slider),
                 std::shared_ptr<Element>(list), std::shared_ptr<Element>(dropdown)}) { root->add(each); }
        ElementWindow window(app, L"Shortcuts", 240, 260, root);
        window.show(SW_SHOWNORMAL);
        flush(window);
        std::vector<unsigned> seen;
        const auto connection = window.on_key_unhandled([&](const KeyEvent& e) { seen.push_back(e.key); return e.key == 'M'; });
        const auto press = [&](std::initializer_list<unsigned> keys) {
            seen.clear();
            for (const auto key : keys) {
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, key,
                    1 | static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16));
            }
            PostQuitMessage(0);
            app.run();
            return seen;
        };
        using Keys = std::vector<unsigned>;
        window.focus_element(*button);
        require(press({VK_SPACE, VK_RETURN, VK_LEFT, 'M'}) == Keys{VK_LEFT, 'M'}, "A shortcut took a key of the button");
        window.focus_element(*slider);
        require(press({VK_UP, VK_END, VK_SPACE}) == Keys{VK_SPACE} && slider->value() == 10, "A shortcut took a key of the slider at its end");
        window.focus_element(*list);
        require(press({VK_HOME, VK_UP, 'M'}) == Keys{'M'} && list->selected() == 0, "A shortcut took a key of the list, or its letter searched");
        require(press({'Z'}) == Keys{'Z'} && list->selected() == 2, "A letter without a shortcut did not search the list");
        list->set_items(ui::Items::strings({L"Alpha"}));
        require(press({VK_SPACE, VK_RETURN}).empty() && !list->current(), "A shortcut took a key to choose from a list without a current row");
        window.focus_element(*dropdown);
        require(dropdown->open(), "The dropdown did not open");
        require(press({VK_DOWN, VK_LEFT, 'S', VK_F5, VK_VOLUME_MUTE}) == Keys{VK_F5, VK_VOLUME_MUTE} && dropdown->expanded(), "A shortcut took a key from an open dropdown");
        require(dropdown->popup().selected() == 2, "A letter did not search the open dropdown");
        require(press({VK_ESCAPE}).empty() && !dropdown->expanded(), "Escape did not just close the dropdown");
        require(press({VK_ESCAPE}) == Keys{VK_ESCAPE}, "A closed dropdown kept Escape");
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

// What draws above the content of a row shows the row's state, whatever the content paints.
int row_overlay(const testing::Options& options) {
    testing::reset_keyboard();
    Application app(options.warp);
    namespace ui = composia::controls;
    struct Cover final : Element {
        void paint(ScopedSurfaceDraw& draw) override {
            draw.context()->FillRectangle({0, 0, bounds().width, bounds().height}, draw.solid_brush(0x204060));
        }
    };
    auto items = ui::Items::strings({L"One", L"", L"Three"});
    items.separator = [](std::size_t i) { return i == 1; };
    items.content = [](std::size_t) { return std::make_shared<Cover>(); };
    const ui::List::RowRenderer row = [](ScopedSurfaceDraw& draw, std::size_t, std::wstring_view, layout::Size size, ui::State,
                                         const ui::StyleTokens&) {
        draw.context()->FillRectangle({0, 0, size.width, size.height}, draw.solid_brush(0x802020));
    };
    std::vector<std::size_t> drawn;
    const ui::List::RowRenderer cue = [&](ScopedSurfaceDraw& draw, std::size_t i, std::wstring_view, layout::Size size, ui::State s,
                                          const ui::StyleTokens& t) {
        drawn.push_back(i);
        if (s.focusVisible) { draw.context()->FillRectangle({0, size.height - 6, size.width, size.height}, draw.solid_brush(t.focus)); }
    };
    auto list = std::make_shared<ui::List>(L"Rows", items, 40, 100);
    list->set_tokens(ui::StyleTokens{.focus = 0x20c040});
    list->set_row_renderer(row, cue);
    ElementWindow window(app, L"Row overlay", 200, 100, list);
    window.show(SW_SHOWNORMAL);
    flush(window);
    require(drawn == std::vector<std::size_t>{0, 2}, "The overlay of the rows did not draw each row once, without the separator");
    require(window.focus_element(*list), "The list did not take the focus");
    const auto pixel = [&](float y) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(100 * window.scale()), LONG(y * window.scale()));
    };
    const auto press = [&](WPARAM key) { SendMessageW(window.hwnd(), WM_KEYDOWN, key, 0); flush(window); };
    press(VK_HOME);
    require(testing::matches(pixel(20), 0x204060) && testing::matches(pixel(37), 0x20c040), "The content of a row covered its focus cue");
    press(VK_DOWN);
    const float third = 40 + ui::List::separatorHeight;
    require(testing::matches(pixel(37), 0x204060) && testing::matches(pixel(third + 37), 0x20c040), "The focus cue did not follow the current row");
    list->set_row_renderer(row);
    flush(window);
    require(testing::matches(pixel(third + 37), 0x204060), "A new row renderer left the overlay of the old one");

    // The popups hand both on to their lists.
    const auto overlaid = [&](auto& popup, PopupWindow* shown) {
        drawn.clear();
        popup.set_row_renderer(row, cue);
        flush(*shown);
        return drawn == std::vector<std::size_t>{0, 2};
    };
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto field = std::make_shared<ui::Dropdown>(L"Mode", items);
    auto editor = std::make_shared<TextBox>(TextBox::Options{.name = L"City"});
    root->add(field);
    root->add(editor);
    ElementWindow owner(app, L"Row overlay of popups", 240, 120, root);
    owner.show(SW_SHOWNORMAL);
    flush(owner);
    require(field->open() && overlaid(*field, field->popup_window()), "A dropdown did not draw above the content of its rows");
    field->close();
    ui::ContextMenu menu(L"Actions", items);
    require(menu.show(owner, {20, 20}) && overlaid(menu, menu.popup_window()), "A menu did not draw above the content of its rows");
    menu.close();
    ui::AutoSuggest::Reply reply;
    ui::AutoSuggest suggest(owner, editor, [&](std::wstring, ui::AutoSuggest::Reply answer) { reply = std::move(answer); });
    require(owner.focus_element(*editor), "The editor did not take the focus");
    editor->replace_selection(L"B");
    require(pump_until([&] { return !!reply; }), "An edit did not ask for suggestions");
    reply({L"Bern", L"Bonn"});
    drawn.clear();
    suggest.set_row_renderer(row, cue);
    flush(*suggest.popup_window());
    require(drawn == std::vector<std::size_t>{0, 1}, "Suggestions did not draw above their rows");
    return 0;
}
// The scrollbar draws over the content at the right edge, wider under the pointer, or through
// a renderer that receives its track, thumb and state.
int scrollbar(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    auto view = std::make_shared<ui::ScrollView>(L"Messages", layout::Axis::vertical, 100);
    auto content = std::make_shared<ui::Button>(L"Content", [] {});
    content->set_preferred_size({200, 400});
    content->set_renderer([](ScopedSurfaceDraw& d, const ui::Control& c, ui::State, const ui::StyleTokens&) {
        d.context()->FillRectangle({0, 0, c.bounds().width, c.bounds().height}, d.solid_brush(0x204060));
    });
    view->set_content(content);
    ElementWindow window(app, L"Scrollbar", 200, 100, view);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    auto pixel = [&](float x, float y) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(x * window.scale()),
                                      LONG(y * window.scale()));
    };
    require(testing::matches(pixel(195, 14), 0x204060), "The idle scrollbar was drawn wide");
    SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(LONG(195 * window.scale()), LONG(14 * window.scale())));
    flush(window);
    require(!testing::matches(pixel(195, 14), 0x204060), "The hovered scrollbar did not draw over the content");

    std::optional<ui::ScrollView::Scrollbar> drawn;
    view->set_scrollbar_renderer([&](ScopedSurfaceDraw& d, const ui::ScrollView&, const ui::ScrollView::Scrollbar& bar,
                                     const ui::StyleTokens&) {
        drawn = bar;
        const auto t = bar.thumb;
        d.context()->FillRectangle({t.x, t.y, t.x + t.width, t.y + t.height}, d.solid_brush(0xc03020));
    });
    flush(window);
    // The thumb shows 100 of 400 DIPs of a 96 DIP track: 24 DIPs, from 2 DIPs down.
    require(drawn && drawn->hovered && !drawn->dragging && drawn->thumb.y == 2 && drawn->thumb.height == 24 &&
        drawn->track.height == 96 && testing::matches(pixel(195, 14), 0xc03020), "The scrollbar renderer did not draw the thumb");
    view->set_scroll_offset(300);
    flush(window);
    require(drawn->thumb.y == 74 && testing::matches(pixel(195, 86), 0xc03020), "The thumb did not follow the scroll offset");

    auto& tree = window.elements();
    tree.pointer({PointerEvent::Kind::down, {195, 86}, PointerEvent::Button::left});
    tree.pointer({PointerEvent::Kind::move, {40, 86}});
    flush(window);
    require(drawn->dragging, "The thumb did not capture the drag");
    content->set_preferred_size({200, 80});
    flush(window);
    tree.pointer({PointerEvent::Kind::up, {40, 86}, PointerEvent::Button::left});
    drawn.reset();
    content->set_preferred_size({200, 400});
    flush(window);
    require(drawn && !drawn->hovered && !drawn->dragging, "The returning thumb still looked hovered over the content");

    for (bool cancel : {false, true}) {
        view->set_scroll_offset(0);
        flush(window);
        tree.pointer({PointerEvent::Kind::move, {195, 14}});
        tree.pointer({PointerEvent::Kind::down, {195, 14}, PointerEvent::Button::left});
        tree.pointer({PointerEvent::Kind::move, {195, 150}});
        flush(window);
        require(drawn->dragging && !view->hovered(), "Expected a drag outside the view");
        if (cancel) { SendMessageW(window.hwnd(), WM_CANCELMODE, 0, 0); }
        else { tree.pointer({PointerEvent::Kind::up, {195, 150}, PointerEvent::Button::left}); }
        flush(window);
        require(!drawn->dragging && !drawn->hovered, "A drag ending outside left the thumb hovered");
    }
    // A viewport cue belongs above opaque content even when there is no thumb.
    view->set_tokens(ui::StyleTokens{.focus = 0x20c040});
    view->set_scroll_offset(0);
    content->set_preferred_size({200, 80});
    tree.focus(view.get());
    SendMessageW(window.hwnd(), WM_KEYDOWN, VK_SHIFT, 0);
    drawn.reset();
    view->set_overlay_renderer([](ScopedSurfaceDraw& d, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
        if (s.focusVisible) { d.context()->FillRectangle({0, 0, c.bounds().width, 6}, d.solid_brush(t.focus)); }
    });
    flush(window);
    require(view->focus_visible(), "The view did not receive keyboard focus");
    require(!drawn && testing::matches(pixel(40, 3), 0x20c040), "Fitting content covered the viewport cue");
    view->set_scrollbar(false);
    content->set_preferred_size({200, 400});
    flush(window);
    require(!drawn && testing::matches(pixel(40, 3), 0x20c040), "Hiding the scrollbar hid the viewport cue");
    view->set_scrollbar(true);
    flush(window);
    require(drawn && testing::matches(pixel(197, 3), 0x20c040) && testing::matches(pixel(197, 14), 0xc03020),
            "The viewport cue and thumb did not paint in order");
    tree.focus(nullptr);
    flush(window);
    require(testing::matches(pixel(40, 3), 0x204060), "Losing focus left the viewport cue behind");
    tree.focus(view.get());
    flush(window);
    require(testing::matches(pixel(40, 3), 0x20c040), "The viewport cue did not return with focus");
    view->set_overlay_renderer({});
    flush(window);
    require(testing::matches(pixel(40, 3), 0x204060), "Clearing the viewport cue did not repaint the content");
    return 0;
}
int overlay(const testing::Options& options) {
    Application app(options.warp);
    namespace ui = composia::controls;
    auto list = std::make_shared<ui::List>(L"Folders",
        ui::Items{10, [](std::size_t i) { return L"Row " + std::to_wstring(i); }}, 24, 72);
    const auto layer = app.compositor().CreateContainerVisual();
    auto overlay = std::make_shared<HostedVisual>(layer);
    list->set_overlay(overlay);
    ElementWindow window(app, L"List overlay", 200, 72, list);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    const auto frame = layer.Parent();
    require(frame && frame.IsVisible() && frame.Size().y == 240 && frame.Offset().y == 0, "The overlay did not span the rows");
    auto other = std::make_shared<HostedVisual>(app.compositor().CreateContainerVisual());
    ElementTree foreign(other);
    require(testing::throws<std::invalid_argument>([&] { list->set_overlay(other); }) &&
        overlay->parent() && frame.IsVisible() && &foreign.root() == other.get(),
        "Rejecting an attached overlay displaced the existing one");
    list->set_overlay(overlay);
    overlay.reset();
    const auto third = list->row_bounds(3);
    require(third.y == 72 && third.height == 24 && third.width == list->bounds().width, "row_bounds");
    list->set_scroll_offset(48);
    flush(window);
    const auto clip = frame.Clip().as<composition::InsetClip>();
    require(frame.Offset().y == -48 && clip.TopInset() == 48 && list->row_bounds(3).y == 72,
        "The overlay did not scroll with the rows");
    // Row 3 now starts 24 DIPs down; a press there goes through the overlay to it.
    const auto px = [&](float dips) { return static_cast<LONG>(std::lround(dips * window.scale())); };
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(px(10), px(30)));
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(px(10), px(30)));
    flush(window);
    require(list->selected() == 3, "The overlay took a press meant for a row");
    list->set_items({1'000'000, [](std::size_t i) { return std::to_wstring(i); }});
    list->set_scroll_offset(21'600'000);
    flush(window);
    require(layer.Parent() == frame && frame.Offset().y == -21'600'000 && list->row_bounds(900001).y == 21'600'024,
        "Rebasing moved the overlay out of document coordinates");
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(px(10), px(30)));
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(px(10), px(30)));
    flush(window);
    require(list->selected() == 900001, "A deep press did not pass through the overlay");
    const auto scroll = automation_peer(*list).query<IScrollProvider>();
    THROW_IF_FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 93.75));
    const auto offset = list->scroll_limit() * 15 / 16;
    require(list->scroll_offset() == offset, "Automation rounded a deep scroll position");
    THROW_IF_FAILED(scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_SmallIncrement));
    require(list->scroll_offset() == offset + 16, "Automation lost the fractional part of a scroll");
    THROW_IF_FAILED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 0));
    flush(window);
    require(frame.Offset().y == 0, "The overlay kept the old origin after returning to the top");
    list->set_overlay(nullptr);
    flush(window);
    require(!layer.Parent(), "Removing the overlay left it in the window");
    require(testing::throws<std::invalid_argument>([&] { list->set_overlay(other); }),
        "An empty list overlay accepted another tree's root");
    list->set_overlay(nullptr);
    return 0;
}
int live_rows(const testing::Options& options) {
    namespace ui = composia::controls;
    using namespace std::chrono_literals;
    Application app(options.warp);
    auto bar = app.compositor().CreateSpriteVisual();
    bar.Size({20, 3});
    bar.Brush(app.compositor().CreateColorBrush({255, 255, 255, 255}));
    auto items = ui::Items::strings({L"Parent", L"First child", L"Second child", L"Next"});
    items.content = [&](std::size_t row) -> std::shared_ptr<Element> {
        return row == 3 ? std::make_shared<HostedVisual>(bar) : nullptr;
    };
    auto list = std::make_shared<ui::List>(L"Rows", items, 40, 200);
    list->set_row_renderer([](ScopedSurfaceDraw& draw, std::size_t row, std::wstring_view, layout::Size size,
                              ui::State, const ui::StyleTokens&) {
        draw.context()->FillRectangle({0, 0, size.width, size.height}, draw.solid_brush(row == 3 ? 0x408020 : 0x202040));
    });
    ElementWindow window(app, L"Live rows", 240, 220, list);
    window.show(SW_SHOWNOACTIVATE);
    flush(window);
    bool finished{};
    list->animate_rows({1, 3}, false, 800ms, [&](bool done) { finished = done; });
    require(pump_until([&] {
        app.commit();
        const float y = list->row_bounds(3).y;
        return y > 45 && y < 110;
    }), "No intermediate live row position");
    flush(window);
    const auto y = list->row_bounds(3).y;
    require(!finished && bar.Parent() && std::abs(bar.Parent().Offset().y - y) < 0.05f, "Hosted visual left its moving row");
    const auto pixel = [&](float at) {
        return testing::surface_pixel(app, window.composition_target().surface(), LONG(30 * window.scale()), LONG(at * window.scale()));
    };
    require(testing::matches(pixel(y + 2), 0x408020) && testing::matches(pixel(y - 2), 0x202040),
        "Painted rows did not meet at the live boundary");
    require(list->index_at({30, y + 2}) == 3 && list->index_at({30, y - 2}) != 3, "Input missed the moving row");
    list->animate_rows({1, 3}, true, 800ms, [&](bool done) { finished = done; });
    require(list->row_bounds(3).y == y, "Reversal jumped");
    require(pump_until([&] { app.commit(); return finished; }) && list->row_bounds(3).y == 120, "Reversal did not reopen");
    return 0;
}
int fixture(const testing::Options& options) {
    Application app(options.warp);
    playback::Playback panel(app);
    ElementWindow window(app, L"Composia accessibility test", 344, 184, panel.root);
    window.show(SW_SHOWNOACTIVATE);
    require(panel.output->open(), "Could not open playback choices");
    return app.run();
}
}
int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"interaction", interaction}, {"fixture", fixture}, {"tokens", tokens}, {"scrollbar-drawing", scrollbar},
        {"separator-drawing", separator_drawing}, {"menu-states", menu_states}, {"row-overlay", row_overlay},
        {"dropdown-window", dropdown_window}, {"menu-window", menu_window}, {"context-menu", context_menu}, {"menu-below", menu_below}, {"menu-measure", menu_measure}, {"shortcuts", shortcuts},
        {"auto-suggest", auto_suggest}, {"caption-button", caption_button},
        {"overlay", overlay}, {"live-rows", live_rows}, {"selection-providers", selection_providers}, {"row-drag", row_drag}});
}
