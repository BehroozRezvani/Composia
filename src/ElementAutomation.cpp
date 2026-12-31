#include "ElementAutomation.hpp"
#include "TextBoxHost.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace composia {
namespace {
// UIA advises the fragment root for subscriptions on descendants. Even a
// client reading only TextPattern can make UiaClientsAreListening return true.
bool value_event(EVENTID event, SAFEARRAY* ids) noexcept {
    if (event != UIA_AutomationPropertyChangedEventId) { return false; }
    if (!ids || !ids->rgsabound[0].cElements) { return true; }
    if (ids->cDims != 1 || ids->cbElements != sizeof(PROPERTYID) || !ids->pvData) { return true; }
    const auto* properties = static_cast<const PROPERTYID*>(ids->pvData);
    const auto* end = properties + ids->rgsabound[0].cElements;
    return std::find(properties, end, UIA_ValueValuePropertyId) != end;
}
}

HRESULT ElementAutomation::AdviseEventAdded(EVENTID event, SAFEARRAY* ids) noexcept {
    if (value_event(event, ids)) { ++valueClients; }
    return S_OK;
}
HRESULT ElementAutomation::AdviseEventRemoved(EVENTID event, SAFEARRAY* ids) noexcept {
    if (value_event(event, ids) && valueClients) { --valueClients; }
    return S_OK;
}


void ElementAutomation::attach(ElementWindow& w) {
    if (!w.automation_provider()) {
        if (!w.automation_) {
            w.automation_ = winrt::make_self<ElementAutomation>(w);
        }
        w.set_automation_provider(w.automation_.get());
    }
}
void ElementAutomation::disconnect(ElementWindow& w) noexcept {
    if (auto root = std::move(w.automation_)) {
        root->window = nullptr;
        root->lastFocus.reset();
        root->structureDirty.clear();
        root->rootStructureDirty = false;
        for (auto& [element, peer] : root->nodes) {
            peer->element = nullptr;
            UiaDisconnectProvider(peer.get());
        }
        root->nodes.clear();
        UiaDisconnectProvider(root.get());
        if (w.automation_provider() == root.get()) {
            w.set_automation_provider(nullptr);
        }
    }
}
void ElementAutomation::menu_event(ElementWindow& w, EVENTID id) noexcept {
    try {
        const auto root = w.automation_;
        if (!root || w.automation_provider() != root.get() || !UiaClientsAreListening()) { return; }
        root->flush_structure();
        if (!root->window || w.automation_provider() != root.get()) { return; }
        const auto find = [](const auto& self, Element& e) -> Element* {
            if (e.accessibility() && e.accessibility()->controlType == UIA_MenuControlTypeId) { return &e; }
            for (const auto& child : e.children()) {
                if (auto* found = self(self, *child)) { return found; }
            }
            return nullptr;
        };
        wil::com_ptr<IRawElementProviderSimple> target;
        if (auto* menu = find(find, w.elements().root())) { target = simple(*menu); }
        if (!target) { target = w.automation_.get(); }
        UiaRaiseAutomationEvent(target.get(), id);
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
bool ElementAutomation::exposed(Element& e) noexcept {
    return e.accessibility() || dynamic_cast<TextBox*>(&e);
}

Element* ElementAutomation::first(Element& e, bool last) noexcept {
    if (e.collapsed()) { return nullptr; }
    if (exposed(e)) {
        return &e;
    }
    auto children = e.children();
    for (size_t i = 0; i < children.size(); ++i) {
        if (auto* found = first(*children[last ? children.size() - 1 - i : i], last)) {
            return found;
        }
    }
    return nullptr;
}

Element* ElementAutomation::neighbor(ElementWindow& w, Element* e, NavigateDirection dir) noexcept {
    // A client may still hold a provider from before the collapse. Let it walk back out.
    if (dir != NavigateDirection_Parent) {
        for (auto* p = e; p; p = p->parent()) {
            if (p->collapsed()) { return nullptr; }
        }
    }
    const bool backwards = dir == NavigateDirection_LastChild || dir == NavigateDirection_PreviousSibling;
    if (dir == NavigateDirection_FirstChild || dir == NavigateDirection_LastChild) {
        if (!e) {
            return first(w.elements().root(), backwards);
        }
        const auto children = e->children();
        for (size_t i = 0; i < children.size(); ++i) {
            if (auto* found = first(*children[backwards ? children.size() - 1 - i : i], backwards)) {
                return found;
            }
        }
    } else if (dir == NavigateDirection_Parent) {
        for (auto* p = e ? e->parent() : nullptr; p; p = p->parent()) {
            if (exposed(*p)) {
                return p;
            }
        }
    } else if (dir == NavigateDirection_NextSibling || dir == NavigateDirection_PreviousSibling) {
        for (auto* p = e; p && p->parent(); p = p->parent()) {
            auto siblings = p->parent()->children();
            auto i = p->siblingIndex_;
            while (backwards ? i > 0 : i + 1 < siblings.size()) {
                i = backwards ? i - 1 : i + 1;
                if (auto* found = first(*siblings[i], backwards)) {
                    return found;
                }
            }
            if (exposed(*p->parent())) {
                break;
            }
        }
    }
    return nullptr;
}

wil::com_ptr<IRawElementProviderSimple> ElementAutomation::simple(Element& e) {
    auto* w = e.host_window();
    if (!w || !w->automation_ || w->automation_provider() != w->automation_.get()) {
        return {};
    }
    if (auto* box = dynamic_cast<TextBox*>(&e)) {
        return box->host_->automation_provider();
    }
    if (!e.accessibility()) {
        return {};
    }
    auto& nodes = w->automation_->nodes;
    auto it = nodes.find(&e);
    if (it == nodes.end()) {
        it = nodes.emplace(&e, winrt::make_self<ElementProvider>(e, *w)).first;
    }
    return it->second.get();
}
HRESULT ElementAutomation::fragment(Element* e, IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    try {
        auto peer = e ? simple(*e) : nullptr;
        return peer ? peer->QueryInterface(IID_PPV_ARGS(out)) : S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementAutomation::navigate(ElementWindow& w, Element* from, NavigateDirection dir,
                                    IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    auto* next = neighbor(w, from, dir);
    if (!next && from && dir == NavigateDirection_Parent && w.automation_provider()) {
        return w.automation_provider()->QueryInterface(IID_PPV_ARGS(out));
    }
    return fragment(next, out);
}
void ElementAutomation::detach(Element& e) noexcept {
    auto* w = e.host_window();
    if (!w || !w->automation_) {
        return;
    }
    if (auto node = w->automation_->nodes.extract(&e)) {
        node.mapped()->element = nullptr;
        UiaDisconnectProvider(node.mapped().get());
    }
}
void ElementAutomation::structure(Element& e, bool hostRoot) noexcept {
    auto* w = e.host_window();
    if (!w || !w->automation_ || !UiaClientsAreListening()) {
        return;
    }
    try {
        Element* p = hostRoot ? nullptr : &e;
        while (p && !exposed(*p)) {
            p = p->parent();
        }
        if (p) {
            if (auto ref = w->elements().reference(p)) {
                auto& pending = w->automation_->structureDirty;
                if (std::ranges::none_of(pending, [p](const auto& item) { return item.lock().get() == p; })) {
                    pending.push_back(std::move(ref));
                }
            }
        } else {
            w->automation_->rootStructureDirty = true;
        }
        w->elements().schedule();
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
wil::com_ptr<IRawElementProviderSimple> ElementAutomation::focus_target(Element& e) {
    auto owner = simple(e);
    if (const auto* a = e.accessibility(); a && a->selection && a->selection->current) {
        auto* window = e.host_window();
        const auto keep = ElementProvider::retain(*window, e);
        const auto current = a->selection->current;
        auto item = current();
        if (e.host_window() != window || !e.focused()) { return {}; }
        if (item) { return item; }
    }
    return owner;
}
void Element::notify_current_changed() {
    if (focused()) {
        ElementAutomation::current_changed(*this);
        tree_->schedule();
    }
}
void ElementAutomation::current_changed(Element& e) noexcept {
    if (auto* w = e.host_window(); w && w->automation_) { w->automation_->focusDirty = true; }
}
void ElementAutomation::focus_changed(ElementWindow& w) noexcept {
    if (!UiaClientsAreListening()) {
        if (w.automation_) { w.automation_->lastFocus.reset(); }
        return;
    }
    try {
        attach(w);
        const auto root = w.automation_;
        if (!root) { return; }
        root->flush_structure();
        if (!root->window) { return; }
        // A focus callback can redirect the keyboard before an earlier change unwinds.
        auto* owner = w.focused() ? w.elements().focused() : nullptr;
        root->focusDirty = false;
        auto next = owner ? focus_target(*owner) : nullptr;
        if (!root->window || w.elements().focused() != owner || root->focusDirty) { return; }
        auto previous = std::exchange(root->lastFocus, next);
        if (previous == next) { return; }
        const auto current = [&] { return root->window && !root->focusDirty && root->lastFocus == next; };
        const auto publish = [&](IRawElementProviderSimple* peer, bool gained) {
            VARIANT before{}, after{};
            before.vt = after.vt = VT_BOOL;
            before.boolVal = gained ? VARIANT_FALSE : VARIANT_TRUE;
            after.boolVal = gained ? VARIANT_TRUE : VARIANT_FALSE;
            UiaRaiseAutomationPropertyChangedEvent(peer, UIA_HasKeyboardFocusPropertyId, before, after);
            if (gained && current()) {
                UiaRaiseAutomationEvent(peer, UIA_AutomationFocusChangedEventId);
            }
        };
        if (previous) { publish(previous.get(), false); }
        if (next && current()) { publish(next.get(), true); }
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void ElementAutomation::flush_structure() noexcept {
    const bool rootStructure = std::exchange(rootStructureDirty, false);
    auto pendingStructure = std::exchange(structureDirty, {});
    if ((!rootStructure && pendingStructure.empty()) || !window || !UiaClientsAreListening()) { return; }
    if (rootStructure) {
        try {
            UiaRaiseStructureChangedEvent(this, StructureChangeType_ChildrenInvalidated, nullptr, 0);
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    }
    for (const auto& weak : pendingStructure) {
        if (!window) { break; }
        try {
            if (const auto elem = weak.lock(); elem && elem->host_window() == window && exposed(*elem)) {
                if (auto provider = simple(*elem)) {
                    UiaRaiseStructureChangedEvent(provider.get(), StructureChangeType_ChildrenInvalidated, nullptr, 0);
                }
            }
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    }
}
void ElementAutomation::refresh() noexcept {
    flush_structure();
    // Publish after layout so a keyboard jump can realize its destination first.
    if (window && std::exchange(focusDirty, false)) { focus_changed(*window); }
    if (!window || !std::exchange(geometryDirty, false) || nodes.empty() || !UiaClientsAreListening()) { return; }
    try {
        // A focus callback can change the layout. Publishing geometry can detach other peers.
        window->elements().update_layout();
        if (!window || geometryDirty) { return; }
        const ElementProvider::WindowMetrics frame{*window};
        std::vector<winrt::com_ptr<ElementProvider>> peers;
        peers.reserve(nodes.size());
        for (auto& entry : nodes) { peers.push_back(entry.second); }
        for (auto& peer : peers) {
            if (!window || geometryDirty) { break; }
            peer->refresh(frame);
        }
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
HRESULT ElementAutomation::get_ProviderOptions(ProviderOptions* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
}
void ElementAutomation::geometry_changed(Element& e) noexcept {
    if (auto* w = e.host_window(); w && w->automation_) {
        w->automation_->geometryDirty = true;
    }
}
HRESULT ElementAutomation::GetPatternProvider(PATTERNID, IUnknown** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return window ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::GetPropertyValue(PROPERTYID, VARIANT* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    VariantInit(out);
    return window ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return window ? UiaHostProviderFromHwnd(window->hwnd(), out) : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::Navigate(NavigateDirection dir, IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return window ? navigate(*window, nullptr, dir, out) : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::GetRuntimeId(SAFEARRAY** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return window ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept {
    return GetRuntimeId(out);
}
HRESULT ElementAutomation::get_BoundingRectangle(UiaRect* out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = {};
    RECT r{};
    if (!window || !GetWindowRect(window->hwnd(), &r)) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    *out = {double(r.left), double(r.top), double(r.right - r.left), double(r.bottom - r.top)};
    return S_OK;
}
HRESULT ElementAutomation::SetFocus() noexcept {
    if (!window) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    try {
        window->focus();
        return S_OK;
    }
    CATCH_RETURN();
}
HRESULT ElementAutomation::get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    return window ? QueryInterface(IID_PPV_ARGS(out)) : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT ElementAutomation::ElementProviderFromPoint(double x, double y,
                                                    IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!window) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    const Window::DispatchScope dispatch{window};
    POINT p{LONG(x), LONG(y)};
    if (!ScreenToClient(window->hwnd(), &p)) {
        return UIA_E_ELEMENTNOTAVAILABLE;
    }
    try {
        auto* e = window->elements().hit_test(window->to_dips(p));
        if (!window || !window->hwnd()) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        for (; e; e = e->parent()) {
            if (exposed(*e)) {
                return fragment(e, out);
            }
        }
        return QueryInterface(IID_PPV_ARGS(out));
    }
    CATCH_RETURN();
}
HRESULT ElementAutomation::GetFocus(IRawElementProviderFragment** out) noexcept {
    if (!out) {
        return E_POINTER;
    }
    *out = nullptr;
    if (!window) { return UIA_E_ELEMENTNOTAVAILABLE; }
    try {
        auto* owner = window->focused() ? window->elements().focused() : nullptr;
        auto target = owner ? focus_target(*owner) : nullptr;
        return target ? target->QueryInterface(IID_PPV_ARGS(out)) : S_OK;
    }
    CATCH_RETURN();
}
}
