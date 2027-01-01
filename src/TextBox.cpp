#include "TextBoxHost.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace composia {
namespace {
std::wstring terminated(std::wstring_view text) {
    if (text.size() >= LONG_MAX || text.find(L'\0') != text.npos) {
        throw std::invalid_argument("Rich Edit text must fit a LONG and contain no embedded NUL");
    }
    return std::wstring(text);
}
D2D1_COLOR_F color(COLORREF c) {
    return D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f);
}
}

namespace {
void check_style(const TextBox::Options& o) {
    if (!std::isfinite(o.fontSize) || o.fontSize <= 0 || o.fontSize > 1638 ||
        !std::isfinite(o.padding) || o.padding < 0 || o.padding > 32767 ||
        o.fontWeight < 1 || o.fontWeight > 1000 ||
        o.fontFamily.empty() || o.fontFamily.size() >= LF_FACESIZE ||
        o.fontFamily.find(L'\0') != std::wstring::npos) {
        throw std::invalid_argument("Invalid text box font or padding");
    }
}
// Rich Edit asks for a document in pieces, and hands it out in pieces.
DWORD CALLBACK read_piece(DWORD_PTR cookie, LPBYTE to, LONG room, LONG* done) {
    auto& rest = *reinterpret_cast<std::string_view*>(cookie);
    const auto size = std::min(rest.size(), static_cast<std::size_t>(std::max(0L, room)));
    std::copy_n(rest.data(), size, to);
    rest.remove_prefix(size);
    *done = static_cast<LONG>(size);
    return 0;
}
DWORD CALLBACK write_piece(DWORD_PTR cookie, LPBYTE from, LONG size, LONG* done) noexcept {
    try {
        reinterpret_cast<std::string*>(cookie)->append(reinterpret_cast<const char*>(from), static_cast<std::size_t>(size));
    } catch (...) { return static_cast<DWORD>(E_OUTOFMEMORY); }
    *done = size;
    return 0;
}
layout::Size size_for(const TextBox::Options& o) {
    return {180, (o.multiline ? 4.f : 1.f) * std::ceil(o.fontSize * 1.5f) + 2 * o.padding};
}
}

TextBox::TextBox(Options options, std::wstring_view initial, Painter painter)
    : options_(std::move(options)), painter_(std::move(painter)) {
    check_style(options_);
    if (options_.richText && options_.passwordChar) { throw std::invalid_argument("A password field is plain text"); }
    host_.attach(new Host(*this));
    auto rollback = wil::scope_exit([&] { host_->shutdown(); });
    host_->initialize();
    set_text(initial);
    set_focusable(true);
    set_cursor(Cursor::text);
    set_preferred_size(size_for(options_));
    rollback.release();
}

TextBox::~TextBox() {
    host_->shutdown();
}
std::wstring TextBox::text() const {
    return host_->text();
}
void TextBox::set_text(std::wstring_view text) {
    const auto value = terminated(text);
    host_->replace_document([&] {
        if (options_.richText) { host_->clear(); }
        THROW_IF_FAILED(host_->engine->TxSetText(value.c_str()));
    });
}
std::string TextBox::rtf() const {
    if (!options_.richText) { throw std::logic_error("Only a rich text box has RTF"); }
    std::string result;
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&result), 0, write_piece};
    host_->send(EM_STREAMOUT, SF_RTF, reinterpret_cast<LPARAM>(&stream));
    THROW_HR_IF(HRESULT_FROM_WIN32(stream.dwError), stream.dwError != 0);
    return result;
}
void TextBox::set_rtf(std::string_view text) {
    if (!options_.richText) { throw std::logic_error("Only a rich text box takes RTF"); }
    // Rich Edit takes anything else for plain text, or for nothing at all.
    bool read = text.starts_with("{\\rtf") || text.starts_with("{\\urtf");
    host_->replace_document([&] {
        host_->clear();
        if (!read) { return; }
        EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&text), 0, read_piece};
        host_->send(EM_STREAMIN, SF_RTF, reinterpret_cast<LPARAM>(&stream));
        read = !stream.dwError;
        if (!read) { host_->clear(); }
        select(0, 0);
    });
    if (!read) { throw std::invalid_argument("Not a document in RTF"); }
}
bool TextBox::modified() const {
    return host_->send(EM_GETMODIFY) != 0;
}
void TextBox::mark_saved() {
    host_->send(EM_SETMODIFY, FALSE);
}
TextBox::Selection TextBox::selection() const {
    CHARRANGE r{};
    host_->send(EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&r));
    // All of a rich document takes along the mark that ends it, which text() leaves out.
    if (options_.richText && r.cpMin != r.cpMax) { r.cpMax = std::min(r.cpMax, host_->length()); }
    return {std::min(r.cpMin, r.cpMax), r.cpMax};
}
void TextBox::select(long first, long last) {
    CHARRANGE r{first, last};
    host_->send(EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&r));
    // Rich Edit does not scroll to a selection it hides, as it does without the keyboard. A
    // search field keeps the keyboard while it steps through the matches here.
    const bool hidden = host_->inPlace && !host_->active;
    if (hidden) { THROW_IF_FAILED(host_->engine->OnTxPropertyBitsChange(TXTBIT_HIDESELECTION, 0)); }
    host_->send(EM_SCROLLCARET);
    if (hidden) { THROW_IF_FAILED(host_->engine->OnTxPropertyBitsChange(TXTBIT_HIDESELECTION, TXTBIT_HIDESELECTION)); }
    invalidate();
}
void TextBox::replace_selection(std::wstring_view text) {
    if (options_.readOnly) { return; }
    auto value = terminated(text);
    host_->send(EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(value.c_str()));
}
bool TextBox::undo() {
    return !options_.readOnly && host_->send(EM_UNDO) != 0;
}
bool TextBox::redo() {
    return !options_.readOnly && host_->send(EM_REDO) != 0;
}
void TextBox::copy() {
    if (!options_.passwordChar) { host_->send(WM_COPY); }
}
void TextBox::cut() {
    if (!options_.readOnly && !options_.passwordChar) { host_->send(WM_CUT); }
}
void TextBox::paste() {
    if (options_.readOnly) { return; }
    if (options_.richText) { host_->send(WM_PASTE); }
    else { host_->send(EM_PASTESPECIAL, CF_UNICODETEXT); }
}
void TextBox::set_read_only(bool value) {
    if (options_.readOnly == value) { return; }
    options_.readOnly = value;
    THROW_IF_FAILED(host_->engine->OnTxPropertyBitsChange(TXTBIT_READONLY, value ? TXTBIT_READONLY : 0));
    invalidate();
    update_ime();
}
void TextBox::set_max_length(long value) {
    value = std::max(0L, value);
    if (options_.maxLength == value) { return; }
    options_.maxLength = value;
    THROW_IF_FAILED(host_->engine->OnTxPropertyBitsChange(TXTBIT_MAXLENGTHCHANGE, TXTBIT_MAXLENGTHCHANGE));
}
void TextBox::set_word_wrap(bool value) {
    if (options_.wordWrap == value) { return; }
    options_.wordWrap = value;
    if (!options_.multiline) { return; }
    if (value) {
        // Rich Edit keeps the sideways offset, which wrapped text has no way to undo.
        auto at = host_->scroll_position();
        at.x = 0;
        host_->send(EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&at));
    }
    THROW_IF_FAILED(host_->engine->OnTxPropertyBitsChange(TXTBIT_WORDWRAP | TXTBIT_SCROLLBARCHANGE,
        value ? TXTBIT_WORDWRAP : 0));
    host_->send(EM_SCROLLCARET);
    invalidate();
}
bool TextBox::can_undo() const {
    return !options_.readOnly && host_->send(EM_CANUNDO) != 0;
}
bool TextBox::can_redo() const {
    return !options_.readOnly && host_->send(EM_CANREDO) != 0;
}
void TextBox::set_style(const Options& style) {
    check_style(style);
    const bool resize = options_.fontFamily != style.fontFamily || options_.fontSize != style.fontSize ||
                        options_.fontWeight != style.fontWeight || options_.italic != style.italic ||
                        options_.padding != style.padding;
    options_.fontFamily = style.fontFamily;
    options_.fontSize = style.fontSize;
    options_.fontWeight = style.fontWeight;
    options_.italic = style.italic;
    options_.padding = style.padding;
    options_.foreground = style.foreground;
    options_.background = style.background;
    options_.selectionColor = style.selectionColor;
    options_.selectedTextColor = style.selectedTextColor;
    options_.placeholderColor = style.placeholderColor;
    if (resize) { host_->placeholder.reset(); }
    host_->restyle(resize);
    if (resize) { set_preferred_size(size_for(options_)); }
    invalidate();
}
LRESULT TextBox::send(UINT message, WPARAM wparam, LPARAM lparam) {
    return host_->send(message, wparam, lparam);
}
ITextServices2* TextBox::text_services() const noexcept { return host_->engine.get(); }
void TextBox::set_painter(Painter painter) {
    painter_ = std::move(painter);
    invalidate();
}

void TextBox::paint(ScopedSurfaceDraw& draw) {
    host_->sync();
    if (painter_) {
        painter_(draw, *this);
        return;
    }
    const auto b = bounds();
    auto dc = draw.context().get();
    auto* background = draw.solid_brush(color(options_.background));
    const auto previousAntialias = dc->GetAntialiasMode();
    dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    dc->FillRectangle({0, 0, b.width, b.height}, background);
    dc->SetAntialiasMode(previousAntialias);
    draw_text(draw);
    draw_caret(draw);
    if (b.width >= 1 && b.height >= 1) {
        dc->DrawRectangle({0.5f, 0.5f, b.width - 0.5f, b.height - 0.5f},
                          draw.solid_brush(color(focused() ? options_.selectionColor : GetSysColor(COLOR_GRAYTEXT))));
    }
}
void TextBox::draw_text(ScopedSurfaceDraw& draw) {
    host_->sync();
    const auto r = host_->client();
    const RECTL box{r.left, r.top, r.right, r.bottom};
    auto* dc = draw.context().get();
    D2D1_MATRIX_3X2_F transform{};
    dc->GetTransform(&transform);
    // The atlas offset marks the update's top left in pixels. The current translation
    // includes the element's position and, for a snapshot, the viewport crop.
    float dpiX{}, dpiY{};
    dc->GetDpi(&dpiX, &dpiY);
    const auto offset = draw.update_offset();
    const float left = float(offset.x) * (96.f / dpiX) - transform._31;
    const float top = float(offset.y) * (96.f / dpiY) - transform._32;
    const auto& damage = draw.update_bounds();
    // Rich Edit accepts integer local coordinates. Round out so antialiased edge pixels are included.
    RECT update{LONG(std::floor(std::clamp(left, 0.f, float(r.right)))),
                LONG(std::floor(std::clamp(top, 0.f, float(r.bottom)))),
                LONG(std::ceil(std::clamp(left + (damage.right - damage.left), 0.f, float(r.right)))),
                LONG(std::ceil(std::clamp(top + (damage.bottom - damage.top), 0.f, float(r.bottom))))};
    if (IsRectEmpty(&update)) { return; }
    // Keep atlas offsets in pixels. At fractional scales, rounding a DIP translation can
    // otherwise shift a glyph between a partial repaint and a full one.
    const bool scaled = dpiX != 96 || dpiY != 96;
    const auto restore = wil::scope_exit([&, original = transform] {
        if (scaled) { dc->SetDpi(dpiX, dpiY); }
        dc->SetTransform(original);
    });
    if (scaled) {
        dc->SetDpi(96, 96);
        transform = transform * D2D1::Matrix3x2F::Scale(dpiX / 96, dpiY / 96);
        // The DIP round trip can leave an integer just below a pixel boundary.
        // Drop the conversion noise while preserving subpixel positioning.
        transform._31 = std::round(transform._31 * 256) / 256;
        transform._32 = std::round(transform._32 * 256) / 256;
        dc->SetTransform(transform);
    }
    THROW_IF_FAILED(host_->engine->TxDrawD2D(dc, &box, &update, host_->inPlace ? TXTVIEW_ACTIVE : TXTVIEW_INACTIVE));
    if (options_.placeholder.empty()) { return; }
    // Rich Edit includes preedit in the document length. Avoid querying TSF on each blink.
    if (host_->length()) { return; }
    const auto b = bounds();
    const float pad = options_.padding;
    if (b.width <= 2 * pad || b.height <= 2 * pad) { return; }
    if (!host_->placeholder) {
        auto label = std::make_unique<TextLayout>(draw.text_factory().get(), options_.placeholder,
            options_.fontSize, DWRITE_FONT_WEIGHT_NORMAL, options_.fontFamily);
        if (!options_.multiline) {
            THROW_IF_FAILED(label->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        }
        host_->placeholder = std::move(label);
    }
    host_->placeholder->resize(b.width - 2 * pad, b.height - 2 * pad);
    dc->SetTransform(transform);
    auto* ink = draw.solid_brush(color(options_.placeholderColor));
    dc->PushAxisAlignedClip({pad, pad, b.width - pad, b.height - pad}, D2D1_ANTIALIAS_MODE_ALIASED);
    dc->DrawTextLayout({pad, pad}, host_->placeholder->layout().get(), ink);
    dc->PopAxisAlignedClip();
}
layout::Rect TextBox::caret_bounds() const noexcept {
    const auto r = host_->caret;
    return {float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top)};
}
void TextBox::draw_caret(ScopedSurfaceDraw& draw) {
    if (!caret_visible()) { return; }
    const auto r = caret_bounds();
    draw.context()->FillRectangle({r.x, r.y, r.x + r.width, r.y + r.height},
                                  draw.solid_brush(color(options_.foreground)));
}
bool TextBox::caret_visible() const noexcept {
    return host_->caretOn && focused();
}
bool TextBox::pointer_pressed() const noexcept { return host_->captured; }
bool TextBox::accepts_ime() const noexcept { return !options_.readOnly && !options_.passwordChar; }
void TextBox::on_focus_changed(bool value) {
    host_->focus(value && host_window() && host_window()->focused());
}
void TextBox::on_detaching() noexcept {
    host_->deactivate();
}
namespace {
// Whether a key press goes on to type, as a character message of its own.
bool types(const KeyEvent& e) {
    if (e.key == VK_PROCESSKEY || e.key == VK_PACKET || e.key == VK_RETURN) { return !e.alt && !e.control; }
    if (e.alt != e.control) { return false; }   // Both together are AltGr.
    BYTE keys[256]{};
    for (const auto& [key, held] : {std::pair{VK_SHIFT, e.shift}, {VK_CONTROL, e.control}, {VK_MENU, e.alt}}) {
        keys[key] = held ? 0x80 : 0;
    }
    wchar_t text[8]{};
    constexpr UINT keepDeadKey = 1 << 2;
    const auto layout = GetKeyboardLayout(0);
    const auto length = ToUnicodeEx(e.key, MapVirtualKeyExW(e.key, MAPVK_VK_TO_VSC, layout), keys, text, 8, keepDeadKey, layout);
    return length < 0 || (length > 0 && text[0] >= L' ');
}
// Whether a key press is one to edit with, also where it changes nothing, as Left at the start of the
// text and Ctrl+Z with nothing to undo. Rich Edit leaves those, and gets Ctrl with a letter as a
// character. A single line leaves Up, Down and the pages to what is around it.
bool edits(const KeyEvent& e, const TextBox::Options& options) {
    if (e.alt) { return false; }
    switch (e.key) {
    case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: case VK_INSERT: return true;
    case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: return options.multiline;
    case VK_BACK: case VK_DELETE: return !options.readOnly;
    case 'A': case 'C': return e.control && !e.shift;
    case 'V': case 'X': case 'Y': case 'Z': return e.control && !e.shift && !options.readOnly;
    default: return false;
    }
}
}
bool TextBox::on_key(const KeyEvent& e) {
    // The Menu key stays with Windows so DefWindowProc can synthesize WM_CONTEXTMENU.
    if (e.key == VK_APPS) { return false; }
    // An input method can leave a key that it uses itself. Alt, F10 and the keys for media, volume and
    // the browser stay with Windows.
    const bool system = e.alt || e.key == VK_F10 || (e.key >= VK_BROWSER_BACK && e.key <= VK_LAUNCH_APP2);
    const auto composes = [&] { return e.down && !system && composing(); };
    if (e.key == VK_TAB) { return e.control && composes(); }
    if (e.key == VK_RETURN && !options_.multiline) { return composes(); }
    const bool own = e.down && (edits(e, options_) || (!options_.readOnly && types(e)) || composes());
    if (e.alt) { return own; }
    if (e.down && e.key >= VK_LEFT && e.key <= VK_DOWN && !e.shift && !e.control &&
        options_.multiline && !options_.richText && !options_.passwordChar && !painter_ &&
        host_->active && !host_->movingCaret && !composing()) {
        // The host already invalidates both caret rectangles. Only a selection or scrolling
        // needs more damage for an ordinary arrow key in a plain editor.
        const auto range = selection();
        if (range.start == range.end) {
            const auto before = host_->scroll_position();
            host_->movingCaret = true;
            const auto reset = wil::scope_exit([&] { host_->movingCaret = false; });
            host_->input(WM_KEYDOWN, e.key, e.keyData);
            const auto after = host_->scroll_position();
            const auto moved = selection();
            if (moved.start != moved.end || before.x != after.x || before.y != after.y) { invalidate(); }
            return true;
        }
    }
    return host_->input(e.down ? WM_KEYDOWN : WM_KEYUP, e.key, e.keyData).has_value() || own;
}
bool TextBox::on_pointer(const PointerEvent& e) {
    host_->sync();
    const auto pt = MAKELPARAM(std::lround(e.position.x), std::lround(e.position.y));
    WPARAM keys = e.modifiers;
    if (e.kind == PointerEvent::Kind::wheel) {
        POINT p{std::lround(e.position.x), std::lround(e.position.y)};
        if (!host_->TxClientToScreen(&p)) { return false; }
        const auto before = host_->scroll_position();
        host_->input(e.wheelAxis == layout::Axis::vertical ? WM_MOUSEWHEEL : WM_MOUSEHWHEEL,
                     MAKEWPARAM(keys, std::lround(e.wheelDelta * WHEEL_DELTA *
                                                  (e.wheelAxis == layout::Axis::vertical ? 1 : -1))),
                     MAKELPARAM(p.x, p.y));
        const auto after = host_->scroll_position();
        return before.x != after.x || before.y != after.y;
    }
    if (e.kind == PointerEvent::Kind::move) {
        return host_->input(WM_MOUSEMOVE, keys, pt).has_value();
    }
    if (e.button == PointerEvent::Button::right) {
        if (e.kind != PointerEvent::Kind::down || host_->captured) { return false; }
        auto* originalTree = tree_;
        if (focusable() && focusOnPress_ && originalTree && (!host_window() || host_window()->takes_focus())) {
            if (!focused()) { (void)originalTree->focus_impl(this, false); }
            if (!interactive() || tree_ != originalTree || tree_->windowReleased_ || pointer_superseded()) { return true; }
            if (auto* w = host_window(); w && w->hwnd() && !w->focused() && focused()) { w->focus(); }
            if (!interactive() || tree_ != originalTree || tree_->windowReleased_ || pointer_superseded()) { return true; }
        }
        host_->sync();
        if (!host_->inPlace) { return true; }
        POINTL p{std::lround(e.position.x), std::lround(e.position.y)};
        const auto pos = static_cast<LONG>(host_->send(EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&p)));
        const auto sel = selection();
        bool insideSelection = false;
        if (sel.start < sel.end) {
            if (!options_.passwordChar && host_window()) {
                for (const auto& r : host_->range_rectangles(sel.start, sel.end)) {
                    if (r.contains(e.position.x, e.position.y)) { insideSelection = true; break; }
                }
            } else {
                insideSelection = pos >= sel.start && pos < sel.end;
            }
        }
        if (!insideSelection) { select(pos, pos); }
        return true;
    }
    if (e.button != PointerEvent::Button::left) { return false; }
    if (e.kind == PointerEvent::Kind::down) { keys |= MK_LBUTTON; }
    host_->input(e.kind == PointerEvent::Kind::up ? WM_LBUTTONUP
                 : e.doubleClick                  ? WM_LBUTTONDBLCLK
                                                  : WM_LBUTTONDOWN,
                 keys, pt);
    return true;
}

void TextBox::on_capture_lost() noexcept {
    if (!host_->captured) { return; }
    host_->captured = false;
    LRESULT result{};
    LOG_IF_FAILED(host_->engine->TxSendMessage(WM_CAPTURECHANGED, 0, reinterpret_cast<LPARAM>(GetCapture()), &result));
}

std::optional<LRESULT> TextBox::window_message(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_CHAR:
        if (w == L'\t' || w == VK_ESCAPE || (w == L'\r' && !options_.multiline)) { return 0; }
        return host_->input(msg, w, l);
    case WM_UNICHAR:
        if (w == UNICODE_NOCHAR) { return TRUE; }
        if (w > 0x10ffff || (w >= 0xd800 && w <= 0xdfff)) { return 0; }
        if (w < 0x10000) { return window_message(WM_CHAR, w, l); }
        host_->input(WM_CHAR, 0xd800 + ((w - 0x10000) >> 10), l);
        return host_->input(WM_CHAR, 0xdc00 + ((w - 0x10000) & 1023), l);
    case WM_COPY:
        copy();
        return 0;
    case WM_CUT:
        cut();
        return 0;
    case WM_PASTE:
        paste();
        return 0;
    case WM_CLEAR:
    case WM_UNDO:
    case WM_IME_STARTCOMPOSITION:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION:
    case WM_IME_SETCONTEXT:
    case WM_IME_REQUEST:
    case WM_IME_NOTIFY:
    case WM_IME_CHAR:
    case WM_IME_KEYDOWN:
    case WM_IME_KEYUP:
    case WM_INPUTLANGCHANGE:
    case WM_CANCELMODE:
        return host_->input(msg, w, l);
    }
    return std::nullopt;
}

}
