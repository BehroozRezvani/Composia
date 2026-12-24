#include "ElementAutomation.hpp"
#include "TextBoxHost.hpp"
#include <algorithm>

namespace composia {
IRawElementProviderSimple* TextBox::Host::automation_provider() {
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), !hwnd());
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), connecting);
    wil::com_ptr<Host> self = this;
    connecting = true;
    auto finish = wil::scope_exit([&] { connecting = false; });
    sync();
    if (!provider) {
        static std::atomic<LONG> nextSite{};
        siteId = ++nextSite;
        if (!box->options().passwordChar) {
            create_peer();
            return provider.get();
        }
        const auto factory = engine.query<IRicheditWindowlessAccessibility>();
        THROW_IF_FAILED(factory->CreateProvider(this, provider.put()));
    }
    return provider.get();
}

void TextBox::Host::notify_edit(DWORD code) noexcept try {
    if (connecting || !box || box->options().passwordChar || !UiaClientsAreListening()) { return; }
    // A listener on the window can precede the first request for this child.
    auto current = provider ? provider : ElementAutomation::simple(*box);
    if (!current) { return; }
    if (code == EN_SELCHANGE) {
        UiaRaiseAutomationEvent(current.get(), UIA_Text_TextSelectionChangedEventId);
        return;
    }
    // Publishing may detach the field or synchronously change it again.
    const auto revision = ++editRevision;
    UiaRaiseAutomationEvent(current.get(), UIA_Text_TextChangedEventId);
    // Materializing Value copies the entire document on each keystroke.
    if (revision == editRevision && current == provider && box && box->host_window() &&
        ElementAutomation::wants_value(*box->host_window())) {
        ElementProvider::notify_property(*current, UIA_ValueValuePropertyId);
    }
} catch (...) { LOG_CAUGHT_EXCEPTION(); }

HRESULT TextBox::Host::GetAdjacentFragment(NavigateDirection dir, IRawElementProviderFragment** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    return hwnd() ? ElementAutomation::navigate(*box->host_window(), box, dir, out) : UIA_E_ELEMENTNOTAVAILABLE;
}
HRESULT TextBox::Host::GetRuntimeIdPrefix(SAFEARRAY** out) noexcept {
    if (!out) { return E_POINTER; }
    *out = nullptr;
    if (!hwnd()) { return UIA_E_ELEMENTNOTAVAILABLE; }
    auto* array = SafeArrayCreateVector(VT_I4, 0, 2);
    if (!array) { return E_OUTOFMEMORY; }
    auto* data = static_cast<LONG*>(array->pvData);
    data[0] = UiaAppendRuntimeId;
    data[1] = siteId;
    *out = array;
    return S_OK;
}
HRESULT TextBox::Host::GetPropertyOverrideValue(PROPERTYID property, VARIANT* out) noexcept {
    if (!out) { return E_POINTER; }
    VariantInit(out);
    if (!hwnd()) { return UIA_E_ELEMENTNOTAVAILABLE; }
    if (property == UIA_NamePropertyId) {
        if (box->accessibility() && !box->accessibility()->name.empty()) {
            return ElementAutomation::metadata(*box, property, out);
        }
        out->vt = VT_BSTR;
        out->bstrVal = SysAllocString(box->options().name.c_str());
        return out->bstrVal ? S_OK : E_OUTOFMEMORY;
    }
    if (property == UIA_HelpTextPropertyId && !box->options().placeholder.empty() &&
        (!box->accessibility() || box->accessibility()->helpText.empty()) && box->tooltip().empty()) {
        out->vt = VT_BSTR;
        out->bstrVal = SysAllocString(box->options().placeholder.c_str());
        return out->bstrVal ? S_OK : E_OUTOFMEMORY;
    }
    if (property == UIA_IsPasswordPropertyId) {
        out->vt = VT_BOOL;
        out->boolVal = box->options().passwordChar ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
    }
    if (property == UIA_ValueValuePropertyId && box->options().passwordChar) {
        // A password's value is not read out.
        out->vt = VT_BSTR;
        out->bstrVal = SysAllocString(L"");
        return out->bstrVal ? S_OK : E_OUTOFMEMORY;
    }
    if (property == UIA_HasKeyboardFocusPropertyId || property == UIA_IsEnabledPropertyId) {
        out->vt = VT_BOOL;
        out->boolVal = (property == UIA_IsEnabledPropertyId ? box->enabled() && box->host_window()->enabled()
                                                            : box->focused() && box->host_window()->focused())
                           ? VARIANT_TRUE
                           : VARIANT_FALSE;
        return S_OK;
    }
    if (box->accessibility()) {
        try { return ElementAutomation::metadata(*box,property,out); } CATCH_RETURN();
    }
    return S_FALSE;
}

std::vector<layout::Rect> TextBox::selection_rectangles() const {
    std::vector<layout::Rect> result;
    const auto selected = selection();
    if (!host_window() || selected.start == selected.end) { return result; }
    if (!options_.passwordChar) { return host_->range_rectangles(selected.start, selected.end); }
    wil::com_ptr<IUnknown> pattern;
    THROW_IF_FAILED(host_->automation_provider()->GetPatternProvider(UIA_TextPatternId, pattern.put()));
    THROW_HR_IF_NULL(E_NOINTERFACE, pattern);
    using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
    Array ranges;
    THROW_IF_FAILED(pattern.query<ITextProvider>()->GetSelection(ranges.put()));
    if (!ranges || !ranges.get()->rgsabound[0].cElements) { return result; }
    LONG first = ranges.get()->rgsabound[0].lLbound;
    wil::com_ptr<IUnknown> unknown;
    THROW_IF_FAILED(SafeArrayGetElement(ranges.get(), &first, unknown.put()));
    Array rectangles;
    UiaRect clip{};
    THROW_IF_FAILED(host_->GetBoundaryRectangle(&clip));
    if (clip.width <= 0 || clip.height <= 0) { return result; }
    const auto range = unknown.query<ITextRangeProvider>();
    auto hr = range->GetBoundingRectangles(rectangles.put());
    if (hr == E_UNEXPECTED && options_.multiline) {
        // Rich Edit can fail when the selection ends below the viewport. Limit the
        // query to the last visible line without moving the editor's selection.
        const UiaPoint point{clip.left + std::min(1., clip.width / 2),
                             clip.top + clip.height - std::min(1., clip.height / 2)};
        wil::com_ptr<ITextRangeProvider> line;
        THROW_IF_FAILED(pattern.query<ITextProvider>()->RangeFromPoint(point, line.put()));
        THROW_HR_IF_NULL(hr, line);
        THROW_IF_FAILED(line->ExpandToEnclosingUnit(TextUnit_Line));
        constexpr auto end = TextPatternRangeEndpoint_End;
        int delta{};
        THROW_IF_FAILED(range->CompareEndpoints(end, line.get(), end, &delta));
        THROW_HR_IF(hr, delta <= 0);
        THROW_IF_FAILED(range->CompareEndpoints(TextPatternRangeEndpoint_Start, line.get(), end, &delta));
        if (delta >= 0) { return result; }
        THROW_IF_FAILED(range->MoveEndpointByRange(end, line.get(), end));
        hr = range->GetBoundingRectangles(rectangles.put());
    }
    THROW_IF_FAILED(hr);
    if (!rectangles) { return result; }
    const auto count = rectangles.get()->rgsabound[0].cElements;
    const auto data = static_cast<const double*>(rectangles.get()->pvData);
    POINT origin{};
    THROW_IF_WIN32_BOOL_FALSE(host_->TxClientToScreen(&origin));
    const double scale = host_window()->scale();
    result.reserve(count / 4);
    for (ULONG i = 0; i + 3 < count; i += 4) {
        const auto x = std::max(data[i], clip.left), y = std::max(data[i + 1], clip.top);
        const auto right = std::min(data[i] + data[i + 2], clip.left + clip.width);
        const auto bottom = std::min(data[i + 1] + data[i + 3], clip.top + clip.height);
        if (right > x && bottom > y) {
            result.push_back({float((x - origin.x) / scale), float((y - origin.y) / scale), float((right - x) / scale),
                              float((bottom - y) / scale)});
        }
    }
    return result;
}
}
