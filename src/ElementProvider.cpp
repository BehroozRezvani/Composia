#include "ElementAutomation.hpp"
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>

namespace composia {
namespace {
HRESULT string_value(std::wstring_view text, VARIANT* out) {
    out->bstrVal = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
    if (!out->bstrVal) {
        return E_OUTOFMEMORY;
    }
    out->vt = VT_BSTR;
    return S_OK;
}
VARIANT boolean(bool b) {
    VARIANT v{};
    v.vt = VT_BOOL;
    v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
    return v;
}
VARIANT number(double d) {
    VARIANT v{};
    v.vt = VT_R8;
    v.dblVal = d;
    return v;
}
HRESULT rectangle(const UiaRect& rect, VARIANT* out) noexcept {
    auto* array = SafeArrayCreateVector(VT_R8, 0, 4);
    if (!array) { return E_OUTOFMEMORY; }
    auto p = static_cast<double*>(array->pvData);
    p[0] = rect.left;
    p[1] = rect.top;
    p[2] = rect.width;
    p[3] = rect.height;
    out->vt = VT_ARRAY | VT_R8;
    out->parray = array;
    return S_OK;
}
using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
HRESULT provider_array(const std::vector<wil::com_ptr<IRawElementProviderSimple>>& providers, SAFEARRAY** out) {
    Array array{SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(providers.size()))};
    if (!array) {
        return E_OUTOFMEMORY;
    }
    for (LONG i = 0; i < static_cast<LONG>(providers.size()); ++i) {
        RETURN_IF_FAILED(SafeArrayPutElement(array.get(), &i, providers[i].get()));
    }
    *out = array.release();
    return S_OK;
}
}

ElementProvider::ElementProvider(Element& e, ElementWindow& w) : element(&e), window(w) {
    static std::atomic<LONG> next{};
    id = --next; // Native Rich Edit site IDs use the positive range.
    last = metrics();
}
ElementProvider::WindowMetrics::WindowMetrics(const ElementWindow& window)
    : scale(window.scale()), visible(IsWindowVisible(window.hwnd()) != FALSE), enabled(window.enabled()) {
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(window.hwnd(), &origin));
}
ElementProvider::Metrics ElementProvider::scroll_metrics() const {
    Metrics m;
    if (element->layout_.kind == ElementLayout::Kind::scroll && element->scrollLimit_ > 0) {
        const int axis = element->layout_.axis == layout::Axis::vertical;
        const auto size = element->scroll_viewport();
        m.percent[axis] = 100.0 * element->scroll_offset() / element->scrollLimit_;
        m.view[axis] = 100.0 * size / (double(size) + element->scrollLimit_);
    }
    return m;
}
ElementProvider::Metrics ElementProvider::metrics(const WindowMetrics& frame) const {
    auto m = scroll_metrics();
    const auto b = element->viewport_bounds(true);
    m.rect = {frame.origin.x + double(b.x) * frame.scale, frame.origin.y + double(b.y) * frame.scale,
              double(b.width) * frame.scale, double(b.height) * frame.scale};
    m.offscreen = !frame.visible || b.width <= 0 || b.height <= 0;
    m.enabled = frame.enabled && element->enabled();
    m.focusable = m.enabled && element->automation_focusable();
    return m;
}
void ElementProvider::refresh(const WindowMetrics& frame) {
    if (!element) { return; }
    const auto old = std::exchange(last, metrics(frame));
    // The layout is current. Publish directly instead of querying each property again.
    const auto changed = [&](PROPERTYID propertyId, VARIANT previous, VARIANT now) {
        if (element) { UiaRaiseAutomationPropertyChangedEvent(this, propertyId, previous, now); }
    };
    if (old.enabled != last.enabled) {
        changed(UIA_IsEnabledPropertyId, boolean(old.enabled), boolean(last.enabled));
    }
    if (old.focusable != last.focusable) {
        changed(UIA_IsKeyboardFocusablePropertyId, boolean(old.focusable), boolean(last.focusable));
    }
    if (old.offscreen != last.offscreen) {
        changed(UIA_IsOffscreenPropertyId, boolean(old.offscreen), boolean(last.offscreen));
    }
    if (old.offscreen && last.offscreen) {
        // Keep the last published rectangle so returning onscreen reports any move made while hidden.
        last.rect = old.rect;
    } else if (old.rect.left != last.rect.left || old.rect.top != last.rect.top ||
               old.rect.width != last.rect.width || old.rect.height != last.rect.height) {
        wil::unique_variant bounds;
        if (SUCCEEDED(rectangle(last.rect, bounds.addressof()))) {
            changed(UIA_BoundingRectanglePropertyId, {}, bounds);
        }
    }
    for (int axis = 0; axis < 2; ++axis) {
        if (last.percent[axis] != old.percent[axis]) {
            changed(axis ? UIA_ScrollVerticalScrollPercentPropertyId : UIA_ScrollHorizontalScrollPercentPropertyId,
                    number(old.percent[axis]), number(last.percent[axis]));
            if ((last.percent[axis] < 0) != (old.percent[axis] < 0)) {
                changed(axis ? UIA_ScrollVerticallyScrollablePropertyId : UIA_ScrollHorizontallyScrollablePropertyId,
                        boolean(old.percent[axis] >= 0), boolean(last.percent[axis] >= 0));
            }
        }
        if (last.view[axis] != old.view[axis]) {
            changed(axis ? UIA_ScrollVerticalViewSizePropertyId : UIA_ScrollHorizontalViewSizePropertyId,
                    number(old.view[axis]), number(last.view[axis]));
        }
    }
}
void ElementProvider::property(PROPERTYID id, VARIANT previous) noexcept {
    notify_property(*this, id, previous);
}
void ElementProvider::notify_property(IRawElementProviderSimple& provider, PROPERTYID id,
                                      VARIANT previous) noexcept {
    VARIANT now{};
    if (SUCCEEDED(provider.GetPropertyValue(id, &now))) {
        UiaRaiseAutomationPropertyChangedEvent(&provider, id, previous, now);
    }
    VariantClear(&now);
}
HRESULT ElementProvider::actionable() const noexcept {
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    return enabled() ? S_OK : UIA_E_ELEMENTNOTENABLED;
}
HRESULT ElementProvider::get_ProviderOptions(ProviderOptions* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
}
HRESULT ElementProvider::GetPatternProvider(PATTERNID pattern, IUnknown** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    try {
        auto& a = info();
        if (pattern == UIA_TogglePatternId && a.toggle) {
            return QueryInterface(__uuidof(IToggleProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_ExpandCollapsePatternId && a.expansion) {
            return QueryInterface(__uuidof(IExpandCollapseProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_InvokePatternId && a.invoke) {
            return QueryInterface(__uuidof(IInvokeProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_ValuePatternId && std::holds_alternative<ElementAccessibility::Value>(a.value)) {
            return QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_RangeValuePatternId &&
            std::holds_alternative<ElementAccessibility::RangeValue>(a.value)) {
            return QueryInterface(__uuidof(IRangeValueProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_SelectionPatternId && a.selection) {
            return QueryInterface(__uuidof(ISelectionProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_SelectionPattern2Id && a.selection) {
            return QueryInterface(__uuidof(ISelectionProvider2), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_ItemContainerPatternId && a.findItem) {
            return QueryInterface(__uuidof(IItemContainerProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_SelectionItemPatternId && a.selected && ElementAutomation::selection_owner(*element)) {
            return QueryInterface(__uuidof(ISelectionItemProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_ScrollPatternId && element->layout_.kind == ElementLayout::Kind::scroll) {
            return QueryInterface(__uuidof(IScrollProvider), reinterpret_cast<void**>(out));
        }
        if (pattern == UIA_TextPatternId && a.textProvider) {
            auto get = a.textProvider;
            *out = get().detach();
        }
        return S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementAutomation::metadata(Element& e, PROPERTYID id, VARIANT* out) {
    const auto& a = *e.accessibility();
    switch (id) {
    case UIA_NamePropertyId:
        return string_value(a.name, out);
    case UIA_AutomationIdPropertyId:
        return string_value(a.automationId, out);
    case UIA_HelpTextPropertyId:
        return string_value(a.helpText.empty() ? e.tooltip() : a.helpText, out);
    case UIA_ItemStatusPropertyId:
        return string_value(a.itemStatus, out);
    case UIA_LevelPropertyId:
    case UIA_PositionInSetPropertyId:
    case UIA_SizeOfSetPropertyId: {
        int number = a.level;
        if (id != UIA_LevelPropertyId) {
            const auto [position, size] = e.position_in_set();
            number = id == UIA_PositionInSetPropertyId ? position : size;
        }
        if (number > 0) {
            out->vt = VT_I4;
            out->lVal = number;
        }
        return S_OK;
    }
    case UIA_AcceleratorKeyPropertyId:
        return string_value(a.acceleratorKey, out);
    case UIA_LocalizedControlTypePropertyId:
        return a.localizedControlType.empty() ? S_OK : string_value(a.localizedControlType, out);
    case UIA_LabeledByPropertyId: {
        auto label = a.labeledBy.lock();
        // In this window or another, such as a popup's.
        if (label && label->host_window()) {
            ElementAutomation::attach(*label->host_window());
            if (auto p = ElementAutomation::simple(*label)) {
                out->vt = VT_UNKNOWN;
                out->punkVal = p.detach();
            }
        }
        return S_OK;
    }
    case UIA_DescribedByPropertyId:
    case UIA_ControllerForPropertyId: {
        const auto& links = id == UIA_DescribedByPropertyId ? a.describedBy : a.controllerFor;
        std::vector<wil::com_ptr<IRawElementProviderSimple>> targets;
        for (const auto& link : links) {
            if (auto target = link.lock(); target && target->host_window()) {
                ElementAutomation::attach(*target->host_window());
                if (auto p = ElementAutomation::simple(*target)) {
                    targets.push_back(std::move(p));
                }
            }
        }
        if (!targets.empty()) {
            RETURN_IF_FAILED(provider_array(targets, &out->parray));
            out->vt = VT_ARRAY | VT_UNKNOWN;
        }
        return S_OK;
    }
    default:
        return S_FALSE;
    }
}
HRESULT ElementProvider::GetPropertyValue(PROPERTYID id, VARIANT* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    VariantInit(out);
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    try {
        // Counting siblings can call the model and detach this row.
        const auto keep = id == UIA_PositionInSetPropertyId || id == UIA_SizeOfSetPropertyId
            ? retain(window, *element) : nullptr;
        const HRESULT common = ElementAutomation::metadata(*element, id, out);
        if (!element) {
            VariantClear(out);
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        if (common != S_FALSE) {
            return common;
        }
        const auto& a = info();
        switch (id) {
        case UIA_ToggleToggleStatePropertyId:
            if (a.toggle) { out->vt = VT_I4; out->lVal = a.toggle->on ? ToggleState_On : ToggleState_Off; }
            return S_OK;
        case UIA_ExpandCollapseExpandCollapseStatePropertyId:
            if (a.expansion) { out->vt = VT_I4; out->lVal = a.expansion->on ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed; }
            return S_OK;
        case UIA_FrameworkIdPropertyId:
            return string_value(L"Composia", out);
        case UIA_ControlTypePropertyId:
            out->vt = VT_I4;
            out->lVal = a.controlType;
            return S_OK;
        case UIA_IsContentElementPropertyId:
            // A separator is a control, but not content a screen reader reads.
            *out = boolean(a.controlType != UIA_SeparatorControlTypeId);
            return S_OK;
        case UIA_IsControlElementPropertyId:
            *out = boolean(true);
            return S_OK;
        case UIA_IsEnabledPropertyId:
            *out = boolean(enabled());
            return S_OK;
        case UIA_IsKeyboardFocusablePropertyId:
            *out = boolean(enabled() && element->automation_focusable());
            return S_OK;
        case UIA_HasKeyboardFocusPropertyId: {
            auto* owner = window.focused() ? window.elements().focused() : nullptr;
            const auto* a = owner ? owner->accessibility() : nullptr;
            *out = boolean(a && a->selection && a->selection->current
                ? ElementAutomation::focus_target(*owner).get() == this : owner == element);
            return S_OK;
        }
        case UIA_SelectionItemIsSelectedPropertyId:
            if (a.selected) {
                *out = boolean(*a.selected);
            }
            return S_OK;
        case UIA_RangeValueValuePropertyId:
        case UIA_RangeValueMaximumPropertyId:
        case UIA_RangeValueMinimumPropertyId:
        case UIA_RangeValueLargeChangePropertyId:
        case UIA_RangeValueSmallChangePropertyId: {
            if (auto r = std::get_if<ElementAccessibility::RangeValue>(&a.value)) {
                double v = r->value;
                if (id == UIA_RangeValueMaximumPropertyId) {
                    v = r->maximum;
                }
                if (id == UIA_RangeValueMinimumPropertyId) {
                    v = r->minimum;
                }
                if (id == UIA_RangeValueLargeChangePropertyId) {
                    v = r->largeChange;
                }
                if (id == UIA_RangeValueSmallChangePropertyId) {
                    v = r->smallChange;
                }
                *out = number(v);
            }
            return S_OK;
        }
        case UIA_RangeValueIsReadOnlyPropertyId:
            if (auto r = std::get_if<ElementAccessibility::RangeValue>(&a.value)) {
                *out = boolean(!r->set);
            }
            return S_OK;
        case UIA_ValueIsReadOnlyPropertyId:
            if (auto v = std::get_if<ElementAccessibility::Value>(&a.value)) {
                *out = boolean(!v->set);
            }
            return S_OK;
        case UIA_SelectionCanSelectMultiplePropertyId:
            if (a.selection) {
                *out = boolean(a.selection->multiple);
            }
            return S_OK;
        case UIA_SelectionIsSelectionRequiredPropertyId:
            if (a.selection) {
                *out = boolean(a.selection->required);
            }
            return S_OK;
        case UIA_Selection2ItemCountPropertyId:
            if (a.selection) {
                int count{};
                const HRESULT hr = get_ItemCount(&count);
                if (hr == static_cast<HRESULT>(UIA_E_NOTSUPPORTED)) { return S_OK; }
                RETURN_IF_FAILED(hr);
                out->vt = VT_I4;
                out->lVal = count;
            }
            return S_OK;
        case UIA_Selection2FirstSelectedItemPropertyId:
        case UIA_Selection2LastSelectedItemPropertyId:
        case UIA_Selection2CurrentSelectedItemPropertyId:
            if (a.selection) {
                wil::com_ptr<IRawElementProviderSimple> selected;
                const HRESULT hr = id == UIA_Selection2FirstSelectedItemPropertyId
                    ? get_FirstSelectedItem(selected.put())
                    : id == UIA_Selection2LastSelectedItemPropertyId ? get_LastSelectedItem(selected.put())
                                                                     : get_CurrentSelectedItem(selected.put());
                if (hr == static_cast<HRESULT>(UIA_E_NOTSUPPORTED)) { return S_OK; }
                RETURN_IF_FAILED(hr);
                if (selected) {
                    out->vt = VT_UNKNOWN;
                    out->punkVal = selected.detach();
                }
            }
            return S_OK;
        case UIA_ValueValuePropertyId:
            if (auto v = std::get_if<ElementAccessibility::Value>(&a.value)) {
                return string_value(v->text, out);
            }
            return S_OK;
        case UIA_IsOffscreenPropertyId:
        case UIA_BoundingRectanglePropertyId:
        case UIA_ScrollHorizontalScrollPercentPropertyId:
        case UIA_ScrollVerticalScrollPercentPropertyId:
        case UIA_ScrollHorizontalViewSizePropertyId:
        case UIA_ScrollVerticalViewSizePropertyId:
        case UIA_ScrollHorizontallyScrollablePropertyId:
        case UIA_ScrollVerticallyScrollablePropertyId: {
            window.elements().update_layout();
            // A layout or hover callback can detach this provider.
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (id == UIA_IsOffscreenPropertyId) {
                *out = boolean(metrics().offscreen);
                return S_OK;
            }
            if (id == UIA_BoundingRectanglePropertyId) { return rectangle(metrics().rect, out); }
            const auto m = scroll_metrics();
            if (id == UIA_ScrollHorizontalScrollPercentPropertyId ||
                id == UIA_ScrollVerticalScrollPercentPropertyId) {
                *out = number(m.percent[id == UIA_ScrollVerticalScrollPercentPropertyId]);
            } else if (id == UIA_ScrollHorizontalViewSizePropertyId || id == UIA_ScrollVerticalViewSizePropertyId) {
                *out = number(m.view[id == UIA_ScrollVerticalViewSizePropertyId]);
            } else {
                *out = boolean(m.percent[id == UIA_ScrollVerticallyScrollablePropertyId] >= 0);
            }
            return S_OK;
        }
        default:
            return S_OK;
        }
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return element ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementProvider::Navigate(NavigateDirection dir, IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return element ? ElementAutomation::navigate(window, element, dir, out) : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementProvider::GetRuntimeId(SAFEARRAY** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (info().runtimeId) {
        try {
            // A virtual row can replace its description or detach during this query.
            const auto target = window.elements().reference(element);
            auto runtimeId = info().runtimeId;
            return runtimeId(out);
        }
        CATCH_RETURN();
    }
    auto array = SafeArrayCreateVector(VT_I4, 0, 2);
    if (!array) {
        return E_OUTOFMEMORY;
    }
    auto data = static_cast<LONG*>(array->pvData);
    data[0] = UiaAppendRuntimeId;
    data[1] = id;
    *out = array;
    return S_OK;
}
HRESULT ElementProvider::get_BoundingRectangle(UiaRect* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = {};
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    try {
        window.elements().update_layout();
        if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
        *out = metrics().rect;
        return S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return element ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementProvider::SetFocus() noexcept {
    RETURN_IF_FAILED(actionable());
    try {
        const auto keep = retain(window, *element);
        const bool focused = keep->request_automation_focus();
        if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
        return focused ? S_OK : UIA_E_INVALIDOPERATION;
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!element || !window.automation_provider()) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    return window.automation_provider()->QueryInterface(IID_PPV_ARGS(out));
}
HRESULT ElementProvider::GetSelection(SAFEARRAY** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!element) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (!info().selection) {
        return UIA_E_NOTSUPPORTED;
    }
    try {
        const auto keep = retain(window, *element);
        if (auto providers = info().selection->providers) {
            auto peers = providers();
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            return provider_array(peers, out);
        }
        std::vector<wil::com_ptr<IRawElementProviderSimple>> peers;
        for (auto* item : ElementAutomation::selected_items(*element)) {
            peers.push_back(ElementAutomation::simple(*item));
        }
        return provider_array(peers, out);
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::selection_item(ElementAccessibility::Selection::Item which,
                                        IRawElementProviderSimple** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
    if (!info().selection) { return UIA_E_NOTSUPPORTED; }
    try {
        using Item = ElementAccessibility::Selection::Item;
        const auto keep = retain(window, *element);
        if (auto itemFn = info().selection->item) {
            auto peer = itemFn(which);
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            *out = peer.detach();
            return S_OK;
        }
        if (auto providersFn = info().selection->providers) {
            auto peers = providersFn();
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            if (peers.empty()) { return S_OK; }
            if (which == Item::first) { *out = peers.front().detach(); return S_OK; }
            if (which == Item::last) { *out = peers.back().detach(); return S_OK; }
            if (auto currentFn = info().selection->current) {
                auto cur = currentFn();
                if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
                if (!info().selection) { return UIA_E_NOTSUPPORTED; }
                if (cur) {
                    wil::com_ptr<ISelectionItemProvider> item;
                    BOOL selected{};
                    const bool ok = SUCCEEDED(cur->QueryInterface(IID_PPV_ARGS(item.put()))) &&
                        element && info().selection &&
                        SUCCEEDED(item->get_IsSelected(&selected)) && selected;
                    if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
                    if (!info().selection) { return UIA_E_NOTSUPPORTED; }
                    if (ok) { *out = cur.detach(); }
                }
                return S_OK;
            }
            if (peers.size() == 1) { *out = peers.front().detach(); }
            return S_OK;
        }
        const auto items = ElementAutomation::selected_items(*element);
        if (items.empty()) { return S_OK; }
        if (which == Item::first) { *out = ElementAutomation::simple(*items.front()).detach(); return S_OK; }
        if (which == Item::last) { *out = ElementAutomation::simple(*items.back()).detach(); return S_OK; }
        if (auto currentFn = info().selection->current) {
            auto cur = currentFn();
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            if (cur) {
                for (auto* candidate : ElementAutomation::selected_items(*element)) {
                    if (ElementAutomation::simple(*candidate).get() == cur.get()) {
                        *out = cur.detach();
                        break;
                    }
                }
            }
            return S_OK;
        }
        if (auto* focused = window.elements().focused()) {
            if (std::ranges::find(items, focused) != items.end()) {
                *out = ElementAutomation::simple(*focused).detach();
                return S_OK;
            }
            if (ElementAutomation::selection_owner(*focused) == element) { return S_OK; }
        }
        if (items.size() == 1) { *out = ElementAutomation::simple(*items.front()).detach(); }
        return S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::get_FirstSelectedItem(IRawElementProviderSimple** out) noexcept {
    return selection_item(ElementAccessibility::Selection::Item::first, out);
}
HRESULT ElementProvider::get_LastSelectedItem(IRawElementProviderSimple** out) noexcept {
    return selection_item(ElementAccessibility::Selection::Item::last, out);
}
HRESULT ElementProvider::get_CurrentSelectedItem(IRawElementProviderSimple** out) noexcept {
    return selection_item(ElementAccessibility::Selection::Item::current, out);
}
HRESULT ElementProvider::get_ItemCount(int* out) noexcept {
    if (!out) { return E_POINTER; }
    *out = 0;
    if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
    if (!info().selection) { return UIA_E_NOTSUPPORTED; }
    try {
        const auto keep = retain(window, *element);
        if (auto countFn = info().selection->count) {
            const int count = countFn();
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            *out = std::max(0, count);
            return S_OK;
        }
        if (auto providersFn = info().selection->providers) {
            const auto peers = providersFn();
            if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (!info().selection) { return UIA_E_NOTSUPPORTED; }
            *out = static_cast<int>(std::min<std::size_t>(peers.size(), INT_MAX));
            return S_OK;
        }
        const auto items = ElementAutomation::selected_items(*element);
        *out = static_cast<int>(std::min<std::size_t>(items.size(), INT_MAX));
        return S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementProvider::FindItemByProperty(IRawElementProviderSimple* startAfter, PROPERTYID propertyId,
                                            VARIANT value, IRawElementProviderSimple** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
    if (!info().findItem) { return UIA_E_NOTSUPPORTED; }
    try {
        const auto keep = retain(window, *element);
        auto find = info().findItem;
        wil::com_ptr<IRawElementProviderSimple> found;
        const HRESULT hr = find(startAfter, propertyId, value, found.put());
        if (!element) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (FAILED(hr)) { return hr; }
        *out = found.detach();
        return hr;
    }
    CATCH_RETURN();
}
}
