#include <composia/ElementWindow.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/TextBox.hpp>
#include <composia/Log.hpp>
#include <composia/Lifetime.hpp>
#include <algorithm>
#include <cmath>
#include <vector>
#include "support/TestSupport.hpp"
#include <UIAutomation.h>
#include <msctf.h>
#include <richedit.h>
#include <tom.h>
#include <thread>

using namespace composia;
using testing::require;

namespace {
void flush(ElementWindow& window) {
    MSG msg{};
    while (PeekMessageW(&msg, window.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) {
        DispatchMessageW(&msg);
    }
    UpdateWindow(window.hwnd());
    window.rethrow_callback_error();
}

CHARFORMAT2W char_format(TextBox& box) {
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    box.send(EM_GETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    return format;
}
bool bold(TextBox& box) { return (char_format(box).dwEffects & CFE_BOLD) != 0; }

int rich(const testing::Options& options) {
    require(testing::throws<std::invalid_argument>([] { TextBox box{{.name = L"Password", .passwordChar = L'*', .richText = true}}; }),
        "A password field took rich text");
    TextBox plain{{.name = L"Plain"}, L"words"};
    require(testing::throws<std::logic_error>([&] { (void)plain.rtf(); }) && testing::throws<std::logic_error>([&] { plain.set_rtf("{\\rtf1 x}"); }) &&
        plain.text() == L"words", "A plain text box pretended to be a rich one");

    Application app{options.warp};
    {
        TextBox::Options look{.name = L"Document", .multiline = true, .fontFamily = L"Segoe UI", .fontSize = 20, .padding = 8,
            .foreground = RGB(0, 0, 0), .background = RGB(255, 255, 255), .richText = true};
        auto box = std::make_shared<TextBox>(look);
        ElementWindow window{app, L"Rich text", 420, 300, box};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        require(!box->modified() && !box->can_undo() && box->rtf().starts_with("{\\rtf1"), "A new document is not empty rich text");

        // Fonts, a list, a table and a picture come in and go out.
        const std::string source = R"({\rtf1\ansi{\fonttbl{\f0 Segoe UI;}{\f1 Georgia;}}{\colortbl;\red200\green0\blue0;}\pard\qc\f1\fs40\b Title\b0\par
\pard\qj\f0\fs22 plain \cf1 red\cf0  H\sub 2\nosupersub O\par{\pntext\'B7\tab}{\*\pn\pnlvlblt{\pntxtb\'B7}}\fi-300\li600 item\par\pard
\trowd\cellx2000\cellx4000\pard\intbl one\cell two\cell\row\pard
{\pict\pngblip\picwgoal300\pichgoal300 89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4890000000d49444154789c6360f8cfc0f01f00050001ff8900993d1d0000000049454e44ae426082}\par})";
        box->set_rtf(source);
        require(!box->modified() && !box->can_undo() && box->selection().end == 0 && box->text().starts_with(L"Title\r"), "A document came in changed, or with an undo step");
        const auto written = box->rtf();
        for (const auto* part : {"Georgia", "\\qc", "\\qj", "\\sub", "\\red200", "\\trowd", "\\pict"}) {
            require(written.find(part) != std::string::npos, "A document lost some of its format");
        }
        box->set_rtf(written);
        require(box->rtf() == written, "A document changes each time it is saved");

        // A new style is for the box. The document keeps its fonts and its history.
        box->select(0, 5);
        const auto title = char_format(*box);
        look.fontSize = 14;
        look.fontFamily = L"Consolas";
        look.fontWeight = FW_BOLD;
        box->set_style(look);
        const auto same = char_format(*box);
        require(std::wstring_view{same.szFaceName} == L"Georgia" && same.yHeight == title.yHeight && bold(*box) && box->rtf() == written &&
            !box->modified() && !box->can_undo(), "A new style changed the document");
        box->set_text(L"fresh");
        box->select(0, 5);
        require(std::wstring_view{char_format(*box).szFaceName} == L"Consolas" && bold(*box), "A new document does not start with the style");

        // Formatting is an edit like any other.
        look.fontWeight = FW_NORMAL;
        box->set_style(look);
        box->set_text(L"some words");
        const auto settle = [&] {
            app.post([] { PostQuitMessage(0); });
            app.run();
        };
        settle();
        int changes{};
        auto watch = box->on_text_changed([&] { ++changes; });
        box->select(0, 4);
        CHARFORMAT2W heavier{};
        heavier.cbSize = sizeof(heavier);
        heavier.dwMask = heavier.dwEffects = CFM_BOLD;
        box->send(EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&heavier));
        settle();
        require(bold(*box) && box->modified() && box->can_undo() && changes == 1, "Formatting did not count as a change");
        PARAFORMAT2 middle{};
        middle.cbSize = sizeof(middle);
        middle.dwMask = PFM_ALIGNMENT;
        middle.wAlignment = PFA_CENTER;
        box->send(EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&middle));
        settle();
        require(changes == 2 && box->undo(), "A paragraph's format did not count as a change");
        {
            wil::com_ptr<ITextDocument> model;
            wil::com_ptr<ITextRange> range;
            wil::com_ptr<ITextFont> font;
            THROW_IF_FAILED(box->text_services()->QueryInterface(__uuidof(ITextDocument), model.put_void()));
            THROW_IF_FAILED(model->Range(5, 10, range.put()));
            THROW_IF_FAILED(range->GetFont(font.put()));
            settle();
            changes = 0;
            THROW_IF_FAILED(font->SetItalic(tomTrue));
            settle();
            require(changes == 1 && box->rtf().find("\\i ") != std::string::npos && box->undo(), "Formatting through the object model did not count as a change");
        }
        box->select(6, 6);
        require(!bold(*box), "Formatting reached past the selection");
        require(box->undo() && (box->select(0, 4), !bold(*box)) && box->redo() && (box->select(0, 4), bold(*box)), "Formatting cannot be undone");
        box->replace_selection(L"Other");
        const auto after = box->selection();
        require(box->text() == L"Other words" && after.start == 5 && after.end == 5 && bold(*box) && (box->select(6, 11), !bold(*box)),
            "Replacing bold words lost their format or the caret");
        require(box->undo() && box->text() == L"some words" && (box->select(0, 4), bold(*box)), "Replacing took more than one undo");
        box->select(4, 4);
        box->replace_selection(L"thing");
        require(box->text() == L"something words" && (box->select(0, 9), bold(*box)), "Words at the caret did not take the format there");

        // Text without a color of its own follows the box.
        look.fontSize = 60;
        look.fontFamily = L"Consolas";
        box->set_style(look);
        box->set_text(L"\u2588\u2588\u2588");
        const auto ink = [&](COLORREF foreground, COLORREF background) {
            look.foreground = foreground;
            look.background = background;
            box->set_style(look);
            window.invalidate();
            flush(window);
            return testing::surface_pixel(app, window.composition_target().surface(), LONG(50 * window.scale()), LONG(45 * window.scale()));
        };
        require(testing::matches(ink(RGB(0, 0, 0), RGB(255, 255, 255)), 0x000000) && testing::matches(ink(RGB(240, 240, 240), RGB(20, 20, 20)), 0xF0F0F0),
            "The automatic color did not follow the style");
        require(box->rtf().find("\\red") == std::string::npos, "The color of the box went into the document");

        for (const auto* bad : {"", "words", "{\\rt", "<html>", "{\\rtf1 {\\b breaks off"}) {
            box->set_text(L"before");
            require(testing::throws<std::invalid_argument>([&] { box->set_rtf(bad); }) && box->text().empty() && !box->modified(), "Something else passed for RTF");
        }
        box->set_rtf("{\\rtf1 one\\par two\\par\\par}");
        require(box->text() == L"one\rtwo\r", "The mark that ends every rich document counted as text");

        // An empty document takes a new style for what comes.
        box->set_text({});
        look.fontFamily = L"Georgia";
        look.fontWeight = FW_BOLD;
        box->set_style(look);
        require(!box->modified() && !box->can_undo(), "A style changed an empty document");
        CHARFORMAT2W slanted{};
        slanted.cbSize = sizeof(slanted);
        slanted.dwMask = slanted.dwEffects = CFM_ITALIC;
        box->send(EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&slanted));
        look.foreground = RGB(10, 10, 10);
        box->set_style(look);
        box->replace_selection(L"typed");
        box->select(0, 5);
        const auto typed = char_format(*box);
        require(std::wstring_view{typed.szFaceName} == L"Georgia" && bold(*box), "An empty document kept the former style");
        require(typed.dwEffects & CFE_ITALIC, "New colors took back the format chosen for an empty document");
        // The object of another program is only a picture here.
        box->set_rtf(R"({\rtf1 a{\object\objemb\objw300\objh300{\*\objclass Package}{\*\objdata 010500000200000008000000}{\result {\pict\pngblip\picwgoal300\pichgoal300
89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4890000000d49444154789c6360f8cfc0f01f00050001ff8900993d1d0000000049454e44ae426082}}}b})");
        require(box->text() == L"a\uFFFCb" && box->rtf().find("\\object") == std::string::npos && box->rtf().find("\\pict") != std::string::npos,
            "A document brought in an object");
        box->set_max_length(5);
        box->set_rtf("{\\rtf1 longer than five}");
        require(box->text() == L"longer than five", "The limit for the user cut a document off");
        for (const bool rich : {true, false}) {
            if (rich) { box->set_rtf("{\\rtf1 longer than five}"); } else { box->set_text(L"longer than five"); }
            box->select(0, -1);
            box->replace_selection(L"1234");
            for (const wchar_t c : {L'5', L'6'}) { box->send(WM_CHAR, c, 1); }
            require(box->text() == L"12345", "The limit ended with a document that was longer");
        }
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

int cursor(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Message"}, L"Document text");
        edit->set_preferred_size({110, 60});
        root->add(edit);
        ElementWindow window{app, L"Text cursor", 260, 100, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        const auto hwnd = window.hwnd();
        const auto arrow = LoadCursorW(nullptr, IDC_ARROW);
        const auto ibeam = LoadCursorW(nullptr, IDC_IBEAM);
        const auto query = [&](int hit) {
            SendMessageW(hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd), MAKELPARAM(hit, WM_MOUSEMOVE));
        };
        const auto move = [&](int x, HCURSOR expected) {
            // Place the fixture under the pointer. Never move the user's cursor.
            POINT mouse{};
            if (!GetCursorPos(&mouse)) {
                const auto pos = GetMessagePos();
                mouse = {static_cast<short>(LOWORD(pos)), static_cast<short>(HIWORD(pos))};
            }
            POINT client{};
            RECT frame{};
            THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(hwnd, &client));
            THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &frame));
            const int px = static_cast<int>(x * window.scale()), py = static_cast<int>(20 * window.scale());
            THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd, nullptr, mouse.x - px - (client.x - frame.left),
                mouse.y - py - (client.y - frame.top), 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE));
            query(HTCLIENT);
            require(GetCursor() == expected, "Wrong cursor between WM_SETCURSOR and WM_MOUSEMOVE");
            SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(px, py));
            require(GetCursor() == expected, "Pointer movement changed the resolved cursor");
        };
        SetCursor(arrow);
        for (int x = 20; x < 64; x += 4) { move(x, ibeam); }
        edit->select(0, -1);
        move(50, ibeam);
        move(180, arrow);
        edit->set_read_only(true);
        move(40, ibeam);
        edit->set_enabled(false);
        move(40, arrow);
        edit->set_enabled(true);
        move(40, ibeam);
        query(HTMENU);
        require(GetCursor() == arrow, "The I-beam leaked into the native menu bar");
    }
    app.close();
    return 0;
}

int password(const testing::Options& options) {
    bool disclosed{};
    set_log_handler([&](LogLevel, std::string_view event) { disclosed |= event.contains("secre"); });
    const auto restore = wil::scope_exit([] { set_log_handler(nullptr); });
    Application app{options.warp};
    {
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Password", .passwordChar = L'\x25CF', .maxLength = 5});
        ElementWindow window{app, L"Password", 220, 60, edit};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        window.focus();
        for (const wchar_t c : std::wstring_view{L"secret!"}) { SendMessageW(window.hwnd(), WM_CHAR, c, 1); }
        require(edit->text() == L"secre", "The maximum length did not hold back typing");
        require(edit->options().passwordChar == L'\x25CF', "The password character was lost");
        edit->select(0, -1);
        edit->set_max_length(7);
        SendMessageW(window.hwnd(), WM_CHAR, L't', 1);
        require(edit->text() == L"t", "Typing over the selection with a new limit");
        edit->set_text(L"longer than the limit");
        require(edit->text() == L"longer than the limit", "set_text was limited");
    }
    app.close();
    require(!disclosed, "A diagnostic contained password text");
    return 0;
}

int editing(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Field"}, L"select me");
        edit->set_focusable(false);
        ElementWindow window{app, L"Selection without focus", 200, 100, edit};
        window.elements().update_layout();
        const auto hwnd = window.hwnd();
        const auto outside = MAKELPARAM(-12, -12);
        for (const auto end : {WM_LBUTTONUP, WM_CANCELMODE, WM_CAPTURECHANGED}) {
            SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(12, 12));
            require(!edit->focused() && edit->pointer_pressed() && window.pointer_captured() && GetCapture() == hwnd,
                "An unfocused editor did not capture through its host");
            SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, outside);
            if (end == WM_CAPTURECHANGED) { ReleaseCapture(); }
            else { SendMessageW(hwnd, end, 0, outside); }
            require(GetCapture() != hwnd && !edit->pointer_pressed() && !window.pointer_captured() && !edit->hovered(),
                "The unfocused editor retained capture or hover after dragging outside");
        }
        window.rethrow_callback_error();
    }
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
        auto edit = std::make_shared<TextBox>(TextBox::Options{});
        edit->set_preferred_size({240, 40});
        root->add(edit);
        ElementTree tree{root};
        tree.set_viewport({320, 100});
        tree.update_layout();
        require(edit->bounds().width == 240 && edit->bounds().height == 40, "Preferred editor size was ignored");
        auto style = edit->options();
        style.foreground = RGB(10, 20, 30);
        edit->set_style(style);
        tree.update_layout();
        require(edit->bounds().width == 240 && edit->bounds().height == 40, "A color change resized the editor");
        style.fontSize = 24;
        edit->set_style(style);
        tree.update_layout();
        require(edit->bounds().height == 48, "A new font size did not resize the editor");
    }
    {
        // What the editor types and edits with is its own, though it changes nothing, or comes as a character.
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Keys"});
        ElementTree tree{edit};
        tree.set_viewport({200, 40});
        require(tree.focus(edit.get()), "The editor did not take the focus");
        const auto uses = [&](unsigned key, bool shift = false, bool control = false, bool alt = false) {
            return tree.key({key, true, shift, control, alt});
        };
        require(uses('M') && uses('M', true) && uses(VK_SPACE) && uses(VK_NUMPAD5) && uses(VK_BACK) && uses(VK_PROCESSKEY),
            "The editor left a key that it types with");
        require(!uses(VK_F5) && !uses(VK_ESCAPE) && !uses(VK_RETURN) && !uses('M', false, true) && !uses('M', false, false, true) &&
            !uses(VK_F5, false, true, true), "The editor took a key that types nothing");
        const auto each = [&](std::initializer_list<unsigned> keys, bool shift, bool control) {
            return static_cast<std::size_t>(std::ranges::count_if(keys, [&](unsigned key) { return uses(key, shift, control); }));
        };
        require(each({VK_LEFT, VK_RIGHT, VK_HOME, VK_END, VK_DELETE, VK_INSERT}, false, false) == 6 && uses(VK_LEFT, true, true) &&
            each({'A', 'C', 'V', 'X', 'Y', 'Z', VK_BACK}, false, true) == 7, "The editor left a key that it edits with");
        require(!each({'O', 'S'}, false, true) && !each({'C', 'Z'}, true, true) && !each({VK_UP, VK_DOWN, VK_PRIOR, VK_NEXT}, false, false) &&
            !uses(VK_LEFT, false, false, true), "The editor took a key that it does not edit with");
        // AltGr is Ctrl with Alt, where the keyboard has it.
        if (const auto euro = VkKeyScanW(L'\u20ac'); euro != -1 && HIBYTE(euro) == 6) {
            require(uses(LOBYTE(euro), false, true, true), "The editor left a character of AltGr");
        }
        edit->set_read_only(true);
        require(!uses('M') && !uses(VK_SPACE) && !each({'V', 'X', 'Z'}, false, true) && each({'A', 'C'}, false, true) == 2,
            "A read-only editor took keys to type, or left those to select and copy");
        auto lines = std::make_shared<TextBox>(TextBox::Options{.name = L"Lines", .multiline = true});
        ElementTree page{lines};
        page.set_viewport({200, 80});
        require(page.focus(lines.get()) && page.key({VK_UP, true}) && page.key({VK_NEXT, true}) && page.key({VK_RETURN, true}),
            "An editor with several lines left the keys that move between them");
    }
    {
        const std::wstring sample = L"مرحبا e\u0301 日本語 \U0001F642";
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Message", .multiline = true}, sample);
        require(edit->text() == sample, "Unicode document did not round trip");
        ElementWindow window{app, L"Compose", 220, 110, edit};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        window.focus();
        require(edit->focused(), "Editor did not take focus");
        std::vector<bool> focusHeard;
        auto focusWatch = edit->on_focus([&](bool value) { focusHeard.push_back(value); });
        (void)window.elements().focus(nullptr);
        (void)window.elements().focus(edit.get());
        require(focusHeard == std::vector<bool>{false, true}, "The editor's focus changes were not raised once each");
        unsigned changes{};
        auto changed = edit->on_text_changed([&] { ++changes; });
        edit->select(0, -1);
        require(edit->selection().end == static_cast<long>(sample.size()), "Wrong UTF-16 selection range");
        edit->replace_selection(L"Word");
        require(edit->text() == L"Word" && edit->undo() && edit->text() == sample, "Undo lost Unicode text");
        require(edit->redo() && edit->text() == L"Word", "Redo failed");
        require(edit->can_undo() && !edit->can_redo(), "can_undo or can_redo after an edit");
        require(edit->send(EM_GETLINECOUNT) == 1, "A message straight to the text services");
        require(edit->text_services() != nullptr, "No text services");
        SendMessageW(window.hwnd(), WM_UNICHAR, 0x1F600, 1);
        require(edit->text() == L"Word\U0001F600", "Supplementary keyboard input failed");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_BACK, 1);
        SendMessageW(window.hwnd(), WM_CHAR, VK_BACK, 1);
        SendMessageW(window.hwnd(), WM_KEYUP, VK_BACK, 0xc0000001);
        require(edit->text() == L"Word", "Backspace split a surrogate pair");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 1);
        SendMessageW(window.hwnd(), WM_CHAR, L'\r', 1);
        SendMessageW(window.hwnd(), WM_KEYUP, VK_RETURN, 0xc0000001);
        SendMessageW(window.hwnd(), WM_CHAR, L'中', 1);
        require(edit->text().ends_with(L"\r中"), "Multiline typing failed");
        SendMessageW(window.hwnd(), WM_IME_CHAR, L'漢', 1);
        window.rethrow_callback_error();
        require(edit->text().ends_with(L"中漢"), "Committed IME character did not reach the document");
        edit->set_read_only(true);
        SendMessageW(window.hwnd(), WM_CHAR, L'x', 1);
        edit->replace_selection(L"no");
        require(edit->text().ends_with(L"中漢") && !edit->undo(), "Read-only input changed document");
        edit->set_read_only(false);
        edit->set_text(L"replacement");
        require(!edit->undo() && !edit->can_undo(), "Replacing the document retained undo history");
        // A new style: the font, colors and padding change, and the element sizes for the font.
        auto style = edit->options();
        style.fontSize = 24;
        style.padding = 10;
        style.foreground = RGB(200, 0, 0);
        edit->set_style(style);
        CHARFORMAT2W format{};
        format.cbSize = sizeof(format);
        edit->send(EM_GETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&format));
        require(edit->options().fontSize == 24 && edit->options().multiline && format.yHeight == 24 * 15 && format.crTextColor == RGB(200, 0, 0),
            "set_style did not reach Rich Edit or did not keep the rest");
        bool threw = false;
        try { style.fontSize = 0; edit->set_style(style); } catch (const std::invalid_argument&) { threw = true; }
        require(threw && edit->options().fontSize == 24, "An invalid style was taken");
        flush(window);
        edit->set_text(L"alpha beta");
        const auto mouse = MAKELPARAM(int(15 * window.scale()), int(12 * window.scale()));
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, mouse);
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, mouse);
        SendMessageW(window.hwnd(), WM_LBUTTONDBLCLK, MK_LBUTTON, mouse);
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, mouse);
        const auto word = edit->selection();
        require(word.start == 0 && word.end >= 5 && word.end <= 6, "Double-click did not select the clicked word");

        // VK_APPS (Menu key) is left unhandled by TextBox so DefWindowProc can synthesize WM_CONTEXTMENU,
        // and right-click focuses the TextBox and moves the caret only when outside an existing selection.
        {
            struct ContextWrap final : Element {
                int count{};
                bool lastKeyboard{};
                bool on_context_menu(const ContextMenuEvent& e) override {
                    ++count;
                    lastKeyboard = e.keyboard;
                    return true;
                }
            };
            auto wrap = std::make_shared<ContextWrap>();
            auto rcEdit = std::make_shared<TextBox>(TextBox::Options{.name = L"ContextEdit", .fontSize = 14}, L"Hello world here");
            rcEdit->set_preferred_size({220, 32});
            wrap->add(rcEdit);
            auto rcPass = std::make_shared<TextBox>(TextBox::Options{.name = L"ContextPass", .fontSize = 14, .passwordChar = L'\x25CF'}, L"secretpass");
            rcPass->set_preferred_size({220, 32});
            auto rcScroll = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, 80});
            auto rcScrollContent = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            auto rcSpacer = std::make_shared<Element>();
            rcSpacer->set_preferred_size({220, 60});
            auto edgeEdit = std::make_shared<TextBox>(TextBox::Options{.name = L"EdgeEdit", .fontSize = 14}, L"partly visible");
            edgeEdit->set_preferred_size({220, 40});
            rcScrollContent->add(rcSpacer);
            rcScrollContent->add(edgeEdit);
            rcScroll->add(rcScrollContent);
            auto rcRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            rcRoot->add(wrap);
            rcRoot->add(rcPass);
            rcRoot->add(rcScroll);
            struct ContextWindow final : ElementWindow {
                using ElementWindow::ElementWindow;
                std::optional<LRESULT> probe(UINT message, WPARAM wparam, LPARAM lparam) {
                    return on_message(message, wparam, lparam);
                }
            };
            ContextWindow rcWin{app, L"Context", 260, 200, rcRoot};
            rcWin.show(SW_SHOWNORMAL);
            flush(rcWin);
            require(rcWin.focus_element(*rcEdit), "Focus ContextEdit");
            require(!rcWin.elements().key({VK_APPS, true}) && !rcWin.elements().key({VK_APPS, false}),
                "TextBox swallowed VK_APPS instead of leaving it for DefWindowProc");
            require(!rcWin.probe(WM_KEYDOWN, VK_APPS, 0).has_value() && !rcWin.probe(WM_KEYUP, VK_APPS, 0).has_value(),
                "ElementWindow::on_message consumed VK_APPS instead of passing it to DefWindowProc");

            const auto pt = [&](const Element& el, float x, float y) {
                const auto b = el.viewport_bounds();
                return MAKELPARAM(std::lround((b.x + x) * rcWin.scale()), std::lround((b.y + y) * rcWin.scale()));
            };
            // Measure where left-click lands near the end of the text, then test right-click from unfocused state.
            const auto farPt = pt(*rcEdit, 110, 14);
            const auto nearPt = pt(*rcEdit, 18, 14);
            SendMessageW(rcWin.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, farPt);
            SendMessageW(rcWin.hwnd(), WM_LBUTTONUP, 0, farPt);
            const auto expectedFar = rcEdit->selection().start;
            require(expectedFar > 5, "Left-click did not land past the first word");
            rcEdit->select(0, 0);
            rcWin.elements().focus(nullptr);
            wrap->count = 0;
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, farPt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, farPt);
            require(rcEdit->focused() && rcEdit->selection().start == expectedFar &&
                    rcEdit->selection().end == expectedFar && wrap->count == 1 && !wrap->lastKeyboard,
                "Right-click did not focus TextBox, move caret, or synthesize WM_CONTEXTMENU");
            // Right-clicking inside an existing selection preserves it; right-clicking outside moves the caret.
            rcEdit->select(0, 5);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, nearPt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, nearPt);
            require(rcEdit->selection().start == 0 && rcEdit->selection().end == 5,
                "Right-click inside existing selection collapsed it");
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, farPt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, farPt);
            require(rcEdit->selection().start == expectedFar && rcEdit->selection().end == expectedFar,
                "Right-click outside existing selection did not move caret");
            // Password TextBox right-click also preserves selection inside and moves outside.
            require(rcWin.focus_element(*rcPass), "Focus password TextBox");
            rcPass->select(0, 5);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, pt(*rcPass, 14, 14));
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, pt(*rcPass, 14, 14));
            require(rcPass->selection().start == 0 && rcPass->selection().end == 5,
                "Right-click inside password selection collapsed it");
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, pt(*rcPass, 140, 14));
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, pt(*rcPass, 140, 14));
            require(rcPass->selection().start == rcPass->selection().end && rcPass->selection().start >= 5,
                "Right-click outside password selection did not move caret");
            // Right-clicking a partly visible TextBox at the viewport edge must not scroll its container
            // (a scrolling focus() would shift offset from 0 to 20 to reveal the clipped bottom half).
            rcScroll->set_scroll_offset(0);
            flush(rcWin);
            rcWin.elements().focus(nullptr);
            const auto edgePt = pt(*rcScroll, 24, 70);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, edgePt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, edgePt);
            require(edgeEdit->focused() && rcScroll->scroll_offset() == 0,
                "Right-click focusing a partly visible TextBox scrolled its parent container");

            // A nested right-click dispatched during focus transfer supersedes the outer click's caret move.
            require(rcWin.focus_element(*rcEdit), "Refocus ContextEdit");
            rcEdit->select(0, 0);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, nearPt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, nearPt);
            const auto expectedNear = rcEdit->selection().start;
            require(expectedNear > 0 && expectedNear < expectedFar && rcEdit->selection().end == expectedNear,
                "Near right-click did not land inside the text before farPt");
            struct FocusHook final : Element {
                std::function<void()> onBlur;
                void on_focus_changed(bool gained) override {
                    if (!gained && onBlur) { onBlur(); }
                }
            };
            auto hookEl = std::make_shared<FocusHook>();
            hookEl->set_preferred_size({20, 10});
            hookEl->set_focusable(true);
            rcRoot->add(hookEl);
            flush(rcWin);
            rcEdit->select(0, 0);
            require(rcWin.elements().focus(hookEl.get()), "Focus blur hook element");
            bool nestedSent{};
            hookEl->onBlur = [&] {
                if (!nestedSent) {
                    nestedSent = true;
                    SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, nearPt);
                }
            };
            SendMessageW(rcWin.hwnd(), WM_RBUTTONDOWN, MK_RBUTTON, farPt);
            SendMessageW(rcWin.hwnd(), WM_RBUTTONUP, 0, farPt);
            require(nestedSent && rcEdit->selection().start == expectedNear && rcEdit->selection().end == expectedNear,
                "Outer right-click overwrote caret placed by a nested right-click");
        }

        require(GetWindow(window.hwnd(), GW_CHILD) == nullptr, "Editor created a child HWND");
        window.rethrow_callback_error();
        require(app.post([&] { PostMessageW(window.hwnd(), WM_CLOSE, 0, 0); }), "Queue close");
        app.run();
        require(changes == 1, "Text change notifications did not coalesce");
    }
    app.close();
    return 0;
}

void clipboard_shortcuts(Application& app) {
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto plain = std::make_shared<TextBox>(TextBox::Options{.name = L"From"});
    auto password = std::make_shared<TextBox>(TextBox::Options{.name = L"Password", .passwordChar = L'\x25CF'}, L"secret");
    root->add(plain);
    root->add(password);
    ElementWindow window{app, L"Clipboard", 220, 120, root};
    BYTE original[256]{};
    THROW_IF_WIN32_BOOL_FALSE(GetKeyboardState(original));
    const auto restore = wil::scope_exit([&] { SetKeyboardState(original); });
    const auto shortcut = [&](TextBox& edit, int key) {
        require(window.elements().focus(&edit), "Clipboard shortcut target did not take focus");
        edit.select(0, -1);
        BYTE keys[256]{};
        keys[key == VK_DELETE ? VK_SHIFT : VK_CONTROL] = 0x80;
        THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys));
        SendMessageW(window.hwnd(), WM_KEYDOWN, key, 1);
        if (key == 'C' || key == 'X') { SendMessageW(window.hwnd(), WM_CHAR, key & 31, 1); }
        SendMessageW(window.hwnd(), WM_KEYUP, key, 0xc0000001);
        window.rethrow_callback_error();
    };
    for (int key : {int('C'), int('X'), VK_INSERT, VK_DELETE}) {
        // Each plain shortcut writes a distinct sentinel before trying the same keys on a password.
        const auto sentinel = L"Clipboard " + std::to_wstring(key);
        plain->set_text(sentinel);
        shortcut(*plain, key);
        require(plain->text().empty() == (key == 'X' || key == VK_DELETE), "Plain cut shortcut failed");
        shortcut(*password, key);
        require(password->text() == L"secret", "A shortcut cut password text");
        plain->set_text(L"");
        plain->paste();
        require(plain->text() == sentinel, "A shortcut failed to preserve the plain clipboard text");
    }
}

int clipboard(const testing::Options& options) {
    // Clipboards belong to window stations. Use a new station even on a private desktop.
    auto originalStation = GetProcessWindowStation();
    auto originalDesktop = GetThreadDesktop(GetCurrentThreadId());
    auto station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    THROW_LAST_ERROR_IF_NULL(station);
    const auto closeStation = wil::scope_exit([&] { CloseWindowStation(station); });
    THROW_IF_WIN32_BOOL_FALSE(SetProcessWindowStation(station));
    const auto restoreStation = wil::scope_exit([&] { SetProcessWindowStation(originalStation); });
    auto desk = CreateDesktopW(L"Clipboard", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    THROW_LAST_ERROR_IF_NULL(desk);
    const auto closeDesktop = wil::scope_exit([&] { CloseDesktop(desk); });
    THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desk));
    const auto restoreDesktop = wil::scope_exit([&] { SetThreadDesktop(originalDesktop); });
    Application app{options.warp};
    clipboard_shortcuts(app);
    app.close();
    TextBox source{{.name = L"From"}, L"日本語 \U0001f642"};
    TextBox destination{{.name = L"To"}};
    source.select(0, -1);
    source.copy();
    TextBox password{{.name = L"Password", .passwordChar = L'\x25CF'}, L"secret"};
    password.select(0, -1);
    password.copy();
    password.cut();
    require(password.text() == L"secret", "Cut removed password text");
    destination.paste();
    require(source.text() == destination.text(), "Password copy or cut replaced the Unicode clipboard");
    source.cut();
    require(source.text().empty() && source.undo(), "Cut did not participate in undo");
    destination.set_read_only(true);
    destination.select(0, -1);
    destination.cut();
    require(destination.text() == source.text(), "Read-only clipboard operation changed text");
    {
        TextBox transient{{.name = L"Temporary"}, L"Copied before closing"};
        transient.select(0, -1);
        transient.copy();
    }
    destination.set_read_only(false);
    destination.paste();
    require(destination.text() == L"Copied before closing", "Destroying the source discarded the clipboard");
    // Rich text brings its format along. A plain field takes the words.
    TextBox styled{{.name = L"Styled", .multiline = true, .richText = true}};
    TextBox other{{.name = L"Other", .multiline = true, .richText = true}};
    styled.set_rtf(R"({\rtf1\ansi{\fonttbl{\f0 Georgia;}}\f0\b heavy\b0  words})");
    styled.select(0, 5);
    styled.copy();
    other.paste();
    other.select(0, 5);
    require(other.text() == L"heavy" && bold(other), "Pasting lost the format");
    destination.set_text({});
    destination.paste();
    require(destination.text() == L"heavy", "A plain field did not take the words");
    return 0;
}

// Exercise the focused Rich Edit text store through TSF, without changing the user's IME profile.
struct CompositionSession
    : winrt::implements<CompositionSession, ITfEditSession, ITfCompositionSink, winrt::non_agile> {
    explicit CompositionSession(ITfContext* owner) : context(owner) {}
    wil::com_ptr<ITfContext> context;
    wil::com_ptr<ITfComposition> composition;
    HRESULT STDMETHODCALLTYPE OnCompositionTerminated(TfEditCookie, ITfComposition*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie cookie) noexcept override {
        try {
            wil::com_ptr<ITfRange> range;
            if (!composition) {
                TF_SELECTION selected{};
                ULONG count{};
                THROW_IF_FAILED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selected, &count));
                range.attach(selected.range);
                THROW_IF_FAILED(context.query<ITfContextComposition>()->StartComposition(cookie, range.get(), this,
                                                                                         composition.put()));
                RETURN_HR_IF_NULL(E_FAIL, composition);
                return range->SetText(cookie, 0, L"にほん", 3);
            }
            RETURN_IF_FAILED(composition->GetRange(range.put()));
            RETURN_IF_FAILED(range->SetText(cookie, 0, L"日本", 2));
            return composition->EndComposition(cookie);
        }
        CATCH_RETURN();
    }
};

std::wstring range_text(ITextRangeProvider& range, int limit = -1) {
    wil::unique_bstr text;
    THROW_IF_FAILED(range.GetText(limit, text.put()));
    return {text.get(), SysStringLen(text.get())};
}

// Hears the values that the fields of a window report, until the awaited one.
struct ValueListener : winrt::implements<ValueListener, IUIAutomationPropertyChangedEventHandler> {
    std::wstring awaited;
    std::vector<std::wstring> before;
    wil::unique_event heard;
    explicit ValueListener(std::wstring value) : awaited(std::move(value)) { heard.create(); }
    HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement*, PROPERTYID id, VARIANT value) noexcept override try {
        if (id != UIA_ValueValuePropertyId || value.vt != VT_BSTR || heard.is_signaled()) { return S_OK; }
        const std::wstring text{value.bstrVal, SysStringLen(value.bstrVal)};
        if (text == awaited) { heard.SetEvent(); }
        else { before.push_back(text); }
        return S_OK;
    } CATCH_RETURN()
};

int composition_input(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto first = std::make_shared<TextBox>(TextBox::Options{.name = L"Subject"}, L"Draft");
        auto box = std::make_shared<TextBox>(TextBox::Options{.name = L"Composition"});
        require(!(box->send(EM_GETEDITSTYLE) & SES_USECTF), "An unattached editor started text services");
        // Register before the automation peer, so its outer blur callback runs after refocus.
        bool restore{};
        auto refocus = box->on_focus([&](bool active) {
            if (!active && std::exchange(restore, false)) { box->request_focus(); }
        });
        root->add(first);
        root->add(box);
        ElementWindow window{app, L"Composition input", 200, 110, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        window.focus();
        require(window.elements().focus(box.get()) && window.elements().focus(first.get()) &&
            window.elements().focus(box.get()), "Could not return to the composition field");
        require(box->send(EM_GETEDITSTYLE) & SES_USECTF, "The focused editor did not enable TSF");
        wil::com_ptr<ITfThreadMgr> manager;
        THROW_IF_FAILED(
            CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(manager.put())));
        TfClientId id{};
        THROW_IF_FAILED(manager->Activate(&id));
        const auto deactivate = wil::scope_exit([&] { manager->Deactivate(); });
        wil::com_ptr<ITfDocumentMgr> document;
        THROW_IF_FAILED(manager->GetFocus(document.put()));
        require(!!document, "Editor did not register a focused TSF document");
        wil::com_ptr<ITfContext> context;
        THROW_IF_FAILED(document->GetTop(context.put()));
        require(!!context, "Focused editor has no TSF context");
        SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        auto peer = automation_peer(*box).query<ITextEditProvider>();
        auto session = winrt::make_self<CompositionSession>(context.get());
        const auto edit = [&] {
            HRESULT result{};
            THROW_IF_FAILED(context->RequestEditSession(id, session.get(), TF_ES_SYNC | TF_ES_READWRITE, &result));
            THROW_IF_FAILED(result);
        };
        // Start the composition without an intervening UIA query, which could reattach a lost TSF listener.
        const auto hwnd = window.hwnd();
        const auto thread = GetCurrentThreadId();
        std::exception_ptr inputError, clientError;
        Lifetime pending;
        auto type = pending.guard([&] {
            try {
                restore = true;
                window.focus_element(*first);
                require(!restore && box->focused(), "Editor was not refocused during blur");
                edit();
            } catch (...) { inputError = std::current_exception(); }
        });
        std::jthread client([&] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                wil::com_ptr<IUIAutomation> uia;
                THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia.put())));
                wil::com_ptr<IUIAutomationElement> pane;
                THROW_IF_FAILED(uia->ElementFromHandle(hwnd, pane.put()));
                auto listener = winrt::make_self<ValueListener>(L"にほん");
                PROPERTYID property = UIA_ValueValuePropertyId;
                THROW_IF_FAILED(uia->AddPropertyChangedEventHandlerNativeArray(
                    pane.get(), TreeScope_Subtree, nullptr, listener.get(), &property, 1));
                auto unsubscribe = wil::scope_exit([&] { uia->RemoveAllEventHandlers(); });
                require(app.post(type), "Could not schedule composition");
                require(WaitForSingleObject(listener->heard.get(), 5000) == WAIT_OBJECT_0,
                        "Refocused editor lost the first preedit event");
            } catch (...) { clientError = std::current_exception(); }
            PostThreadMessageW(thread, WM_QUIT, 0, 0);
        });
        app.run();
        client.join();
        if (inputError) { std::rethrow_exception(inputError); }
        if (clientError) { std::rethrow_exception(clientError); }
        require(box->composing() && !first->composing() && box->text() == L"にほん", "TSF preedit did not appear in the editor");
        auto& tree = window.elements();
        require(tree.key({VK_RETURN, true}) && tree.key({VK_ESCAPE, true}) && tree.key({VK_F5, true}) &&
            tree.key({VK_TAB, true, false, true}) && box->composing(),
            "The editor left keys of the input method to shortcuts");
        require(!tree.key({VK_F4, true, false, false, true}) && !tree.key({VK_SPACE, true, false, false, true}) && !tree.key({VK_F10, true}) &&
            !tree.key({VK_VOLUME_MUTE, true}), "The editor took a key of Windows during a composition");
        wil::com_ptr<ITextRangeProvider> span;
        THROW_IF_FAILED(peer->GetActiveComposition(span.put()));
        require(span && range_text(*span) == L"にほん", "The reader lost the composing text");
        THROW_IF_FAILED(peer->GetConversionTarget(span.put()));
        require(span && range_text(*span) == L"にほん", "The reader lost the conversion target");
        edit();
        require(box->text() == L"日本" && first->text() == L"Draft",
                "TSF commit reached the wrong field or lost preedit");
        THROW_IF_FAILED(peer->GetActiveComposition(span.put()));
        require(!span && !box->composing(), "A committed composition was still active");
        require(!tree.key({VK_RETURN, true}) && !tree.key({VK_ESCAPE, true}), "The editor kept keys after the composition");
    }
    app.close();
    return 0;
}

// A new document reaches a screen reader once, when it is complete.
int rich_automation(const testing::Options& options) {
    Application app{options.warp};
    {
        auto box = std::make_shared<TextBox>(TextBox::Options{.name = L"Document", .multiline = true, .richText = true}, L"old");
        ElementWindow window{app, L"Rich text", 300, 200, box};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        box->select(0, -1);
        require(box->selection().end == 3, "A selection reached past the text");
        const auto hwnd = window.hwnd();
        const auto thread = GetCurrentThreadId();
        std::exception_ptr error;
        std::jthread client([&] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                wil::com_ptr<IUIAutomation> uia;
                THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia.put())));
                wil::com_ptr<IUIAutomationElement> pane;
                THROW_IF_FAILED(uia->ElementFromHandle(hwnd, pane.put()));
                auto listener = winrt::make_self<ValueListener>(L"last");
                PROPERTYID property = UIA_ValueValuePropertyId;
                THROW_IF_FAILED(uia->AddPropertyChangedEventHandlerNativeArray(pane.get(), TreeScope_Subtree, nullptr, listener.get(), &property, 1));
                const auto unsubscribe = wil::scope_exit([&] { uia->RemoveAllEventHandlers(); });
                require(app.post([&] {
                    box->set_rtf("{\\rtf1 first\\par{\\b second}}");
                    box->set_text(L"last");
                }), "Could not schedule the documents");
                require(WaitForSingleObject(listener->heard.get(), 5000) == WAIT_OBJECT_0, "The reader did not hear of a document");
                require(listener->before == std::vector<std::wstring>{L"first\rsecond"}, "The reader heard of a document that was not complete");
            } catch (...) { error = std::current_exception(); }
            PostThreadMessageW(thread, WM_QUIT, 0, 0);
        });
        app.run();
        client.join();
        if (error) { std::rethrow_exception(error); }
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

std::optional<UiaRect> selection_rectangle(ITextProvider& pattern) {
    using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
    Array selection, rectangles;
    THROW_IF_FAILED(pattern.GetSelection(selection.put()));
    LONG index{};
    wil::com_ptr<IUnknown> range;
    THROW_IF_FAILED(SafeArrayGetElement(selection.get(), &index, range.put()));
    THROW_IF_FAILED(range.query<ITextRangeProvider>()->GetBoundingRectangles(rectangles.put()));
    if (!rectangles || !rectangles.get()->rgsabound[0].cElements) { return {}; }
    require(rectangles.get()->rgsabound[0].cElements == 4, "Expected one visible selection rectangle");
    const auto* p = static_cast<const double*>(rectangles.get()->pvData);
    return UiaRect{p[0], p[1], p[2], p[3]};
}

// Word wrap, the ranges an application draws its scrollbars from, font styles and selection changes.
int view(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        // A search field keeps the keyboard while it moves the selection of the document.
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::flex});
        auto query = std::make_shared<TextBox>(TextBox::Options{.name = L"Find"});
        std::wstring text;
        for (int i = 0; i < 100; ++i) { text += L"line\r"; }
        auto document = std::make_shared<TextBox>(TextBox::Options{.name = L"Document", .multiline = true}, text);
        document->set_flex_grow(1);
        root->add(query);
        root->add(document);
        ElementWindow window{app, L"Search", 240, 200, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        require(window.focus_element(*query), "The search field did not take focus");
        const auto visible = [&] {
            POINTL at{};
            document->send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&at), document->selection().start);
            return at.y >= 0 && static_cast<float>(at.y) < document->bounds().height;
        };
        for (const long match : {400L, 5L, 250L}) {
            document->select(match, match + 4);
            require(visible() && query->focused(), "A selection made from another field stayed out of view");
        }
        flush(window);
        require(document->selection_rectangles().size() == 1 && !document->caret_visible(), "The selection lost its place or showed a caret");
    }
    {
        std::wstring text;
        for (int i = 0; i < 40; ++i) { text += L"A line that is much too long for the narrow window it has to fit in.\r"; }
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"View", .multiline = true}, text);
        ElementWindow window{app, L"View", 240, 120, edit};
        window.show(SW_SHOWNOACTIVATE);
        require(window.focus_element(*edit), "The editor did not take focus");
        flush(window);
        struct Range { LONG end, position, page; };
        const auto range = [&](bool vertical) {
            LONG low{}, high{}, at{}, page{};
            BOOL enabled{};
            auto* services = edit->text_services();
            THROW_IF_FAILED(vertical ? services->TxGetVScroll(&low, &high, &at, &page, &enabled)
                                     : services->TxGetHScroll(&low, &high, &at, &page, &enabled));
            return Range{high, at, page};
        };
        const auto lines = [&] { return edit->send(EM_GETLINECOUNT); };
        const auto wrapped = lines();
        require(edit->options().wordWrap && wrapped > 80 && range(true).end > range(true).page && range(false).end <= range(false).page,
            "Wrapped text did not fit the width or had no vertical range");

        for (int i = 0; i < 20 && !range(true).position; ++i) {
            SendMessageW(window.hwnd(), WM_KEYDOWN, VK_DOWN, 1);
            if (!range(true).position) { flush(window); }
        }
        require(range(true).position && window.elements().take_dirty_bounds().value_or(layout::Rect{}).height ==
                edit->bounds().height, "Scrolling with the caret did not repaint the view");
        edit->select(0, 0);
        edit->replace_selection(L"X");
        edit->set_word_wrap(false);
        require(lines() == 41 && range(false).end > range(false).page && edit->can_undo() && edit->text().starts_with(L"XA line"),
            "Turning wrap off kept the lines broken, had no horizontal range or lost the edit");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_END, 1);
        flush(window);
        require(range(false).position > 0 && edit->caret_bounds().x > 0 && edit->caret_bounds().x < 240,
            "The view did not follow the caret to the end of a long line");
        edit->set_word_wrap(true);
        flush(window);
        require(lines() == wrapped && range(false).position == 0, "Wrapping again left the text shifted sideways");
        edit->set_word_wrap(true);
        require(edit->undo() && edit->text() == text, "Changing wrap lost the undo history");

        edit->mark_saved();
        auto style = edit->options();
        const auto check = [&](WPARAM which) {
            CHARFORMAT2W format{};
            format.cbSize = sizeof(format);
            edit->send(EM_GETCHARFORMAT, which, reinterpret_cast<LPARAM>(&format));
            return format.wWeight == style.fontWeight && ((format.dwEffects & CFE_ITALIC) != 0) == style.italic;
        };
        for (const int weight : {FW_BOLD, FW_SEMIBOLD, 350, FW_NORMAL}) {
            style.fontWeight = weight;
            style.italic = !style.italic;
            edit->set_style(style);
            require(check(SCF_DEFAULT) && check(SCF_SELECTION) && !edit->modified() && !edit->can_undo(),
                "The font weight and italics did not reach the text, or counted as an edit");
        }
        style.fontWeight = FW_BOLD;
        edit->set_style(style);
        edit->set_text(L"New document");
        require(check(SCF_SELECTION), "A new document lost the font style");
        style.fontWeight = 0;
        require(testing::throws<std::invalid_argument>([&] { edit->set_style(style); }), "An invalid font weight was taken");

        const auto settle = [&] {
            require(app.post([&] { PostQuitMessage(0); }), "Could not queue a stop");
            app.run();
        };
        settle();   // Finish reporting the new document.
        unsigned moves{}, changes{};
        auto moved = edit->on_selection_changed([&] { ++moves; });
        auto changed = edit->on_text_changed([&] { ++changes; });
        edit->select(1, 1);
        edit->select(3, 5);
        settle();
        require(moves == 1 && changes == 0, "Two selections in a row were not reported once");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
        settle();
        require(moves == 2, "Collapsing the selection was not reported");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
        settle();
        require(moves == 3 && !changes, "A caret-only move was not reported once");
        edit->replace_selection(L"word");
        settle();
        require(moves == 4 && changes == 1, "An edit did not report the text and the caret once each");
        moved.disconnect();
        edit->select(0, 0);
        settle();
        require(moves == 4, "A disconnected selection callback ran");
    }
    app.close();
    return 0;
}

int rendering(const testing::Options& options) {
    // Detaching a focused TextBox must release its caret blink Timer so destroying the first
    // Application and moving the editor to another Application never touches the old Application.
    auto moved = std::make_shared<TextBox>(TextBox::Options{.name = L"Moved"});
    {
        auto first = std::make_unique<Application>(options.warp);
        {
            auto firstRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            firstRoot->add(moved);
            ElementWindow firstWindow{*first, L"First editor host", 200, 80, firstRoot};
            firstWindow.show(SW_SHOWNORMAL);
            firstWindow.focus();
            require(firstWindow.focus_element(*moved), "First host editor did not take focus");
            firstRoot->remove(*moved);
        }
        first->close();
        first.reset();
    }
    Application app{options.warp};
    {
        auto secondRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        secondRoot->add(moved);
        ElementWindow secondWindow{app, L"Second editor host", 200, 80, secondRoot};
        secondWindow.show(SW_SHOWNORMAL);
        secondWindow.focus();
        require(secondWindow.focus_element(*moved), "Second host editor did not take focus");
        SendMessageW(secondWindow.hwnd(), WM_CHAR, L'A', 1);
        require(moved->text() == L"A", "Editor moved across Applications did not accept input");
    }
    moved.reset();
    {
        // A move between insertion points repaints the old and new caret, not the whole page.
        auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Notes", .multiline = true,
            .fontSize = 24, .foreground = 0, .background = RGB(255, 255, 255)}, L"        Text");
        ElementWindow window{app, L"Caret", 500, 300, field};
        window.show(SW_SHOWNOACTIVATE);
        require(window.focus_element(*field), "The editor could not take focus");
        testing::reset_keyboard();
        field->select(1, 1);
        flush(window);
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);   // Show keyboard focus cues first.
        flush(window);
        const auto old = field->caret_bounds();
        const auto move = [&] {
            SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
            return window.elements().take_dirty_bounds().value_or(layout::Rect{});
        };
        const auto damage = move();
        const auto now = field->caret_bounds();
        require(now.x > old.x && damage.x <= old.x && damage.x + damage.width >= now.x + now.width &&
                damage.height > 0 && damage.height < field->bounds().height, "A caret move did not limit its repaint");
        window.invalidate(damage);
        flush(window);
        const auto ink = [&](layout::Rect r) {
            return testing::surface_pixel(app, window.composition_target().surface(),
                LONG((r.x + r.width / 2) * window.scale()), LONG((r.y + r.height / 2) * window.scale())).r;
        };
        require(ink(old) > 200 && ink(now) < 128, "The partial paint left the wrong caret");
        BYTE keys[256]{};
        keys[VK_SHIFT] = 0x80;
        THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys));
        require(move().height == field->bounds().height, "Extending a selection missed its highlight");
        testing::reset_keyboard();
        flush(window);
        require(move().height == field->bounds().height, "Collapsing a selection missed its highlight");
        field->set_painter([](ScopedSurfaceDraw& draw, TextBox& box) { box.draw_text(draw); });
        flush(window);
        require(move().height == field->bounds().height, "Custom editor chrome missed a selection change");
    }
    {
        // At 125%, a whole-pixel change of atlas offset can be a fractional DIP.
        using namespace winrt::Windows::Graphics::DirectX;
        auto box = std::make_shared<TextBox>(TextBox::Options{.name = L"Scaled", .fontSize = 24,
            .foreground = 0, .background = RGB(255, 255, 255), .placeholder = L"\u2588", .placeholderColor = 0}, L"\u2588");
        ElementWindow window{app, L"Scaled", 80, 40, box};
        window.elements().set_viewport({80, 40});
        window.elements().update_layout();
        auto surface = app.graphics().composition_device().CreateDrawingSurface({100, 104},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        const auto check = [&] {
            ScopedSurfaceDraw draw(surface, app.graphics(), 120);
            draw.clear_opaque(0xffffff);
            auto* dc = draw.context().get();
            D2D1_MATRIX_3X2_F base{};
            dc->GetTransform(&base);
            box->draw_text(draw);
            dc->SetTransform(D2D1::Matrix3x2F::Translation(0, 52 * 96.f / 120) * base);
            box->draw_text(draw);
            draw.finish();
            bool ink{};
            for (int y = 0; y < 50; ++y) {
                const auto first = testing::surface_pixel(app, surface, 18, y).r;
                const auto second = testing::surface_pixel(app, surface, 18, y + 52).r;
                ink |= first < 64;
                require(std::abs(first - second) < 12, "Moving by whole pixels shifted the glyph within its slot");
            }
            require(ink, "The scaled glyph did not render");
        };
        check();
        box->set_text(L"");
        check();
    }
    {
        // At fractional scales (125%, 150%, 175%), TextBox fills its background aliased so touching
        // opaque neighbors leave no blended hairline seam, and leaves the context's antialias mode intact.
        using namespace winrt::Windows::Graphics::DirectX;
        struct AliasedTile final : Element {
            void paint(ScopedSurfaceDraw& draw) override {
                auto* dc = draw.context().get();
                auto* brush = draw.solid_brush(0xffffff);
                const auto previous = dc->GetAntialiasMode();
                dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                dc->FillRectangle({0, 0, bounds().width, bounds().height}, brush);
                dc->SetAntialiasMode(previous);
            }
        };
        for (const UINT dpi : {120u, 144u, 168u}) {
            const float scale = static_cast<float>(dpi) / 96.0f;
            for (const float topHeight : {33.0f, 99.0f}) {
                auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
                auto above = std::make_shared<AliasedTile>();
                above->set_preferred_size({80, topHeight});
                // Focus the editor with matching white background and border so any seam shows as dark pixels.
                auto edit = std::make_shared<TextBox>(TextBox::Options{
                    .name = L"Seam",
                    .foreground = RGB(255, 255, 255),
                    .background = RGB(255, 255, 255),
                    .selectionColor = RGB(255, 255, 255)});
                edit->set_preferred_size({80, 33});
                auto below = std::make_shared<AliasedTile>();
                below->set_preferred_size({80, 33});
                root->add(above);
                root->add(edit);
                root->add(below);
                ElementTree tree{root};
                tree.set_background(0x000000);
                const float totalHeight = topHeight + 66.0f;
                tree.set_viewport({80, totalHeight});
                require(tree.focus(edit.get()), "Seam test editor did not take focus");
                const auto pxW = static_cast<LONG>(std::ceil(80.0f * scale));
                const auto pxH = static_cast<LONG>(std::ceil(totalHeight * scale));
                auto surface = app.graphics().composition_device().CreateDrawingSurface(
                    {static_cast<float>(pxW), static_cast<float>(pxH)},
                    DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
                D2D1_ANTIALIAS_MODE modeAfter{};
                {
                    ScopedSurfaceDraw draw(surface, app.graphics(), dpi);
                    tree.paint(draw);
                    modeAfter = draw.context()->GetAntialiasMode();
                    draw.finish();
                }
                require(modeAfter == D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                    "TextBox::paint did not restore the D2D antialias mode");
                const LONG sampleX = pxW / 2;
                const LONG firstEdge = static_cast<LONG>(std::floor(topHeight * scale));
                const LONG lastEdge = static_cast<LONG>(std::ceil((topHeight + 33.0f) * scale));
                for (LONG y = std::max<LONG>(0, firstEdge - 2); y <= std::min<LONG>(pxH - 1, lastEdge + 2); ++y) {
                    const auto p = testing::surface_pixel(app, surface, sampleX, y);
                    require(p.r == 255 && p.g == 255 && p.b == 255,
                        "Fractional-DPI TextBox boundary left a blended seam");
                }
            }
        }
    }
    {
        auto outer = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::scroll});
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Notes", .multiline = true, .fontSize = 20},
                                              L"1\r2\r3\r4\r5\r6\r7\r8\r9\r10\r11\r12\r13\r14\r15\r16");
        edit->set_preferred_size({180, 180});
        outer->add(edit);
        ElementWindow window{app, L"Nested scrolling", 200, 100, outer};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        outer->set_scroll_offset(32);
        for (const float delta : {1.f, -1.f}) {
            edit->send(WM_VSCROLL, delta > 0 ? SB_TOP : SB_BOTTOM);
            POINT position{};
            edit->send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&position));
            require(delta > 0 ? position.y == 0 : position.y > 0, "Editor did not reach its scroll boundary");
            require(window.elements().hit_test({20, 20}) == edit.get(), "The wheel missed the editor");
            const auto before = outer->scroll_offset();
            require(window.elements().pointer({.kind = PointerEvent::Kind::wheel, .position = {20, 20},
                                               .wheelDelta = delta, .wheelLines = 1}) &&
                    outer->scroll_offset() == before - delta * 16, "Editor swallowed the wheel at its scroll boundary");
        }
    }
    {
        auto root = std::make_shared<Element>();
        TextBox::Options style{.name = L"Notes",
                               .multiline = true,
                               .fontSize = 20,
                               .padding = 8,
                               .foreground = RGB(255, 255, 255),
                               .background = RGB(20, 40, 60),
                               .selectionColor = RGB(170, 70, 80)};
        auto edit = std::make_shared<TextBox>(style, L"Windowless editing wraps across lines 日本語");
        root->add(edit);
        edit->set_offset({24, 12});
        ElementWindow window{app, L"Notes", 206, 130, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        const auto pixel = [&](int x, int y) {
            return testing::surface_pixel(app, window.composition_target().surface(), LONG(x * window.scale()),
                                          LONG(y * window.scale()));
        };
        require(pixel(18, 20).a == 0 && testing::matches(pixel(26, 14), 0x14283c), "Editor clip or translation failed");
        const auto find_ink = [&](const auto& surface, int left, int top) -> std::optional<POINT> {
            for (int y = top + 8; y < top + 36; y += 2) {
                for (int x = left + 8; x < left + 86; x += 2) {
                    if (testing::surface_pixel(app, surface, LONG(x * window.scale()), LONG(y * window.scale())).r > 170) {
                        return POINT{x, y};
                    }
                }
            }
            return {};
        };
        const auto ink = find_ink(window.composition_target().surface(), 24, 12);
        require(ink.has_value(), "Rich Edit glyphs missing from the composition surface");
        flush(window);
        window.invalidate({float(ink->x), float(ink->y), 2, 2});
        flush(window);
        require(pixel(ink->x, ink->y).r > 170, "Partial repaint erased the glyph under the dirty rectangle");
        edit->set_offset({24, 64});
        const auto snapshot = window.snapshot({24, 64, 120, 40}).Brush().as<composition::CompositionSurfaceBrush>().Surface();
        require(find_ink(snapshot, 0, 0).has_value(), "A translated snapshot lost the editor text");
        edit->set_offset({24, 12});
        flush(window);
        window.focus();
        edit->select(0, -1);
        flush(window);
        const auto lines = edit->selection_rectangles();
        require(lines.size() >= 2 && lines.front().x >= 0 && lines.back().y > lines.front().y,
                "Selection rectangles did not follow the translated, wrapped editor");
        bool highlight{};
        for (int y = 20; y < 53 && !highlight; y += 3) {
            for (int x = 35; x < 125 && !highlight; x += 3) {
                const auto p = pixel(x, y);
                highlight = p.r > p.b + 24 && p.r > p.g + 24;
            }
        }
        require(highlight, "Selection missing or ignored the palette");
        edit->select(0, 0);
        const auto start = edit->caret_bounds();
        edit->select(32, 32);
        require(edit->caret_bounds().y > start.y, "Caret failed to follow wrapped text");
        app.graphics().recreate();
        window.invalidate();
        flush(window);
        edit->set_painter([](ScopedSurfaceDraw& draw, TextBox& box) {
            const auto r = box.bounds();
            draw.context()->FillRoundedRectangle({{0, 0, r.width, r.height}, 8, 8}, draw.solid_brush(0x075D60));
            box.draw_text(draw);
            box.draw_caret(draw);
        });
        edit->set_text(L"first\rsecond\rthird\rfourth\rfifth\rsixth\rseventh\rlast");
        edit->select(0, 0);
        flush(window);
        require(testing::matches(pixel(28, 25), 0x075d60), "Custom painter did not replace editor chrome");
        edit->select(42, 42);
        flush(window);
        const auto end = edit->caret_bounds();
        require(end.height > 0 && end.y >= 0 && end.y + end.height <= edit->bounds().height + 1,
                "Scrolling failed to keep insertion point inside the viewport");
        root->remove(*edit);
        require(!window.elements().focused(), "Detached editor retained focus");
        root->add(edit);
        flush(window);
        window.elements().focus(edit.get());
        SendMessageW(window.hwnd(), WM_CHAR, L'!', 1);
        require(edit->text().find(L'!') != std::wstring::npos, "Reattached editor stopped accepting input");
    }
    {
        auto root = std::make_shared<Element>();
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Lines", .multiline = true, .fontSize = 20,
                                                               .padding = 8},
                                              L"One\rTwo\rThree\rFour\rFive\rSix\rSeven\rEight\rNine\rTen");
        root->add(edit);
        edit->set_offset({24, 12});
        ElementWindow window{app, L"Lines", 206, 130, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        for (long first : {0, 9, 35}) {
            edit->select(first, -1);
            POINT origin{0, first == 9 ? 48L : 0L};
            edit->send(EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&origin));
            flush(window);
            const auto before = edit->selection();
            const auto lines = edit->selection_rectangles();
            POINT after{};
            edit->send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&after));
            require(after.y == origin.y, "Reading selection geometry scrolled the document");
            require(edit->selection().start == before.start && edit->selection().end == before.end,
                    "Reading selection geometry moved the selection");
            if (first == 35) {
                require(lines.empty(), "An offscreen selection had visible rectangles");
            } else {
                require(lines.size() >= 2 && lines.front().y >= 0 && lines.back().y > lines.front().y &&
                            lines.back().y + lines.back().height <= edit->viewport_bounds(true).height + .5f,
                        "Selection extending past the viewport lost its visible lines or escaped its clip");
            }
        }
    }
    for (bool multiline : {false, true}) {
        auto root = std::make_shared<Element>();
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Mixed", .multiline = multiline, .fontSize = 18,
                                                               .padding = 8},
                                              L"abc \u05d0\u05d1\u05d2 xyz");
        root->add(edit);
        ElementWindow window{app, L"Mixed", 206, 130, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        edit->select(2, 6);
        const auto runs = edit->selection_rectangles();
        require(runs.size() == 2 && runs[0].y == runs[1].y && runs[0].x + runs[0].width < runs[1].x,
                "Mixed-direction selection covered the unselected letter between its runs");
        edit->set_text(L"\u05d0 1,23 \u05d1");
        edit->select(4, 6);
        require(edit->selection_rectangles().size() == 1, "Selection lost the digits in a right-to-left run");
        constexpr layout::Point offset{24, 12};
        edit->set_offset(offset);
        flush(window);
        window.focus();
        require(window.focus_element(*edit), "The mixed-script editor could not take focus");
        SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        auto peer = automation_peer(*edit);
        require(!!peer, "Missing mixed-script editor peer");
        auto pattern = peer.query<ITextProvider>();
        const auto scale = window.scale();
        POINT origin{std::lround(offset.x * scale), std::lround(offset.y * scale)};
        THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(window.hwnd(), &origin));
        if (multiline) {
            edit->set_text(L"אבג דהו זחט יכל מנס כלמ אבג דהו זחט יכל מנס כלמ");
            flush(window);
            const auto wrap = static_cast<LONG>(edit->send(EM_LINEINDEX, 1));
            require(wrap > 1 && edit->text().at(wrap - 1) == L' ', "Expected a soft wrap after a space");
            edit->select(wrap - 1, wrap);
            const auto space = edit->selection_rectangles();
            require(space.size() == 1 && space.front().x < edit->options().padding,
                    "Selection lost the space beyond the left inset at a right-to-left wrap");
            const auto rect = selection_rectangle(*pattern);
            require(rect && rect->left >= origin.x && rect->left < origin.x + edit->options().padding * scale &&
                rect->width > 0, "UIA clipped the wrapped space to the text inset");
        } else {
            edit->set_text(L"A\u200e\u200fB");
            edit->select(1, 3);
            require(!selection_rectangle(*pattern), "UIA gave directional marks a highlight");

            // Alternate Latin and Hebrew past the initial run buffer, then select a clipped Latin suffix.
            std::wstring line;
            for (int i = 0; i < 40; ++i) { line += L"a\u05d0"; }
            line += L" WWWWWWWW";
            edit->set_text(line);
            const auto first = static_cast<LONG>(line.size()) - 8;
            edit->select(first, -1);
            flush(window);
            const auto position = [&](LONG index) {
                POINTL p{};
                edit->send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&p), index);
                return p;
            };
            const auto start = position(first);
            const auto width = edit->viewport_bounds(true).width;
            require(position(0).x < 0 && start.x > 0 && start.x < width && position(first + 8).x > width,
                "Expected a clipped, scrolled selection");
            const auto rect = selection_rectangle(*pattern);
            require(rect && std::abs(rect->left - origin.x - start.x * scale) < 1 &&
                std::abs(rect->top - origin.y - start.y * scale) < 1 && rect->height > 0 &&
                std::abs(rect->left + rect->width - origin.x - width * scale) < 1,
                "UIA selection missed the scrolled text or extended past the viewport");
        }
    }
    app.close();
    return 0;
}
}

void check_reading_view(ElementWindow& window, Element& root) {
    auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Preview", .readOnly = true}, L"Read only");
    root.add(field);
    flush(window);
    auto peer = automation_peer(*field);
    require(!!peer, "Missing preview");
    auto value = peer.query<IValueProvider>();
    BOOL readOnly{};
    THROW_IF_FAILED(value->get_IsReadOnly(&readOnly));
    require(readOnly && FAILED(value->SetValue(L"changed")), "The preview allowed editing");
    auto property = [&](PROPERTYID id) {
        wil::unique_variant result;
        THROW_IF_FAILED(peer->GetPropertyValue(id, result.addressof()));
        require(result.vt == VT_BOOL, "Missing editor state property");
        return result.boolVal == VARIANT_TRUE;
    };
    require(property(UIA_ValueIsReadOnlyPropertyId) && !property(UIA_IsOffscreenPropertyId),
            "Visible preview properties disagree with its patterns");
    auto fragment = peer.query<IRawElementProviderFragment>();
    THROW_IF_FAILED(fragment->SetFocus());
    UiaRect bounds{};
    THROW_IF_FAILED(fragment->get_BoundingRectangle(&bounds));
    require(field->focused() && bounds.width > 0 && bounds.height > 0, "The preview was not exposed");
    auto text = peer.query<ITextProvider2>();
    SupportedTextSelection selection{};
    THROW_IF_FAILED(text->get_SupportedTextSelection(&selection));
    require(selection == SupportedTextSelection_Single, "Unexpected selection model");
    wil::com_ptr<ITextRangeProvider> range;
    THROW_IF_FAILED(text->RangeFromPoint({bounds.left, bounds.top}, range.put()));
    require(range && range_text(*range).empty(), "The point did not return a caret");
    THROW_IF_FAILED(range->ExpandToEnclosingUnit(TextUnit_Line));
    require(range_text(*range) == field->text(), "Line expansion lost visible text");
    THROW_IF_FAILED(range->ScrollIntoView(TRUE));
    wil::com_ptr<IRawElementProviderSimple> enclosing;
    THROW_IF_FAILED(range->GetEnclosingElement(enclosing.put()));
    require(enclosing == peer, "A range lost its owner");
    using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
    Array children, visible;
    THROW_IF_FAILED(range->GetChildren(children.put()));
    THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
    require(children && !children.get()->rgsabound->cElements && visible && visible.get()->rgsabound->cElements == 1,
            "A plain text line should expose a single visible range and no embedded objects");

    auto start = TextPatternRangeEndpoint_Start, end = TextPatternRangeEndpoint_End;
    wil::com_ptr<ITextRangeProvider> doc;
    THROW_IF_FAILED(text->get_DocumentRange(doc.put()));
    THROW_IF_FAILED(range->MoveEndpointByRange(start, doc.get(), end));
    require(range_text(*range).empty(), "Moving to the end left a nonempty range");
    THROW_IF_FAILED(range->MoveEndpointByRange(start, doc.get(), start));
    THROW_IF_FAILED(range->MoveEndpointByRange(end, doc.get(), start));
    int moved{};
    THROW_IF_FAILED(range->MoveEndpointByUnit(end, TextUnit_Character, 4, &moved));
    require(moved == 4 && range_text(*range) == L"Read", "The endpoint missed the first word");
    auto only = wil::make_bstr(L"only");
    wil::com_ptr<ITextRangeProvider> match;
    THROW_IF_FAILED(range->FindText(only.get(), FALSE, FALSE, match.put()));
    require(!match, "Search escaped its range");
    THROW_IF_FAILED(doc->FindText(only.get(), FALSE, FALSE, match.put()));
    require(match && range_text(*match) == L"only", "Search missed the final word");
    THROW_IF_FAILED(range->MoveEndpointByUnit(end, TextUnit_Character, 100, &moved));
    require(moved == 5 && range_text(*range) == field->text(), "Movement counted the final paragraph mark");
    require(FAILED(range->AddToSelection()) && FAILED(range->RemoveFromSelection()),
            "A single-selection editor accepted a second selection");
    THROW_IF_FAILED(range->ScrollIntoView(FALSE));

    // Only the second word is reachable, even when the request runs past the document.
    THROW_IF_FAILED(doc->Move(TextUnit_Word, 10, &moved));
    require(moved == 1 && range_text(*doc) == L"only", "A partial move skipped the final word");
    THROW_IF_FAILED(doc->Move(TextUnit_Word, 1, &moved));
    require(!moved && range_text(*doc) == L"only", "A move past the last word collapsed it");
    THROW_IF_FAILED(doc->Move(TextUnit_Word, -10, &moved));
    require(moved == -1 && range_text(*doc) == L"Read ", "A partial move missed the first word");

    field->set_text(L"Hello");
    THROW_IF_FAILED(text->get_DocumentRange(doc.put()));
    for (auto unit : {TextUnit_Word, TextUnit_Format, TextUnit_Line, TextUnit_Paragraph}) {
        for (int count : {1, 2, -1}) {
            THROW_IF_FAILED(doc->Move(unit, count, &moved));
            require(!moved && range_text(*doc) == L"Hello", "A failed move changed the original range");
        }
    }
    THROW_IF_FAILED(doc->Clone(range.put()));
    THROW_IF_FAILED(range->MoveEndpointByRange(end, doc.get(), start));
    THROW_IF_FAILED(range->Move(TextUnit_Word, 1, &moved));
    int distance{};
    THROW_IF_FAILED(range->CompareEndpoints(start, doc.get(), end, &distance));
    require(moved == 1 && !distance && range_text(*range).empty(), "The caret missed the document end");

    const auto span = [&](LONG index) {
        wil::com_ptr<IUnknown> item;
        THROW_IF_FAILED(SafeArrayGetElement(visible.get(), &index, item.put()));
        return range_text(*item.query<ITextRangeProvider>());
    };
    const auto line = L"start" + std::wstring(100, L'W') + L"end";
    field->set_text(line);
    for (const LONG at : {0L, static_cast<LONG>(line.size())}) {
        field->select(at, at);
        flush(window);
        THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
        require(visible && visible.get()->rgsabound->cElements == 1, "Expected a single visible span");
        auto part = span(0);
        require(!part.empty() && part.size() < line.size() && (at ? line.ends_with(part) : line.starts_with(part)),
                "Visible text included the scrolled-out end of the line");
    }
    POINT scroll{100, 0};
    field->send(EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    root.set_clip(layout::Rect{0, 0, 4, 48});
    flush(window);
    THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
    require(visible && visible.get()->rgsabound->cElements == 1 && !span(0).empty(),
            "A scrolled letter in the left inset disappeared");
    THROW_IF_FAILED(fragment->get_BoundingRectangle(&bounds));
    require(bounds.width > 0 && bounds.height > 0 && std::abs(bounds.width - 4 * window.scale()) < 1,
            "The editor bounds excluded the visible inset");
    root.set_clip(std::nullopt);

    // At the start, the right edge clips the logical start of the Hebrew run.
    field->set_text(L"ABC" + std::wstring(100, L'א') + L"ב");
    field->select(0, 0);
    flush(window);
    THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
    require(visible && visible.get()->rgsabound->cElements == 2 && span(0) == L"ABC" && span(1).ends_with(L"ב"),
            "A clipped bidirectional line lost its disjoint visible spans");

    root.set_clip(layout::Rect{0, 45, 180, 24});
    flush(window);
    THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
    require(!property(UIA_IsOffscreenPropertyId) && visible && visible.get()->rgsabound->cElements == 1 &&
            span(0).empty(), "The blank area below a clipped line exposed text");
    root.set_clip(std::nullopt);
    field->set_offset({800, 0});
    flush(window);
    THROW_IF_FAILED(text->GetVisibleRanges(visible.put()));
    require(property(UIA_IsOffscreenPropertyId) && visible && !visible.get()->rgsabound->cElements, "An offscreen field reported visible text");
    root.remove(*field);
}

int automation_ranges(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>();
        auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Draft", .multiline = true}, L"One two ONE");
        root->add(field);
        ElementWindow window{app, L"Editor ranges", 320, 120, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        auto peer = automation_peer(*field);
        require(!!peer, "Missing editor peer");
        auto text = peer.query<ITextProvider2>();
        auto value = peer.query<IValueProvider>();
        const auto focusable = [&] {
            wil::unique_variant v;
            THROW_IF_FAILED(peer->GetPropertyValue(UIA_IsKeyboardFocusablePropertyId, v.addressof()));
            require(v.vt == VT_BOOL, "Missing keyboard focusability");
            return v.boolVal == VARIANT_TRUE;
        };
        field->set_focusable(false);
        require(!focusable(), "The peer ignored disabled keyboard focus");
        field->set_focusable(true);
        root->set_enabled(false);
        require(!focusable() && value->SetValue(L"disabled") == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED),
                "An ancestor disabled the field but left it actionable");
        root->set_enabled(true);
        window.set_enabled(false);
        require(!focusable(), "Disabled window reported a focusable editor");
        window.set_enabled(true);
        require(focusable() && window.focus_element(*field), "The editor did not regain focusability");

        wil::com_ptr<ITextRangeProvider> doc, copy, hit;
        THROW_IF_FAILED(text->get_DocumentRange(doc.put()));
        THROW_IF_FAILED(doc->Clone(copy.put()));
        BOOL same{};
        THROW_IF_FAILED(doc->Compare(copy.get(), &same));
        require(same && range_text(*doc, 3) == L"One" && range_text(*doc, 0).empty(),
                "Reading a prefix changed the range");
        auto search = wil::make_bstr(L"one");
        THROW_IF_FAILED(doc->FindText(search.get(), TRUE, TRUE, hit.put()));
        require(hit && range_text(*hit) == L"ONE", "Backward search missed the final word");
        THROW_IF_FAILED(hit->Select());
        require(field->selection().start == 8 && field->selection().end == 11, "Search result selected the wrong text");
        BOOL active{};
        THROW_IF_FAILED(text->GetCaretRange(&active, copy.put()));
        require(active && range_text(*copy).empty(), "The active caret is not a point");
        using Array = wil::unique_any<SAFEARRAY*, decltype(&SafeArrayDestroy), SafeArrayDestroy>;
        Array caret;
        THROW_IF_FAILED(copy->GetBoundingRectangles(caret.put()));
        require(caret && caret.get()->rgsabound->cElements == 4, "The visible caret has no screen rectangle");
        int moved{};
        THROW_IF_FAILED(copy->Move(TextUnit_Character, 0, &moved));
        require(!moved && range_text(*copy).empty(), "A zero move changed the caret");

        THROW_IF_FAILED(copy->ExpandToEnclosingUnit(TextUnit_Word));
        require(range_text(*copy) == L"ONE", "Expanding the end caret lost the last word");
        int distance{};
        THROW_IF_FAILED(hit->CompareEndpoints(TextPatternRangeEndpoint_Start, doc.get(), TextPatternRangeEndpoint_Start, &distance));
        require(distance == 8, "Range offset disagrees with the selection");

        wil::unique_variant font;
        THROW_IF_FAILED(doc->GetAttributeValue(UIA_FontNameAttributeId, font.addressof()));
        require(font.vt == VT_BSTR && SysStringLen(font.bstrVal), "No text font");
        THROW_IF_FAILED(doc->FindAttribute(UIA_FontNameAttributeId, font, FALSE, copy.put()));
        require(copy && range_text(*copy) == field->text(), "Font search missed a matching run");
        // Uniform attributes round-trip through a backwards search, including the array of tab stops.
        for (const auto id : {UIA_AnimationStyleAttributeId, UIA_BackgroundColorAttributeId, UIA_BulletStyleAttributeId,
                              UIA_CapStyleAttributeId, UIA_CultureAttributeId, UIA_FontSizeAttributeId,
                              UIA_FontWeightAttributeId, UIA_ForegroundColorAttributeId, UIA_HorizontalTextAlignmentAttributeId,
                              UIA_IndentationFirstLineAttributeId, UIA_IndentationLeadingAttributeId,
                              UIA_IndentationTrailingAttributeId, UIA_IsHiddenAttributeId, UIA_IsItalicAttributeId,
                              UIA_IsReadOnlyAttributeId, UIA_IsSubscriptAttributeId, UIA_IsSuperscriptAttributeId,
                              UIA_OutlineStylesAttributeId, UIA_StrikethroughStyleAttributeId, UIA_TabsAttributeId,
                              UIA_TextFlowDirectionsAttributeId, UIA_UnderlineStyleAttributeId}) {
            wil::unique_variant attribute;
            THROW_IF_FAILED(doc->GetAttributeValue(id, attribute.addressof()));
            require(attribute.vt != VT_EMPTY && attribute.vt != VT_UNKNOWN, "Missing uniform text attribute");
            THROW_IF_FAILED(doc->FindAttribute(id, attribute, TRUE, copy.put()));
            require(copy && range_text(*copy) == field->text(), "Backward attribute search lost part of the document");
        }
        wil::unique_variant missing;
        THROW_IF_FAILED(doc->GetAttributeValue(UIA_AnnotationTypesAttributeId, missing.addressof()));
        wil::com_ptr<IUnknown> unsupported;
        THROW_IF_FAILED(UiaGetReservedNotSupportedValue(unsupported.put()));
        require(missing.vt == VT_UNKNOWN && missing.punkVal == unsupported.get(), "Unsupported attribute lost its marker");
        field->select(0, 0);
        field->replace_selection(L"New ");
        require(range_text(*hit) == L"ONE", "An insertion before the range invalidated its text");
        THROW_IF_FAILED(hit->Select());
        require(field->selection().start == 12, "The range did not move with its text");

        field->set_text(L"abc אבג xyz אבג");
        THROW_IF_FAILED(text->get_DocumentRange(doc.put()));
        // A uniform attribute can extend across several script runs.
        wil::unique_variant readOnly;
        THROW_IF_FAILED(doc->GetAttributeValue(UIA_IsReadOnlyAttributeId, readOnly.addressof()));
        require(readOnly.vt == VT_BOOL && readOnly.boolVal == VARIANT_FALSE, "Writable text reported as read-only");
        wil::unique_variant weight;
        THROW_IF_FAILED(doc->GetAttributeValue(UIA_FontWeightAttributeId, weight.addressof()));
        for (bool back : {false, true}) {
            THROW_IF_FAILED(doc->FindAttribute(UIA_FontWeightAttributeId, weight, back, copy.put()));
            require(copy && range_text(*copy) == field->text(), "An attribute search stopped at a script boundary");
        }
        wil::unique_variant flow;
        THROW_IF_FAILED(doc->GetAttributeValue(UIA_TextFlowDirectionsAttributeId, flow.addressof()));
        wil::com_ptr<IUnknown> mixed;
        THROW_IF_FAILED(UiaGetReservedMixedAttributeValue(mixed.put()));
        require(flow.vt == VT_UNKNOWN && flow.punkVal == mixed.get(), "A mixed direction was reported as uniform");
        VARIANT rtl{};
        rtl.vt = VT_I4;
        rtl.lVal = FlowDirections_RightToLeft;
        for (const bool back : {false, true}) {
            THROW_IF_FAILED(doc->FindAttribute(UIA_TextFlowDirectionsAttributeId, rtl, back, copy.put()));
            require(copy && range_text(*copy).starts_with(L"אבג"), "Search missed the Hebrew text");
            THROW_IF_FAILED(copy->CompareEndpoints(TextPatternRangeEndpoint_Start, doc.get(),
                                                   TextPatternRangeEndpoint_Start, &distance));
            require(distance == (back ? 12 : 4), "Search returned the wrong occurrence");
        }
        root->remove(*field);
        root->add(field);
        flush(window);
        wil::unique_bstr old;
        require(hit->GetText(-1, old.put()) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE) && !old &&
                value->SetValue(L"stale") == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE), "A detached reader reached the new attachment");
        auto fresh = automation_peer(*field);
        THROW_IF_FAILED(fresh.query<IValueProvider>()->SetValue(L"Replacement"));
        require(field->text() == L"Replacement", "A new peer could not edit the reattached field");
        root->remove(*field);
        check_reading_view(window, *root);
    }
    app.close();
    return 0;
}

void range_movement(IUIAutomationElement& node) {
    wil::com_ptr<IUIAutomationTextPattern> pattern;
    THROW_IF_FAILED(node.GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(pattern.put())));
    require(!!pattern, "No text pattern on the editor");
    wil::com_ptr<IUIAutomationTextRange> range;
    THROW_IF_FAILED(pattern->get_DocumentRange(range.put()));
    int moved{};
    const auto check = [&](int count, std::wstring_view expected) {
        wil::unique_bstr text;
        THROW_IF_FAILED(range->GetText(-1, text.put()));
        require(text && std::wstring_view(text.get()) == expected, "Wrong text after moving across a joined emoji");
        require(moved == count, "Wrong number of units moved");
    };
    THROW_IF_FAILED(range->Move(TextUnit_Character, 1, &moved));
    check(1, L"👩‍💻");
    THROW_IF_FAILED(range->Move(TextUnit_Character, 2, &moved));
    check(2, L"B");
    THROW_IF_FAILED(range->Move(TextUnit_Character, -2, &moved));
    check(-2, L"👩‍💻");
    // A large forward move lands on the final visible character, even from a nonzero offset.
    THROW_IF_FAILED(range->Move(TextUnit_Character, INT_MAX, &moved));
    check(6, L"C");

    THROW_IF_FAILED(pattern->get_DocumentRange(range.put()));
    constexpr auto start = TextPatternRangeEndpoint_Start;
    THROW_IF_FAILED(range->MoveEndpointByUnit(start, TextUnit_Character, 1, &moved));
    THROW_IF_FAILED(range->MoveEndpointByUnit(start, TextUnit_Format, 2, &moved));
    check(2, L"BC");
}

// A text box moved from one container to another, as a page built again moves its fields: UI
// Automation still finds it, and its value.
int accessibility_moved(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto first = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto second = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Moved"}, L"A👩‍💻BC");
        // Named by its own description, as a labelled field is.
        edit->set_accessibility({.name = L"Moved", .controlType = UIA_EditControlTypeId});
        first->add(edit);
        root->add(first);
        ElementWindow window{app, L"Moved editor", 240, 160, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        require(window.focus_element(*edit), "Focus the editor");
        flush(window);
        // The page it was on goes first, and then it joins the next page.
        root->remove(*first);
        flush(window);
        first->remove(*edit);
        second->add(edit);
        root->add(second);
        flush(window);
        const auto hwnd = window.hwnd();
        std::exception_ptr error;
        std::jthread client([&] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                wil::com_ptr<IUIAutomation> uia;
                THROW_IF_FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia.put())));
                wil::com_ptr<IUIAutomationElement> pane, node;
                THROW_IF_FAILED(uia->ElementFromHandle(hwnd, pane.put()));
                VARIANT editType{};
                editType.vt = VT_I4;
                editType.lVal = UIA_EditControlTypeId;
                wil::com_ptr<IUIAutomationCondition> isEdit;
                THROW_IF_FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, editType, isEdit.put()));
                THROW_IF_FAILED(pane->FindFirst(TreeScope_Descendants, isEdit.get(), node.put()));
                require(!!node, "UIA lost the editor once it moved");
                wil::com_ptr<IUIAutomationValuePattern> pattern;
                THROW_IF_FAILED(node->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(pattern.put())));
                require(!!pattern, "The moved editor has no ValuePattern");
                wil::unique_bstr value;
                THROW_IF_FAILED(pattern->get_CurrentValue(value.put()));
                require(value && std::wstring_view(value.get()) == L"A👩‍💻BC", "The moved editor's value");
                range_movement(*node);
            } catch (...) { error = std::current_exception(); }
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        });
        app.run();
        client.join();
        if (error) { std::rethrow_exception(error); }
    }
    app.close();
    return 0;
}

int accessibility(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto edit = std::make_shared<TextBox>(TextBox::Options{.name = L"Subject"}, L"日本語");
        auto second = std::make_shared<TextBox>(TextBox::Options{.name = L"Body", .multiline = true}, L"Second field");
        auto password = std::make_shared<TextBox>(TextBox::Options{.name = L"Password", .passwordChar = L'\x25CF'}, L"secret");
        root->add(edit);
        root->add(second);
        root->add(password);
        ElementWindow window{app, L"Accessible editor", 240, 160, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        const auto hwnd = window.hwnd();
        std::exception_ptr error;
        std::jthread client([&] {
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                const auto uninit = wil::scope_exit([] { winrt::uninit_apartment(); });
                wil::com_ptr<IUIAutomation> uia;
                THROW_IF_FAILED(
                    CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia.put())));
                wil::com_ptr<IUIAutomationElement> pane, node, sibling;
                THROW_IF_FAILED(uia->ElementFromHandle(hwnd, pane.put()));
                wil::com_ptr<IUIAutomationTreeWalker> walker;
                THROW_IF_FAILED(uia->get_ControlViewWalker(walker.put()));
                VARIANT editType{};
                editType.vt = VT_I4;
                editType.lVal = UIA_EditControlTypeId;
                wil::com_ptr<IUIAutomationCondition> isEdit;
                THROW_IF_FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, editType, isEdit.put()));
                THROW_IF_FAILED(pane->FindFirst(TreeScope_Children, isEdit.get(), node.put()));
                require(!!node, "UIA could not find the windowless editor");
                wil::unique_bstr name;
                THROW_IF_FAILED(node->get_CurrentName(name.put()));
                require(name && std::wstring_view(name.get()) == L"Subject", "UIA editor label");
                THROW_IF_FAILED(walker->GetNextSiblingElement(node.get(), sibling.put()));
                require(!!sibling, "UIA could not navigate between editors");
                THROW_IF_FAILED(sibling->SetFocus());
                BOOL focused{};
                THROW_IF_FAILED(sibling->get_CurrentHasKeyboardFocus(&focused));
                require(focused, "UI Automation did not focus the requested editor");
                wil::com_ptr<IUIAutomationTextPattern> text;
                THROW_IF_FAILED(node->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(text.put())));
                require(!!text, "Missing TextPattern");
                wil::com_ptr<IUIAutomationTextRange> range;
                THROW_IF_FAILED(text->get_DocumentRange(range.put()));
                wil::unique_bstr value;
                THROW_IF_FAILED(range->GetText(-1, value.put()));
                require(value && std::wstring_view(value.get()).starts_with(L"日本語"), "Screen reader document range");
                THROW_IF_FAILED(range->Select());
                SAFEARRAY* rects{};
                THROW_IF_FAILED(range->GetBoundingRectangles(&rects));
                const auto release = wil::scope_exit([&] { SafeArrayDestroy(rects); });
                require(rects && rects->rgsabound[0].cElements >= 4, "Missing screen reader selection geometry");
                wil::com_ptr<IUIAutomationValuePattern> pattern;
                THROW_IF_FAILED(sibling->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(pattern.put())));
                require(!!pattern, "Missing ValuePattern");
                wil::unique_bstr replacement{SysAllocString(L"Changed by UI Automation")};
                THROW_IF_FAILED(pattern->SetValue(replacement.get()));
                wil::com_ptr<IUIAutomationElement> field;
                THROW_IF_FAILED(walker->GetNextSiblingElement(sibling.get(), field.put()));
                BOOL protectedText{};
                require(!!field, "UIA lost the password editor");
                THROW_IF_FAILED(field->get_CurrentIsPassword(&protectedText));
                require(protectedText, "UIA did not mark the password as protected");
                wil::unique_variant property;
                THROW_IF_FAILED(field->GetCurrentPropertyValue(UIA_ValueValuePropertyId, property.addressof()));
                const auto masked = [](BSTR value) {
                    // Rich Edit can return password glyphs and a paragraph mark instead of an empty value.
                    return !value || std::wstring_view{value, SysStringLen(value)}.find_first_not_of(L"\x25CF*\r\n") == std::wstring_view::npos;
                };
                require(property.vt != VT_BSTR || masked(property.bstrVal), "UIA exposed a password value");
                wil::com_ptr<IUIAutomationValuePattern> secretValue;
                THROW_IF_FAILED(field->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(secretValue.put())));
                if (secretValue) {
                    wil::unique_bstr result;
                    const auto status = secretValue->get_CurrentValue(result.put());
                    require(FAILED(status) || masked(result.get()), "ValuePattern exposed a password");
                }
                wil::com_ptr<IUIAutomationTextPattern> secretText;
                THROW_IF_FAILED(field->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(secretText.put())));
                if (secretText) {
                    wil::com_ptr<IUIAutomationTextRange> document;
                    THROW_IF_FAILED(secretText->get_DocumentRange(document.put()));
                    wil::unique_bstr result;
                    const auto status = document->GetText(-1, result.put());
                    require(FAILED(status) || masked(result.get()), "TextPattern exposed a password");
                }
            } catch (...) { error = std::current_exception(); }
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        });
        app.run();
        client.join();
        if (error) { std::rethrow_exception(error); }
        require(second->text() == L"Changed by UI Automation", "UIA edits did not reach document");
    }
    app.close();
    return 0;
}
int main(int argc, char** argv) {
    return testing::run(argc, argv,
                        {{"editing", editing},
                         {"password", password},
                         {"rich", rich},
                         {"rich-automation", rich_automation},
                         {"accessibility-moved", accessibility_moved},
                         {"automation-ranges", automation_ranges},
                         {"cursor", cursor},
                         {"rendering", rendering},
                         {"view", view},
                         {"clipboard", clipboard},
                         {"accessibility", accessibility},
                         {"composition", composition_input}});
}
