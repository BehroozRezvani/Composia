#include "ListAutomation.hpp"
#include <composia/ElementWindow.hpp>

namespace composia::controls {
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

// A selection query can return an offscreen item without constructing its row, content or
// label. Realize brings it into view. Once there, its usual element supplies the other patterns.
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
        if (id == UIA_SelectionItemPatternId) { return QueryInterface(__uuidof(ISelectionItemProvider), reinterpret_cast<void**>(out)); }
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
        switch (id) {
        case UIA_NamePropertyId: {
            const auto label = list_.items_.label;
            auto name = label(index_);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            out->bstrVal = SysAllocStringLen(name.data(), static_cast<UINT>(name.size()));
            if (!out->bstrVal) { return E_OUTOFMEMORY; }
            out->vt = VT_BSTR;
            return S_OK;
        }
        case UIA_ControlTypePropertyId:
            out->vt = VT_I4; out->lVal = list_.tree() ? UIA_TreeItemControlTypeId : UIA_ListItemControlTypeId; return S_OK;
        case UIA_SelectionItemIsSelectedPropertyId:
            out->vt = VT_BOOL; out->boolVal = list_.selected_row(index_) ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
        case UIA_HasKeyboardFocusPropertyId:
            out->vt = VT_BOOL;
            out->boolVal = list_.current_ == index_ && list_.focused() && list_.host_window()->focused() ? VARIANT_TRUE : VARIANT_FALSE;
            return S_OK;
        case UIA_IsKeyboardFocusablePropertyId:
        case UIA_IsEnabledPropertyId: {
            const bool enabled = list_.interactive() && (id == UIA_IsEnabledPropertyId || list_.focusable()) && list_.available(index_);
            if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
            out->vt = VT_BOOL; out->boolVal = enabled ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
        }
        case UIA_IsOffscreenPropertyId: case UIA_IsSelectionItemPatternAvailablePropertyId:
        case UIA_IsContentElementPropertyId: case UIA_IsControlElementPropertyId:
            out->vt = VT_BOOL; out->boolVal = VARIANT_TRUE; return S_OK;
        default: return UIA_E_ELEMENTNOTAVAILABLE;
        }
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override {
        if (!out) { return E_POINTER; }
        *out = nullptr; return S_OK;
    }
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
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept override {
        if (!out) { return E_POINTER; }
        *out = nullptr; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() noexcept override try {
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
        if (!list_.focusable()) { return UIA_E_INVALIDOPERATION; }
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
        *out = list_.selected_row(index_); return S_OK;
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
        const bool available = list_.available(index_);
        if (!connected()) { return UIA_E_ELEMENTNOTAVAILABLE; }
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
    return winrt::make_self<VirtualItem>(list, index, parent).get();
}

std::vector<wil::com_ptr<IRawElementProviderSimple>> List::Automation::selection_providers(List& list) {
    std::vector<wil::com_ptr<IRawElementProviderSimple>> peers;
    peers.reserve(list.selection_.size());
    const auto parent = automation_peer(list);
    for (auto i : list.selection_) { peers.push_back(item_provider(list, i, parent)); }
    return peers;
}
}
