#pragma once
#include "TextBoxHost.hpp"
#include <msctf.h>
#include <tom.h>

template<> inline bool winrt::is_guid_of<ITextProvider2>(guid const& id) noexcept {
    return is_guid_of<ITextProvider2, ITextProvider>(id);
}
template<> inline bool winrt::is_guid_of<ITextRangeProvider2>(guid const& id) noexcept {
    return is_guid_of<ITextRangeProvider2, ITextRangeProvider>(id);
}

namespace composia {
namespace text_automation {
using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
using Edge = TextPatternRangeEndpoint;
constexpr auto startEdge = TextPatternRangeEndpoint_Start, endEdge = TextPatternRangeEndpoint_End;
inline long position(ITextRange& range, Edge edge) {
    LONG cp{};
    THROW_HR_IF(E_INVALIDARG, edge != startEdge && edge != endEdge);
    THROW_IF_FAILED(edge == startEdge ? range.GetStart(&cp) : range.GetEnd(&cp));
    return cp;
}
inline BSTR string_copy(std::wstring_view s) {
    auto b = SysAllocStringLen(s.data(), static_cast<UINT>(s.size()));
    THROW_IF_NULL_ALLOC(b);
    return b;
}
inline void one(IUnknown* value, SAFEARRAY** out) {
    Array a{SafeArrayCreateVector(VT_UNKNOWN, 0, value ? 1 : 0)};
    THROW_IF_NULL_ALLOC(a.get());
    LONG index = 0;
    if (value) { THROW_IF_FAILED(SafeArrayPutElement(a.get(), &index, value)); }
    *out = a.release();
}

// Both queries walk a private copy. Searches never move the client's live range.
struct Attributes {
    wil::com_ptr<ITextRange2> run;
    const TextBox::Options& options;
    HRESULT value(TEXTATTRIBUTEID, VARIANT*);
    bool find(TEXTATTRIBUTEID, const VARIANT&, bool);
    template <class Visit> void each(TEXTATTRIBUTEID, bool, Visit);
};
}

// Each attachment has a distinct peer. A range holds this identity and a live
// TOM range, so Rich Edit updates its endpoints without a history of past edits.
struct TextBox::Host::Peer : winrt::implements<Peer, IRawElementProviderSimple, IRawElementProviderFragment,
                                               ITextProvider2, ITextEditProvider, IValueProvider, winrt::non_agile> {
    struct Range;
    wil::com_ptr<Host> host;

    struct Subscription;
    struct Watch;
    struct Observer;
    Connection focusConnection;
    winrt::com_ptr<Observer> observer;
    winrt::com_ptr<Watch> watch;
    std::unique_ptr<Timer> retry;
    int delay = 16; // Milliseconds, doubled up to 512 while focused and missing a subscription.
    bool registering{};

    explicit Peer(Host*);
    ~Peer();
    bool focused() const noexcept;
    wil::com_ptr<ITfContext> focused_context(ITfContext* popping = nullptr) const;
    wil::com_ptr<ITfSource> focused_source(ITfContext* popping) const;
    void stop() noexcept;
    void schedule(bool verified) noexcept;
    void watch_context() noexcept;
    void listen(ITfContext* popping = nullptr) noexcept;

    TextBox& editor() const;
    wil::com_ptr<ITextDocument2> doc() const;
    wil::com_ptr<ITextRange2> at(LONG start, LONG end) const;
    LONG length() const;
    UiaRect bounds() const;
    LONG hit(UiaPoint) const;
    wil::com_ptr<ITextRange2> visible() const;
    wil::com_ptr<ITextRangeProvider> make(wil::com_ptr<ITextRange2>);

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id, IUnknown** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* out) noexcept override;
    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) noexcept override;
    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection dir, IRawElementProviderFragment** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) noexcept override;
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) noexcept override;
    HRESULT STDMETHODCALLTYPE SetFocus() noexcept override;
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) noexcept override;
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR value) noexcept override;
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) noexcept override;
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) noexcept override;
    HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection* out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetCaretRange(BOOL* active, ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetActiveComposition(ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetConversionTarget(ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple*, ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE RangeFromAnnotation(IRawElementProviderSimple*, ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint p, ITextRangeProvider** out) noexcept override;
    HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY** out) noexcept override;
};
}
