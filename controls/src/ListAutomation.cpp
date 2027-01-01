#include "ListAutomation.hpp"
#include <composia/ElementWindow.hpp>
#include <algorithm>
#include <climits>

namespace composia::controls {
namespace {
HRESULT string_value(std::wstring_view text, VARIANT* out) {
    out->bstrVal = SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
    if (!out->bstrVal) { return E_OUTOFMEMORY; }
    out->vt = VT_BSTR;
    return S_OK;
}
}

HRESULT List::Automation::item_runtime_id(const List& list, std::size_t index, SAFEARRAY** out) {
    // Distinct from the two-part IDs of ordinary retained elements. A new model gets new IDs.
    const auto row = static_cast<std::uint64_t>(index);
    const LONG id[]{UiaAppendRuntimeId, static_cast<LONG>(list.generation_ >> 32), static_cast<LONG>(list.generation_),
                    static_cast<LONG>(row >> 32), static_cast<LONG>(row)};
    *out = SafeArrayCreateVector(VT_I4, 0, ARRAYSIZE(id));
    if (!*out) { return E_OUTOFMEMORY; }
    std::copy(std::begin(id), std::end(id), static_cast<LONG*>((*out)->pvData));
    return S_OK;
}

// A selection or item-container query can return an offscreen item without constructing its row,
// content or label. Realize brings it into view. Once there, its usual element supplies the other patterns.
class List::VirtualItem : public winrt::implements<VirtualItem, IRawElementProviderSimple,
    IRawElementProviderFragment, IVirtualizedItemProvider, ISelectionItemProvider, winrt::non_agile> {
public:
    VirtualItem(List& list, std::size_t index, wil::com_ptr<IRawElementProviderSimple> parent)
        : list_(list), alive_(list.alive_), generation_(list.generation_), index_(index), parent_(std::move(parent)) {}

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) noexcept override {
        if (!out) { return E_POINTER; }
        *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id, IUnknown** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (id == UIA_VirtualizedItemPatternId) { return QueryInterface(__uuidof(IVirtualizedItemProvider), reinterpret_cast<void**>(out)); }
        if (id == UIA_SelectionItemPatternId) {
            const bool selectable = list_.selectable(index_);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (selectable) { return QueryInterface(__uuidof(ISelectionItemProvider), reinterpret_cast<void**>(out)); }
            return S_OK;
        }
        if (auto peer = realized()) { return peer->GetPatternProvider(id, out); }
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* out) noexcept override try {
        if (!out) { return E_POINTER; }
        VariantInit(out);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (id == UIA_IsVirtualizedItemPatternAvailablePropertyId) {
            out->vt = VT_BOOL; out->boolVal = VARIANT_TRUE; return S_OK;
        }
        if (auto peer = realized()) { return peer->GetPropertyValue(id, out); }
        const bool isSeparator = list_.separator(index_);
        switch (id) {
        case UIA_NamePropertyId: {
            std::wstring name;
            if (!isSeparator) {
                const auto label = list_.items_.label;
                name = label(index_);
                if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            }
            return string_value(name, out);
        }
        case UIA_FrameworkIdPropertyId:
            return string_value(L"Composia", out);
        case UIA_ControlTypePropertyId:
            out->vt = VT_I4;
            out->lVal = isSeparator ? UIA_SeparatorControlTypeId
                : list_.menu_       ? UIA_MenuItemControlTypeId
                : list_.tree()      ? UIA_TreeItemControlTypeId : UIA_ListItemControlTypeId;
            return S_OK;
        case UIA_LevelPropertyId: {
            if (!isSeparator && list_.tree()) {
                const auto readLevel = list_.items_.level;
                const std::size_t depth = readLevel ? readLevel(index_) : 0;
                if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
                out->vt = VT_I4;
                out->lVal = static_cast<LONG>(std::min<std::size_t>(depth, INT_MAX - 1)) + 1;
            }
            return S_OK;
        }
        case UIA_PositionInSetPropertyId:
        case UIA_SizeOfSetPropertyId: {
            if (!isSeparator) {
                std::size_t depth{};
                if (const auto readLevel = list_.items_.level) {
                    depth = readLevel(index_);
                    if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
                }
                const auto [position, size] = list_.place_in_set(index_, depth);
                if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
                const int number = id == UIA_PositionInSetPropertyId ? position : size;
                if (number > 0) {
                    out->vt = VT_I4;
                    out->lVal = number;
                }
            }
            return S_OK;
        }
        case UIA_AcceleratorKeyPropertyId: {
            std::wstring key;
            if (!isSeparator) {
                if (const auto readKey = list_.items_.accelerator) {
                    key = readKey(index_);
                    if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
                }
            }
            return string_value(key, out);
        }
        case UIA_IsSelectionItemPatternAvailablePropertyId: {
            const bool selectable = list_.selectable(index_);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            out->vt = VT_BOOL; out->boolVal = selectable ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
        }
        case UIA_SelectionItemIsSelectedPropertyId: {
            const bool selectable = list_.selectable(index_);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (selectable) {
                out->vt = VT_BOOL; out->boolVal = list_.selected_row(index_) ? VARIANT_TRUE : VARIANT_FALSE;
            }
            return S_OK;
        }
        case UIA_HasKeyboardFocusPropertyId:
            out->vt = VT_BOOL;
            out->boolVal = !isSeparator && list_.current_ == index_ && list_.focused() &&
                list_.host_window()->focused() ? VARIANT_TRUE : VARIANT_FALSE;
            return S_OK;
        case UIA_IsKeyboardFocusablePropertyId:
        case UIA_IsEnabledPropertyId: {
            bool enabled = list_.interactive();
            if (enabled && id == UIA_IsKeyboardFocusablePropertyId) {
                enabled = !isSeparator && list_.focusable();
            }
            if (enabled && !isSeparator) {
                enabled = list_.available(index_);
                if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            }
            out->vt = VT_BOOL; out->boolVal = enabled ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
        }
        case UIA_IsContentElementPropertyId:
            out->vt = VT_BOOL; out->boolVal = isSeparator ? VARIANT_FALSE : VARIANT_TRUE; return S_OK;
        case UIA_IsOffscreenPropertyId:
        case UIA_IsControlElementPropertyId:
            out->vt = VT_BOOL; out->boolVal = VARIANT_TRUE; return S_OK;
        default:
            return S_OK;
        }
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        return connected() ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection dir, IRawElementProviderFragment** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (dir == NavigateDirection_Parent) { return parent_->QueryInterface(IID_PPV_ARGS(out)); }
        if (auto peer = realized()) { return peer.query<IRawElementProviderFragment>()->Navigate(dir, out); }
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        return connected() ? Automation::item_runtime_id(list_, index_, out) : UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = {};
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (auto peer = realized()) { return peer.query<IRawElementProviderFragment>()->get_BoundingRectangle(out); }
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        return connected() ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE SetFocus() noexcept override try {
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (list_.separator(index_) || !list_.focusable()) { return UIA_E_INVALIDOPERATION; }
        const bool enabled = list_.interactive() && list_.available(index_);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (!enabled) { return UIA_E_ELEMENTNOTENABLED; }
        RETURN_IF_FAILED(Realize());
        if (auto peer = realized()) { return peer.query<IRawElementProviderFragment>()->SetFocus(); }
        return UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        return connected() ? parent_.query<IRawElementProviderFragment>()->get_FragmentRoot(out) : UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Realize() noexcept override try {
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        list_.reveal(index_);
        list_.host_window()->elements().update_layout();
        return connected() && list_.find_row(index_) ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Select() noexcept override { return apply(SelectionAction::select); }
    HRESULT STDMETHODCALLTYPE AddToSelection() noexcept override { return apply(SelectionAction::add); }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() noexcept override { return apply(SelectionAction::remove); }
    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = FALSE;
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        const bool selectable = list_.selectable(index_);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (!selectable) { return UIA_E_NOTSUPPORTED; }
        *out = list_.selected_row(index_);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        parent_.copy_to(out);
        return S_OK;
    } CATCH_RETURN()
private:
    bool connected() const { return parent_ && *alive_ && list_.generation_ == generation_ && automation_peer(list_).get() == parent_.get(); }
    wil::com_ptr<IRawElementProviderSimple> realized() const {
        if (auto* row = list_.find_row(index_)) { return automation_peer(*row); }
        return {};
    }
    HRESULT apply(SelectionAction action) noexcept try {
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (!list_.interactive()) { return UIA_E_ELEMENTNOTENABLED; }
        const bool available = !list_.separator(index_) && list_.available(index_);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (list_.separator(index_)) { return UIA_E_INVALIDOPERATION; }
        if (!available || !list_.interactive()) { return UIA_E_ELEMENTNOTENABLED; }
        return list_.change_row(index_, action) ? S_OK : UIA_E_INVALIDOPERATION;
    } CATCH_RETURN()
    List& list_;
    std::shared_ptr<bool> alive_;
    std::uint64_t generation_;
    std::size_t index_;
    wil::com_ptr<IRawElementProviderSimple> parent_;
};

wil::com_ptr<IRawElementProviderSimple> List::Automation::item_provider(
    List& list, std::size_t index, const wil::com_ptr<IRawElementProviderSimple>& parent) {
    if (auto* row = list.find_row(index)) { return automation_peer(*row); }
    if (!parent) { return {}; }
    return winrt::make_self<VirtualItem>(list, index, parent).get();
}

std::vector<wil::com_ptr<IRawElementProviderSimple>> List::Automation::selection_providers(List& list) {
    std::vector<wil::com_ptr<IRawElementProviderSimple>> peers;
    const auto parent = automation_peer(list);
    if (!parent) { return peers; }
    peers.reserve(list.selection_.size());
    for (auto i : list.selection_) { peers.push_back(item_provider(list, i, parent)); }
    return peers;
}

wil::com_ptr<IRawElementProviderSimple> List::Automation::selection_item(
    List& list, ElementAccessibility::Selection::Item which) {
    if (list.selection_.empty()) { return {}; }
    const auto parent = automation_peer(list);
    if (!parent) { return {}; }
    using Item = ElementAccessibility::Selection::Item;
    if (which == Item::first) { return item_provider(list, list.selection_.front(), parent); }
    if (which == Item::last) { return item_provider(list, list.selection_.back(), parent); }
    if (list.current_ && list.selected_row(*list.current_)) {
        return item_provider(list, *list.current_, parent);
    }
    return {};
}

HRESULT List::Automation::find_item(List& list, IRawElementProviderSimple* startAfter, PROPERTYID propertyId,
                                    const VARIANT& value, IRawElementProviderSimple** out) {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    const auto alive = list.alive_;
    const auto generation = list.generation_;
    const auto parent = automation_peer(list);
    const auto connected = [&] {
        return parent && *alive && list.generation_ == generation && automation_peer(list).get() == parent.get();
    };
    if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
    if (propertyId == 0) {
        if (value.vt != VT_EMPTY && value.vt != VT_NULL) { return E_INVALIDARG; }
    } else if (propertyId == UIA_NamePropertyId) {
        if (value.vt != VT_BSTR) { return E_INVALIDARG; }
    } else if (propertyId == UIA_SelectionItemIsSelectedPropertyId) {
        if (value.vt != VT_BOOL) { return E_INVALIDARG; }
    } else {
        return E_INVALIDARG;
    }
    std::size_t start = 0;
    if (startAfter) {
        wil::com_ptr<IRawElementProviderFragment> fragment;
        if (FAILED(startAfter->QueryInterface(IID_PPV_ARGS(fragment.put())))) { return E_INVALIDARG; }
        wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy> id;
        const HRESULT hr = fragment->GetRuntimeId(id.put());
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (FAILED(hr) || !id || id.get()->cDims != 1 || id.get()->cbElements != sizeof(LONG) ||
            id.get()->rgsabound[0].cElements != 5 || !id.get()->pvData) {
            return E_INVALIDARG;
        }
        const auto* data = static_cast<const LONG*>(id.get()->pvData);
        const auto g = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(data[1])) << 32) |
                       static_cast<std::uint32_t>(data[2]);
        const auto row = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(data[3])) << 32) |
                         static_cast<std::uint32_t>(data[4]);
        if (data[0] != UiaAppendRuntimeId || g != generation || row >= list.items_.count) {
            return E_INVALIDARG;
        }
        start = static_cast<std::size_t>(row) + 1;
    }
    if (propertyId == 0) {
        if (start < list.items_.count) { *out = item_provider(list, start, parent).detach(); }
        return S_OK;
    }
    if (propertyId == UIA_NamePropertyId) {
        const std::wstring_view wanted{value.bstrVal ? value.bstrVal : L"", SysStringLen(value.bstrVal)};
        const auto labelAt = list.items_.label;
        for (std::size_t i = start; i < list.items_.count; ++i) {
            if (list.separator(i)) {
                if (wanted.empty()) {
                    *out = item_provider(list, i, parent).detach();
                    return S_OK;
                }
                continue;
            }
            const auto name = labelAt(i);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            if (name == wanted) {
                *out = item_provider(list, i, parent).detach();
                return S_OK;
            }
        }
        return S_OK;
    }
    if (value.boolVal != VARIANT_FALSE) {
        const auto it = std::ranges::lower_bound(list.selection_, start);
        if (it != list.selection_.end()) { *out = item_provider(list, *it, parent).detach(); }
        return S_OK;
    }
    const auto selectableAt = list.items_.selectable;
    for (std::size_t i = start; i < list.items_.count; ++i) {
        if (list.separator(i) || list.selected_row(i)) { continue; }
        const bool canSelect = !selectableAt || selectableAt(i);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (canSelect && !list.selected_row(i)) {
            *out = item_provider(list, i, parent).detach();
            return S_OK;
        }
    }
    return S_OK;
}
}
