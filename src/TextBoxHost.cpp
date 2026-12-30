#include "TextBoxHost.hpp"
#include <composia/Application.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace composia {
namespace {
struct RichEdit {
    wil::unique_hmodule dll{LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)};
    template <class T> T symbol(const char* name) {
        auto address = GetProcAddress(dll.get(), name);
        THROW_LAST_ERROR_IF_NULL(address);
        return std::bit_cast<T>(address);
    }
    PCreateTextServices create = symbol<PCreateTextServices>("CreateTextServices");
    PShutdownTextServices shutdown = symbol<PShutdownTextServices>("ShutdownTextServices");
    IID services = *symbol<const IID*>("IID_ITextServices2");
    IID host = *symbol<const IID*>("IID_ITextHost");
    IID host2 = *symbol<const IID*>("IID_ITextHost2");
    IID overrides = *symbol<const IID*>("IID_IRicheditUiaOverrides");
};
const RichEdit& rich_edit() {
    static const RichEdit api;
    return api;
}
LONG rounded(float n) {
    return static_cast<LONG>(std::clamp(std::round(static_cast<double>(n)), double(LONG_MIN), double(LONG_MAX)));
}
}

TextBox::Host::Host(TextBox& owner) : box(&owner) {
    fill_format();
    paragraph.cbSize = sizeof(paragraph);
    paragraph.dwMask = PFM_ALIGNMENT;
    paragraph.wAlignment = PFA_LEFT;
}

void TextBox::Host::fill_format() {
    const auto& o = box->options();
    format = {};
    format.cbSize = sizeof(format);
    format.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_CHARSET | CFM_WEIGHT | CFM_ITALIC;
    format.wWeight = static_cast<WORD>(o.fontWeight);
    // The automatic color of rich text follows the options, and stays out of its RTF.
    format.dwEffects = (o.italic ? CFE_ITALIC : 0) | (o.richText ? CFE_AUTOCOLOR : 0);
    format.yHeight = rounded(o.fontSize * 15); // DIPs to twips
    format.crTextColor = o.foreground;
    format.bCharSet = DEFAULT_CHARSET;
    wcscpy_s(format.szFaceName, o.fontFamily.c_str());
}

void TextBox::Host::apply_format() {
    THROW_IF_FAILED(engine->OnTxPropertyBitsChange(TXTBIT_CHARFORMATCHANGE, TXTBIT_CHARFORMATCHANGE));
}

void TextBox::Host::clear() {
    THROW_IF_FAILED(engine->TxSetText(L""));
    apply_format();
}

void TextBox::Host::replace_document(const std::function<void()>& fill) {
    const wil::com_ptr<Host> self = this;
    Replaced heard;
    {
        replacing = &heard;
        const auto done = wil::scope_exit([&] { replacing = nullptr; });
        fill();
        send(EM_EMPTYUNDOBUFFER);
        box->mark_saved();
    }
    box->invalidate();
    if (heard.text) { notify_edit(EN_CHANGE); }
    if (heard.selection) { notify_edit(EN_SELCHANGE); }
}

LONG TextBox::Host::length() const {
    GETTEXTLENGTHEX query{GTL_PRECISE | GTL_NUMCHARS, 1200};
    return static_cast<LONG>(send(EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&query)));
}

std::wstring TextBox::Host::text() const {
    wil::unique_bstr value;
    THROW_IF_FAILED(engine->TxGetText(value.put()));
    std::wstring_view all{value.get(), SysStringLen(value.get())};
    if (box->options().richText && all.ends_with(L'\r')) { all.remove_suffix(1); }   // Ends every rich document.
    return std::wstring{all};
}

void TextBox::Host::restyle(bool font) {
    fill_format();
    if (!engine) { return; }
    // Rich text keeps the fonts it has. An empty document takes a new one for what comes, but keeps
    // what the user chose for it when only the colors change.
    if (!box->options().richText || (font && !length() && !send(EM_CANUNDO))) { apply_format(); }
    THROW_IF_FAILED(engine->OnTxPropertyBitsChange(TXTBIT_VIEWINSETCHANGE, TXTBIT_VIEWINSETCHANGE));
}

void TextBox::Host::initialize() {
    THROW_IF_FAILED(OleInitialize(nullptr));
    ole = true;
    wil::com_ptr<IUnknown> unknown;
    THROW_IF_FAILED(rich_edit().create(nullptr, this, unknown.put()));
    THROW_IF_FAILED(unknown->QueryInterface(rich_edit().services, engine.put_void()));
    const bool rich = box->options().richText;
    send(EM_SETTEXTMODE, (rich ? TM_RICHTEXT : TM_PLAINTEXT) | TM_MULTILEVELUNDO | TM_MULTICODEPAGE);
    if (rich) {
        send(EM_SETTYPOGRAPHYOPTIONS, TO_ADVANCEDTYPOGRAPHY, TO_ADVANCEDTYPOGRAPHY);    // Justified text needs it.
        // Reading a link to another program's object could sign in to the server it names (CVE-2023-36563).
        constexpr UINT disableLinkConversion = WM_USER + 404;     // EM_SETDISABLEOLELINKCONVERSION, which older SDKs lack.
        send(disableLinkConversion, 0, TRUE);
    }
    send(EM_SETEDITSTYLE, SES_LOGICALCARET, SES_LOGICALCARET);
    send(EM_SETEDITSTYLEEX, SES_EX_USEMOUSEWPARAM, SES_EX_USEMOUSEWPARAM);
    send(EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SELCHANGE | ENM_SCROLL);
}

void TextBox::Host::shutdown() noexcept {
    deactivate();
    provider.reset();
    box = nullptr;
    if (engine && SUCCEEDED(rich_edit().shutdown(engine.get()))) { (void)engine.detach(); }
    engine.reset();
    if (ole) {
        OleUninitialize();
        ole = false;
    }
}

HRESULT TextBox::Host::QueryInterface(REFIID iid, void** result) noexcept {
    if (!result) { return E_POINTER; }
    *result = nullptr;
    if (iid == IID_IUnknown || iid == rich_edit().host || iid == rich_edit().host2) {
        *result = static_cast<ITextHost2*>(this);
    } else if (iid == __uuidof(IRichEditUiaInformation)) {
        *result = static_cast<IRichEditUiaInformation*>(this);
    } else if (iid == __uuidof(IRawElementProviderWindowlessSite)) {
        *result = static_cast<IRawElementProviderWindowlessSite*>(this);
    } else if (iid == rich_edit().overrides) {
        *result = static_cast<IRicheditUiaOverrides*>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}
ULONG TextBox::Host::Release() noexcept {
    const auto count = --references;
    if (!count) { delete this; }
    return count;
}

HWND TextBox::Host::hwnd() const noexcept {
    auto* window = box ? box->host_window() : nullptr;
    return window ? window->hwnd() : nullptr;
}

RECT TextBox::Host::client() const noexcept {
    const auto b = box ? box->bounds() : layout::Rect{};
    return {0, 0, std::max(1L, rounded(b.width)), std::max(1L, rounded(b.height))};
}

void TextBox::Host::sync() {
    if (!hwnd()) { return; }
    auto r = client();
    if (!inPlace) {
        THROW_IF_FAILED(engine->OnTxInPlaceActivate(&r));
        inPlace = true;
        arranged = r;
    } else if (!EqualRect(&r, &arranged)) {
        THROW_IF_FAILED(engine->OnTxPropertyBitsChange(TXTBIT_CLIENTRECTCHANGE | TXTBIT_EXTENTCHANGE, 0));
        arranged = r;
    }
}

LRESULT TextBox::Host::send(UINT msg, WPARAM w, LPARAM l) const {
    LRESULT result{};
    THROW_IF_FAILED(engine->TxSendMessage(msg, w, l, &result));
    return result;
}

POINT TextBox::Host::scroll_position() const {
    POINT point{};
    send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&point));
    return point;
}

std::optional<LRESULT> TextBox::Host::input(UINT msg, WPARAM w, LPARAM l) {
    LRESULT result{};
    auto hr = engine->TxSendMessage(msg, w, l, &result);
    if (hr == S_FALSE || hr == S_MSG_KEY_IGNORED) { return std::nullopt; }
    THROW_IF_FAILED(hr);
    return result;
}

void TextBox::Host::focus(bool value) {
    if (value == active) { return; }
    if (value) {
        sync();
        if (!inPlace) { return; }
        // Enabling TSF without an active window can stall construction for seconds.
        if (!tsfInitialized) {
            send(EM_SETEDITSTYLE, SES_USECTF, SES_USECTF);
            tsfInitialized = true;
        }
        THROW_IF_FAILED(engine->OnTxUIActivate());
        active = true;
        send(WM_SETFOCUS);
        if (box) { box->focusChanged_.emit(true); }
    } else {
        active = false;
        send(WM_KILLFOCUS);
        THROW_IF_FAILED(engine->OnTxUIDeactivate());
        TxSetCapture(FALSE);
        TxDestroyCaret();
        if (box) { box->focusChanged_.emit(false); }
    }
    invalidate();
}
void TextBox::Host::deactivate() noexcept {
    auto restore = wil::scope_exit([&, previous = std::exchange(connecting, true)] { connecting = previous; });
    if (provider) {
        UiaDisconnectProvider(provider.get());
        // Only the native Rich Edit provider must survive a move to another tree.
        if (box && !box->options().passwordChar) { provider.reset(); }
    }
    try {
        focus(false);
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    if (inPlace) {
        inPlace = false;
        LOG_IF_FAILED(engine->OnTxInPlaceDeactivate());
    }
    TxSetCapture(FALSE);
    TxDestroyCaret();
    blinkTimer.reset();
    timers.clear();
}

void TextBox::Host::invalidate(const RECT* r) noexcept {
    if (!box) { return; }
    try {
        // IME preedit can hide or reveal the entire hint without EN_CHANGE.
        // Only the host's own caret updates can safely stay local in that case.
        if (!r || (r != &caret && !box->options().placeholder.empty())) {
            box->invalidate();
        } else if (!IsRectEmpty(r)) {
            box->invalidate({float(r->left), float(r->top), float(r->right - r->left), float(r->bottom - r->top)});
        }
    } catch (...) {
        if (auto* w = box->host_window()) { w->application().report_error(std::current_exception()); }
    }
}

BOOL TextBox::Host::TxSetTimer(UINT id, UINT delay) {
    auto* window = box ? box->host_window() : nullptr;
    if (!window || !window->hwnd()) { return FALSE; }
    try {
        auto& timer = timers[id];
        if (!timer) { timer = std::make_unique<Timer>(window->application(), [this, id] { (void)input(WM_TIMER, id, 0); }); }
        timer->start(std::chrono::milliseconds{delay}, true);
        return TRUE;
    } catch (...) { return FALSE; }
}
void TextBox::Host::TxKillTimer(UINT id) {
    if (auto i = timers.find(id); i != timers.end()) { timers.erase(i); }
}

void TextBox::Host::blink(bool restart) noexcept {
    if (blinkTimer) { blinkTimer->stop(); }
    caretOn = restart && active && showCaret;
    auto* window = box ? box->host_window() : nullptr;
    if (caretOn && window && window->hwnd()) {
        const auto delay = GetCaretBlinkTime();
        if (delay && delay != INFINITE) {
            try {
                if (!blinkTimer) {
                    blinkTimer = std::make_unique<Timer>(window->application(), [this] {
                        caretOn = !caretOn;
                        invalidate(&caret);
                    });
                }
                blinkTimer->start(std::chrono::milliseconds{delay}, true);
            } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        }
    }
    invalidate(&caret);
}
BOOL TextBox::Host::TxCreateCaret(HBITMAP bitmap, INT width, INT height) {
    invalidate(&caret);
    const auto flags = reinterpret_cast<UINT_PTR>(bitmap);
    caret.right = caret.left + ((flags & CARET_NULL) ? 0 : std::max(1, width));
    caret.bottom = caret.top + std::max(0, height);
    if (active && hwnd()) { nativeCaret = CreateCaret(hwnd(), nullptr, 1, std::max(1, height)) != FALSE; }
    return TRUE;
}
BOOL TextBox::Host::TxSetCaretPos(INT x, INT y) {
    invalidate(&caret);
    OffsetRect(&caret, x - caret.left, y - caret.top);
    if (nativeCaret && hwnd()) {
        POINT pt{x, y};
        if (TxClientToScreen(&pt) && ScreenToClient(hwnd(), &pt)) { SetCaretPos(pt.x, pt.y); }
    }
    blink(true);
    return TRUE;
}
BOOL TextBox::Host::TxShowCaret(BOOL show) {
    showCaret = show != FALSE;
    blink(true);
    return TRUE;
}
HRESULT TextBox::Host::TxDestroyCaret() {
    showCaret = false;
    blink(false);
    if (nativeCaret) {
        DestroyCaret();
        nativeCaret = false;
    }
    return S_OK;
}

void TextBox::Host::TxSetCapture(BOOL take) {
    if (take && hwnd()) {
        try { captured = box->capture_pointer(); }
        catch (...) {
            if (auto* w = box->host_window()) { w->application().report_error(std::current_exception()); }
        }
    } else if (captured) {
        // A release requested by Rich Edit itself is not a loss of capture.
        captured = false;
        box->release_pointer();
    }
}
void TextBox::Host::TxSetFocus() {
    if (box && box->host_window() && (!box->focused() || !box->host_window()->focused())) {
        try {
            auto& w = *box->host_window();
            w.focus_element(*box);
        } catch (...) { box->host_window()->application().report_error(std::current_exception()); }
    }
}
BOOL TextBox::Host::TxClientToScreen(LPPOINT pt) {
    if (!hwnd()) { return FALSE; }
    auto b = box->viewport_bounds();
    const float scale = box->host_window()->scale();
    pt->x = rounded((b.x + float(pt->x)) * scale);
    pt->y = rounded((b.y + float(pt->y)) * scale);
    return ClientToScreen(hwnd(), pt);
}
BOOL TextBox::Host::TxScreenToClient(LPPOINT pt) {
    if (!hwnd() || !ScreenToClient(hwnd(), pt)) { return FALSE; }
    auto local = box->host_window()->to_dips(*pt);
    auto b = box->viewport_bounds();
    pt->x = rounded(local.x - b.x);
    pt->y = rounded(local.y - b.y);
    return TRUE;
}
HRESULT TextBox::Host::GetBoundaryRectangle(UiaRect* value) noexcept {
    if (!value) { return E_POINTER; }
    *value = {};
    if (!hwnd()) { return UIA_E_ELEMENTNOTAVAILABLE; }
    auto b = box->viewport_bounds(true);
    POINT pt{};
    if (!ClientToScreen(hwnd(), &pt)) { return UIA_E_ELEMENTNOTAVAILABLE; }
    const auto s = box->host_window()->scale();
    *value = {pt.x + double(b.x) * s, pt.y + double(b.y) * s, double(b.width) * s, double(b.height) * s};
    return S_OK;
}
HRESULT TextBox::Host::IsVisible() noexcept {
    UiaRect r{};
    return SUCCEEDED(GetBoundaryRectangle(&r)) && IsWindowVisible(hwnd()) && r.width > 0 && r.height > 0 ? S_OK
                                                                                                         : S_FALSE;
}
HRESULT TextBox::Host::TxGetViewInset(LPRECT r) {
    const LONG inset = box ? rounded(box->options().padding * (2540.f / 96.f)) : 0;
    *r = {inset, inset, inset, inset};
    return S_OK;
}
HRESULT TextBox::Host::TxGetExtent(LPSIZEL s) {
    const auto r = client();
    *s = {MulDiv(r.right, 2540, 96), MulDiv(r.bottom, 2540, 96)};
    return S_OK;
}
COLORREF TextBox::Host::TxGetSysColor(int index) {
    if (box) {
        if (index == COLOR_HIGHLIGHT) { return box->options().selectionColor; }
        if (index == COLOR_HIGHLIGHTTEXT) { return box->options().selectedTextColor; }
        if (index == COLOR_WINDOW) { return box->options().background; }
        if (index == COLOR_WINDOWTEXT) { return box->options().foreground; }
    }
    return GetSysColor(index);
}
HRESULT TextBox::Host::TxGetScrollBars(DWORD* value) {
    // The scroll styles make Rich Edit track its ranges. The host draws no scrollbars itself.
    const bool multiline = box && box->options().multiline;
    const bool sideways = !multiline || !box->options().wordWrap;
    *value = (multiline ? WS_VSCROLL | ES_AUTOVSCROLL : 0) | (sideways ? ES_AUTOHSCROLL : 0) |
             (multiline && sideways ? WS_HSCROLL : 0);
    return S_OK;
}
HRESULT TextBox::Host::TxGetWindowStyles(DWORD* style, DWORD* ex) {
    TxGetScrollBars(style);
    if (box && box->options().multiline) { *style |= ES_MULTILINE | ES_WANTRETURN; }
    *ex = 0;
    return S_OK;
}
HRESULT TextBox::Host::TxGetPropertyBits(DWORD mask, DWORD* bits) {
    DWORD flags = TXTBIT_D2DDWRITE | TXTBIT_HIDESELECTION | TXTBIT_SAVESELECTION | TXTBIT_DISABLEDRAG;
    if (box && box->options().multiline) { flags |= TXTBIT_MULTILINE | (box->options().wordWrap ? TXTBIT_WORDWRAP : 0); }
    if (box && box->options().richText) { flags |= TXTBIT_RICHTEXT; }
    if (box && box->options().readOnly) { flags |= TXTBIT_READONLY; }
    if (box && box->options().passwordChar) { flags |= TXTBIT_USEPASSWORD; }
    *bits = flags & mask;
    return S_OK;
}
HRESULT TextBox::Host::TxNotify(DWORD code, void*) {
    wil::com_ptr<Host> self = this;
    // Only the first selection notification belongs to the move. A listener can change it again.
    const bool caretOnly = code == EN_SELCHANGE && std::exchange(movingCaret, false);
    if (code == EN_CHANGE || (code == EN_SELCHANGE && !caretOnly) || code == EN_VSCROLL || code == EN_HSCROLL) {
        invalidate();
    }
    if (code == EN_CHANGE || code == EN_SELCHANGE) {
        if (replacing) { (code == EN_CHANGE ? replacing->text : replacing->selection) = true; }
        else { notify_edit(code); }
    }
    // Rich Edit is still in the middle of the change. Report it from the message loop, once.
    const auto report = [&](bool Host::* pending, Signal<> TextBox::* signal) {
        if (!box || this->*pending || !box->host_window()) { return; }
        this->*pending = box->host_window()->application().post([self, pending, signal] {
            (*self).*pending = false;
            if (self->box && self->box->host_window()) { (self->box->*signal).emit(); }
        });
    };
    try {
        if (code == EN_CHANGE) { report(&Host::changePending, &TextBox::changed_); }
        if (code == EN_SELCHANGE && box && box->selectionChanged_.connected()) {
            report(&Host::selectionPending, &TextBox::selectionChanged_);
        }
    } catch (...) { return E_FAIL; }
    return S_OK;
}

}
