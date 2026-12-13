#include "TextBoxPeer.hpp"
#include <algorithm>
#include <cmath>

namespace composia {
using namespace text_automation;
namespace {
long unit(TextUnit kind) {
    switch (kind) {
    case TextUnit_Character:
        return tomCharacter;
    case TextUnit_Word:
        return tomWord;
    case TextUnit_Line:
        return tomLine;
    case TextUnit_Paragraph:
        return tomParagraph;
    case TextUnit_Format:
        return tomCharFormat;
    case TextUnit_Page:
    case TextUnit_Document:
        return tomStory;
    default:
        THROW_HR(E_INVALIDARG);
    }
}
struct __declspec(uuid("d302451b-4791-40b5-a44a-de54b952f37d")) RangeHandle : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE read(IRawElementProviderSimple*, ITextRange2**) noexcept = 0;
};
}

struct TextBox::Host::Peer::Range : winrt::implements<Range, ITextRangeProvider2, RangeHandle, winrt::non_agile> {
    wil::com_ptr<Peer> peer;
    wil::com_ptr<ITextRange2> text;
    Range(Peer* p, wil::com_ptr<ITextRange2> r) : peer(p), text(std::move(r)) {}
    LONG pos(Edge edge) const {
        peer->editor();
        return position(*text, edge);
    }
    wil::com_ptr<ITextRange2> duplicate() const {
        peer->editor();
        wil::com_ptr<ITextRange2> result;
        THROW_IF_FAILED(text->GetDuplicate2(result.put()));
        return result;
    }
    HRESULT STDMETHODCALLTYPE read(IRawElementProviderSimple* from, ITextRange2** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        peer->editor();
        if (from != peer.get()) { return E_INVALIDARG; }
        text.copy_to(out);
        return S_OK;
    } CATCH_RETURN()
    wil::com_ptr<ITextRange2> other(ITextRangeProvider* target) const {
        wil::com_ptr<RangeHandle> handle;
        THROW_HR_IF(E_INVALIDARG, !target || FAILED(target->QueryInterface(IID_PPV_ARGS(handle.put()))));
        wil::com_ptr<ITextRange2> result;
        THROW_IF_FAILED(handle->read(peer.get(), result.put()));
        return result;
    }
    HRESULT STDMETHODCALLTYPE Clone(ITextRangeProvider** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        *out = peer->make(duplicate()).detach();
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Compare(ITextRangeProvider* target, BOOL* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = FALSE;
        auto r = other(target);
        *out = pos(startEdge) == position(*r, startEdge) && pos(endEdge) == position(*r, endEdge);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE CompareEndpoints(Edge e, ITextRangeProvider* target, Edge to, int* out) noexcept override
        try {
        if (!out) { return E_POINTER; }
        *out = pos(e) - position(*other(target), to);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetText(int limit, BSTR* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (limit < -1) { return E_INVALIDARG; }
        auto r = duplicate();
        const auto a = pos(startEdge);
        if (limit >= 0 && pos(endEdge) - a > limit) { THROW_IF_FAILED(r->SetEnd(a + limit)); }
        THROW_IF_FAILED(r->GetText(out));
        if (!*out) { *out = string_copy({}); }
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetEnclosingElement(IRawElementProviderSimple** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        peer->editor();
        return peer->QueryInterface(IID_PPV_ARGS(out));
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE GetChildren(SAFEARRAY** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        peer->editor();
        one(nullptr, out);
        return S_OK;
    } CATCH_RETURN()
    void shorten(ITextRange& range) const {
        const auto limit = peer->length();
        if (position(range, endEdge) > limit) { THROW_IF_FAILED(range.SetEnd(limit)); }
    }
    // TOM can round a UTF-16 position past a surrogate. UIA caps the count at the request.
    static LONG character_count(int by, LONG moved) { return std::clamp<LONG>(moved, std::min(by, 0), std::max(by, 0)); }
    static bool advance(ITextRange& range, auto move, LONG u, LONG from, int by, LONG& moved) {
        // Rich Edit adds the UTF-16 offset to the delta in a signed LONG.
        if (u == tomCharacter) { by = std::min<LONG>(by, LONG_MAX - from); }
        if (u != tomCharFormat) {
            THROW_IF_FAILED((range.*move)(u, by, &moved));
            return true;
        }
        // In bulk TOM may count multiple format boundaries inside one joined emoji.
        const int step = by > 0 ? 1 : -1;
        for (moved = 0; moved != by; moved += step) {
            LONG count{};
            THROW_IF_FAILED((range.*move)(u, step, &count));
            if (!count) { return false; }
        }
        return true;
    }
    HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit kind) noexcept override try {
        auto r = duplicate();
        auto u = unit(kind);
        LONG n{};
        THROW_IF_FAILED(r->Collapse(tomStart));
        // Rich Edit's UIA word at the end of the document is the final visible unit.
        if (kind == TextUnit_Word && pos(startEdge) > 0 && pos(startEdge) == peer->length()) {
            THROW_IF_FAILED(r->Move(tomCharacter, -1, &n));
        }
        THROW_IF_FAILED(r->Expand(u, &n));
        shorten(*r);
        text = std::move(r);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Move(TextUnit kind, int by, int* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = 0;
        const auto a = pos(startEdge), b = pos(endEdge);
        if (!by) { return S_OK; }
        LONG moved{};
        auto u = unit(kind);
        auto r = peer->at(a, a);
        if (a != b && u != tomCharacter) {
            THROW_IF_FAILED(r->StartOf(u, tomMove, &moved));
        }
        // A partial format move still leaves the duplicate at the last boundary reached.
        advance(*r, &ITextRange::Move, u, a, by, moved);
        if (u == tomCharacter) { moved = character_count(by, moved); }
        if (!moved) { return S_OK; }
        if (a != b) {
            // The insertion point after the final unit cannot start a nonempty range.
            // Back up into that unit, or leave the original range intact if no step fits.
            LONG n{};
            if (moved > 0 && position(*r, startEdge) >= peer->length()) {
                if (--moved == 0) { return S_OK; }
                THROW_IF_FAILED(r->Move(tomCharacter, -1, &n));
            }
            if (u == tomCharacter) {
                // Keep a span on the last visible character. Moving its end follows
                // Rich Edit's caret stops across joined emoji, which Expand can split.
                THROW_IF_FAILED(r->MoveEnd(tomCharacter, 1, &n));
            } else {
                THROW_IF_FAILED(r->Expand(u, nullptr));
            }
        }
        shorten(*r);
        const auto start = position(*r, startEdge), end = position(*r, endEdge);
        if ((a != b && start == end) || (a == start && b == end)) { return S_OK; }
        *out = moved;
        text = std::move(r);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(Edge e, TextUnit kind, int by, int* out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = 0;
        const auto before = pos(e);
        LONG moved{};
        auto u = unit(kind);
        // A duplicate can retain an active start, changing the first character
        // or format step inside a joined emoji. Match UIA's active end.
        auto r = (u == tomCharacter || u == tomCharFormat) ? peer->at(pos(startEdge), pos(endEdge)) : duplicate();
        auto move = e == startEdge ? &ITextRange::MoveStart : &ITextRange::MoveEnd;
        if (!advance(*r, move, u, before, by, moved)) { return S_FALSE; }
        if (position(*r, e) > peer->length() && moved > 0) { --moved; }
        if (u == tomCharacter) { moved = character_count(by, moved); }
        shorten(*r);
        *out = position(*r, e) == before ? 0 : moved;
        text = std::move(r);
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE MoveEndpointByRange(Edge e, ITextRangeProvider* to, Edge edge) noexcept override try {
        auto cp = position(*other(to), edge);
        if (e != startEdge && e != endEdge) { return E_INVALIDARG; }
        return e == startEdge ? text->SetStart(cp) : text->SetEnd(cp);
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE FindText(BSTR value, BOOL back, BOOL ignore, ITextRangeProvider** out) noexcept override
        try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (!SysStringLen(value)) { return E_INVALIDARG; }
        auto r = duplicate();
        const auto count = pos(endEdge) - pos(startEdge);
        if (count == 0) { return S_OK; }
        THROW_IF_FAILED(r->Collapse(back ? tomEnd : tomStart));
        LONG n{};
        THROW_IF_FAILED(r->FindText(value, back ? -count : count, ignore ? 0 : tomMatchCase, &n));
        if (n > 0) { *out = peer->make(std::move(r)).detach(); }
        return S_OK;
    } CATCH_RETURN()

    HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID id, VARIANT* out) noexcept override try {
        if (!out) { return E_POINTER; }
        VariantInit(out);
        return Attributes{duplicate(), peer->editor().options()}.value(id, out);
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID id, VARIANT val, BOOL back,
                                            ITextRangeProvider** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;
        if (pos(startEdge) == pos(endEdge)) { return S_OK; }
        Attributes attributes{duplicate(), peer->editor().options()};
        if (attributes.find(id, val, back)) { *out = peer->make(std::move(attributes.run)).detach(); }
        return S_OK;
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE Select() noexcept override try {
        peer->editor();
        return text->Select();
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE AddToSelection() noexcept override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() noexcept override { return UIA_E_INVALIDOPERATION; }
    HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL top) noexcept override try {
        peer->editor();
        return text->ScrollIntoView(top ? tomStart : tomEnd);
    } CATCH_RETURN()
    HRESULT STDMETHODCALLTYPE ShowContextMenu() noexcept override { return UIA_E_NOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY** out) noexcept override try {
        if (!out) { return E_POINTER; }
        *out = nullptr;

        auto& e = peer->editor();
        auto scale = e.host_window()->scale();
        POINT origin{};
        THROW_IF_WIN32_BOOL_FALSE(peer->host->TxClientToScreen(&origin));
        std::vector<double> coords;
        const LONG first = pos(startEdge), last = pos(endEdge);
        if (first != last) {
            // Host geometry already clips to the viewport. Highlighted spaces
            // and scrolled letters can reach into the text inset.
            for (const auto r : peer->host->range_rectangles(first, last)) {
                coords.insert(coords.end(), {origin.x + double(r.x) * scale, origin.y + double(r.y) * scale,
                                             double(r.width) * scale, double(r.height) * scale});
            }
        } else if (auto visible = peer->visible();
                   visible && first >= position(*visible, startEdge) && first <= position(*visible, endEdge)) {
            const auto clip = peer->bounds();
            LONG l{}, t{}, r{}, b{}, hit{};
            if (text->GetRect(tomClientCoord | tomStart, &l, &t, &r, &b, &hit) == S_OK) {
                const auto x = origin.x + double(l) * scale;
                const auto y = std::max(origin.y + double(t) * scale, clip.top);
                const auto bottom = std::min(clip.top + clip.height, origin.y + double(b) * scale);
                if (x >= clip.left && x < clip.left + clip.width && bottom > y) { coords = {x, y, 1., bottom - y}; }
            }
        }
        Array result{SafeArrayCreateVector(VT_R8, 0, static_cast<ULONG>(coords.size()))};
        THROW_IF_NULL_ALLOC(result.get());
        if (!coords.empty()) { std::copy(coords.begin(), coords.end(), static_cast<double*>(result.get()->pvData)); }
        *out = result.release();
        return S_OK;
    } CATCH_RETURN()
};

wil::com_ptr<ITextRangeProvider> TextBox::Host::Peer::make(wil::com_ptr<ITextRange2> r) {
    const auto range = winrt::make_self<Range>(this, std::move(r));
    return wil::com_ptr<ITextRangeProvider>{range.get()};
}
}
