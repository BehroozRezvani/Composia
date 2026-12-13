#include "ElementAutomation.hpp"
#include "TextBoxPeer.hpp"
#include <algorithm>
#include <cmath>

namespace composia {
using namespace text_automation;
TextBox& TextBox::Host::Peer::editor() const {
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), !host->hwnd() || host->provider.get() != this);
    return *host->box;
}
wil::com_ptr<ITextDocument2> TextBox::Host::Peer::doc() const {
    editor();
    return host->engine.query<ITextDocument2>();
}
wil::com_ptr<ITextRange2> TextBox::Host::Peer::at(LONG start, LONG end) const {
    wil::com_ptr<ITextRange2> range;
    THROW_IF_FAILED(doc()->Range2(end, start, range.put()));
    return range;
}
LONG TextBox::Host::Peer::length() const {
    GETTEXTLENGTHEX q{GTL_PRECISE | GTL_NUMCHARS, 1200};
    editor();
    return static_cast<LONG>(host->send(EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&q)));
}
UiaRect TextBox::Host::Peer::bounds() const {
    auto& e = editor();
    UiaRect r{};
    THROW_IF_FAILED(host->GetBoundaryRectangle(&r));
    auto b = e.viewport_bounds();
    auto scale = e.host_window()->scale();
    const auto offset = e.options().padding;
    POINT pt{};
    THROW_IF_WIN32_BOOL_FALSE(host->TxClientToScreen(&pt));
    double right = std::min(r.left + r.width, pt.x + double(b.width) * scale);
    double bottom = std::min(r.top + r.height, pt.y + double(b.height) * scale);
    r.left = std::max(r.left, pt.x + double(offset) * scale);
    r.top = std::max(r.top, pt.y + double(offset) * scale);
    r.width = std::max(0., right - r.left);
    r.height = std::max(0., bottom - r.top);
    return r;
}

HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_ProviderOptions(ProviderOptions* out) noexcept {
    if (!out) { return E_POINTER; }
    *out = ProviderOptions(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
}
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetPatternProvider(PATTERNID id, IUnknown** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    editor();
    if (id == UIA_TextPatternId || id == UIA_TextPattern2Id) {
        return QueryInterface(__uuidof(ITextProvider2), reinterpret_cast<void**>(out));
    }
    if (id == UIA_TextEditPatternId) {
        return QueryInterface(__uuidof(ITextEditProvider), reinterpret_cast<void**>(out));
    }
    if (id == UIA_ValuePatternId) { return QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(out)); }
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetPropertyValue(PROPERTYID id, VARIANT* out) noexcept try {
    if (!out) { return E_POINTER; }
    VariantInit(out);
    auto& e = editor();
    auto hr = host->GetPropertyOverrideValue(id, out);
    if (hr != S_FALSE) { return hr; }
    switch (id) {
    case UIA_ControlTypePropertyId:
        out->vt = VT_I4;
        out->lVal = e.options().multiline ? UIA_DocumentControlTypeId : UIA_EditControlTypeId;
        break;
    case UIA_ValueValuePropertyId:
        THROW_IF_FAILED(get_Value(&out->bstrVal));
        out->vt = VT_BSTR;
        break;
    case UIA_ValueIsReadOnlyPropertyId:
        out->vt = VT_BOOL;
        out->boolVal = e.options().readOnly ? VARIANT_TRUE : VARIANT_FALSE;
        break;
    case UIA_IsControlElementPropertyId:
    case UIA_IsContentElementPropertyId:
        out->vt = VT_BOOL;
        out->boolVal = VARIANT_TRUE;
        break;
    case UIA_IsKeyboardFocusablePropertyId:
        out->vt = VT_BOOL;
        out->boolVal = e.focusable() && e.enabled() && e.host_window()->enabled() ? VARIANT_TRUE : VARIANT_FALSE;
        break;
    case UIA_IsOffscreenPropertyId:
        out->vt = VT_BOOL;
        out->boolVal = host->IsVisible() == S_OK ? VARIANT_FALSE : VARIANT_TRUE;
        break;
    }
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    editor();
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::Navigate(NavigateDirection dir, IRawElementProviderFragment** out) noexcept
    try {
    editor();
    return host->GetAdjacentFragment(dir, out);
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetRuntimeId(SAFEARRAY** out) noexcept try {
    editor();
    return host->GetRuntimeIdPrefix(out);
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_BoundingRectangle(UiaRect* out) noexcept try {
    if (!out) { return E_POINTER; }
    editor();
    return host->GetBoundaryRectangle(out);
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    editor();
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::SetFocus() noexcept try {
    auto& e = editor();
    return e.host_window()->focus_element(e) ? S_OK : UIA_E_INVALIDOPERATION;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    auto root = editor().host_window()->automation_provider();
    return root ? root->QueryInterface(IID_PPV_ARGS(out)) : UIA_E_ELEMENTNOTAVAILABLE;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::SetValue(LPCWSTR value) noexcept try {
    if (!value) { return E_INVALIDARG; }
    auto& e = editor();
    if (!e.enabled() || !e.host_window()->enabled()) { return UIA_E_ELEMENTNOTENABLED; }
    if (e.options().readOnly) { return UIA_E_INVALIDOPERATION; }
    const auto keep = ElementProvider::retain(*e.host_window(), e);
    e.set_text(value);
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_Value(BSTR* out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    editor();
    THROW_IF_FAILED(host->engine->TxGetText(out));
    if (!*out) { *out = string_copy({}); }
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_IsReadOnly(BOOL* out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = editor().options().readOnly;
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_DocumentRange(ITextRangeProvider** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    *out = make(at(0, length())).detach();
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::get_SupportedTextSelection(SupportedTextSelection* out) noexcept try {
    if (!out) { return E_POINTER; }
    editor();
    *out = SupportedTextSelection_Single;
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetSelection(SAFEARRAY** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    auto s = editor().selection();
    one(make(at(s.start, s.end)).get(), out);
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetCaretRange(BOOL* active, ITextRangeProvider** out) noexcept try {
    if (!out || !active) { return E_POINTER; }
    *out = nullptr;
    auto s = editor().selection();
    wil::com_ptr<ITextSelection> sel;
    THROW_IF_FAILED(doc()->GetSelection(sel.put()));
    LONG flags{};
    THROW_IF_FAILED(sel->GetFlags(&flags));
    auto cp = flags & tomSelStartActive ? s.start : s.end;
    *active = host->active;
    *out = make(at(cp, cp)).detach();
    return S_OK;
} CATCH_RETURN()
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::RangeFromChild(IRawElementProviderSimple*,
                                                              ITextRangeProvider** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    return E_INVALIDARG;
}
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::RangeFromAnnotation(IRawElementProviderSimple*,
                                                                   ITextRangeProvider** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    return E_INVALIDARG;
}
LONG TextBox::Host::Peer::hit(UiaPoint p) const {
    editor();
    POINT xy{static_cast<LONG>(std::lround(p.x)), static_cast<LONG>(std::lround(p.y))};
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), !host->TxScreenToClient(&xy));
    POINTL local{xy.x, xy.y};
    auto cp = static_cast<LONG>(host->send(EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&local)));
    return std::clamp(cp, 0L, length());
}
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::RangeFromPoint(UiaPoint p, ITextRangeProvider** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    auto cp = hit(p);
    *out = make(at(cp, cp)).detach();
    return S_OK;
} CATCH_RETURN()
wil::com_ptr<ITextRange2> TextBox::Host::Peer::visible() const {
    if (!editor().options().multiline) {
        // Scrolled letters can reach into the left inset.
        const auto clip = host->box->viewport_bounds(true);
        if (clip.width <= 0 || clip.height <= 0) { return {}; }
        return at(0, length());
    }
    auto b = bounds();
    if (b.height <= 0 || b.width <= 0) { return {}; }
    auto first = hit({b.left, b.top});
    auto last = hit({b.left + b.width - 1, b.top + b.height - 1});
    auto r = at(std::min(first, last), std::max(first, last));
    LONG n{};
    THROW_IF_FAILED(r->StartOf(tomLine, tomExtend, &n));
    THROW_IF_FAILED(r->EndOf(tomLine, tomExtend, &n));
    if (position(*r, endEdge) > length()) { THROW_IF_FAILED(r->SetEnd(length())); }
    return r;
}
HRESULT STDMETHODCALLTYPE TextBox::Host::Peer::GetVisibleRanges(SAFEARRAY** out) noexcept try {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    auto v = visible();
    if (!v || editor().options().multiline) {
        one(v ? make(std::move(v)).get() : nullptr, out);
        return S_OK;
    }
    const auto spans = host->visible_line(*v);
    if (spans.empty()) {
        one(make(at(0, 0)).get(), out);
        return S_OK;
    }
    Array result{SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(spans.size()))};
    THROW_IF_NULL_ALLOC(result.get());
    LONG i{};
    for (auto [start, end] : spans) {
        THROW_IF_FAILED(SafeArrayPutElement(result.get(), &i, make(at(start, end)).get()));
        ++i;
    }
    *out = result.release();
    return S_OK;
} CATCH_RETURN()

void TextBox::Host::create_peer() {
    auto peer = winrt::make_self<Peer>(this);
    provider = peer.get();
    // A TSF sink can synchronously request the peer during registration.
    connecting = false;
    peer->listen();
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), provider.get() != peer.get());
}
}
