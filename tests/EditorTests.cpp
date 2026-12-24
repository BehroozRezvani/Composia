#include "support/TestSupport.hpp"
#include "../examples/editor/Commands.h"
#include "../examples/editor/Editor.hpp"
#include <composia/ElementAccessibility.hpp>
#include <fstream>
#include <string>

using composia::testing::require;
using composia::testing::throws;
namespace testing = composia::testing;
using namespace editor;

namespace {
std::string file_bytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>{file}, {}};
}
void write_bytes(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// A folder of its own for each scenario, removed with everything the scenario wrote.
struct Folder {
    std::filesystem::path path;
    Folder() {
        GUID id{};
        THROW_IF_FAILED(CoCreateGuid(&id));
        wchar_t name[40]{};
        StringFromGUID2(id, name, 40);
        path = std::filesystem::temp_directory_path() / (std::wstring{L"composia-editor-"} + name);
        std::filesystem::create_directory(path);
    }
    ~Folder() { std::error_code error; std::filesystem::remove_all(path, error); }
};

int documents(const testing::Options&) {
    const auto encoding_of = [](std::string_view bytes) { return detect_encoding(bytes); };
    require(encoding_of("") == Encoding::utf8 && encoding_of("plain") == Encoding::utf8 && encoding_of("Caf\xC3\xA9") == Encoding::utf8,
        "UTF-8 without a mark was not recognized");
    require(encoding_of("\xEF\xBB\xBFx") == Encoding::utf8_bom && encoding_of(std::string_view{"\xFF\xFEx\0", 4}) == Encoding::utf16_le &&
        encoding_of(std::string_view{"\xFE\xFF\0x", 4}) == Encoding::utf16_be, "A byte order mark did not decide the encoding");
    require(encoding_of(std::string_view{"H\0i\0\r\0\n\0", 8}) == Encoding::utf16_le &&
        encoding_of(std::string_view{"\0H\0i\0\r\0\n", 8}) == Encoding::utf16_be, "UTF-16 without a mark was not recognized");
    require(encoding_of("Caf\xE9 au lait") == Encoding::ansi, "Bytes that are not UTF-8 were not read as ANSI");

    const std::wstring text = L"Café 東京 \U0001F642\rSecond line\r\rEnd";
    for (const auto encoding : {Encoding::utf8, Encoding::utf8_bom, Encoding::utf16_le, Encoding::utf16_be}) {
        for (const auto ending : {LineEnding::crlf, LineEnding::lf, LineEnding::cr}) {
            const auto bytes = encode(text, encoding, ending);
            const auto back = decode(bytes);
            require(back.text == text && back.encoding == encoding && back.ending == ending, "A document did not survive a round trip");
            require(encode(back.text, back.encoding, back.ending) == bytes, "Saving an unchanged document changed its bytes");
        }
    }
    require(decode("a\nb\r\nc\rd").text == L"a\rb\rc\rd" && decode("a\nb\r\nc").ending == LineEnding::lf, "Mixed line endings did not follow the first");
    require(decode("one line").ending == LineEnding::crlf, "A single line did not default to CRLF");
    require(throws<std::runtime_error>([] { (void)decode(std::string_view{"a\0b", 3}); }), "Embedded NUL was accepted");
    require(throws<std::runtime_error>([] { (void)decode("\xFF\xFE\x41", Encoding::utf16_le); }), "Half a UTF-16 character was accepted");
    require(throws<std::runtime_error>([] { (void)decode("Caf\xE9", Encoding::utf8); }), "Invalid UTF-8 was accepted when asked for");
    require(throws<std::runtime_error>([] { (void)encode(L"\xD800", Encoding::utf8, LineEnding::lf); }), "Half a surrogate pair was written");
    require(representable(text, Encoding::utf16_be) && representable(L"plain", Encoding::ansi), "Representable text was refused");
    if (GetACP() == 1252) {
        require(!representable(text, Encoding::ansi) && representable(L"Café", Encoding::ansi), "ANSI loss was not noticed");
        require(encode(L"Café", Encoding::ansi, LineEnding::crlf) == "Caf\xE9", "ANSI was not written in the system's code page");
    }

    const Folder folder;
    const auto path = folder.path / L"kept.txt";
    write_bytes(path, "original");
    write_document(path, {L"new\rtext", Encoding::utf8, LineEnding::lf});
    require(file_bytes(path) == "new\ntext", "The file was not replaced");
    THROW_IF_WIN32_BOOL_FALSE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    require(throws<wil::ResultException>([&] { write_document(path, {L"lost"}); }), "A read-only file was replaced");
    THROW_IF_WIN32_BOOL_FALSE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    require(file_bytes(path) == "new\ntext" && std::distance(std::filesystem::directory_iterator{folder.path}, {}) == 1,
        "A failed save touched the file or left a temporary one");
    write_bytes(path, std::string(documentLimit + 1, 'x'));
    require(throws<std::runtime_error>([&] { (void)read_document(path); }), "A file over the limit was opened");
    return 0;
}

std::filesystem::path unique_temp_file() {
    GUID id{};
    THROW_IF_FAILED(CoCreateGuid(&id));
    wchar_t name[40]{};
    StringFromGUID2(id, name, 40);
    return std::filesystem::temp_directory_path() / (std::wstring(name) + L".txt");
}

void pump_messages() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&message);
    }
}

// SetMenu and GetMenuItemCount also succeed when a composition-only HWND has
// nowhere to paint its native menu. Check the actual label pixels in the frame.
bool menu_labels_visible(HWND hwnd) {
    RECT frame{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &frame));
    const wil::unique_hdc_window screen{GetDC(nullptr)};
    const wil::unique_hdc memory{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(screen.get(), frame.right - frame.left, frame.bottom - frame.top)};
    require(memory && bitmap, "Could not allocate the editor frame capture");
    const auto selected = wil::SelectObject(memory.get(), bitmap.get());
    THROW_IF_WIN32_BOOL_FALSE(PrintWindow(hwnd, memory.get(), PW_RENDERFULLCONTENT));
    HMENU menu = GetMenu(hwnd);
    const int itemCount = GetMenuItemCount(menu);
    require(itemCount >= 3, "Expected File, Edit and View menus");
    for (UINT item = 0; item < static_cast<UINT>(itemCount); ++item) {
        RECT bounds{};
        THROW_IF_WIN32_BOOL_FALSE(GetMenuItemRect(hwnd, menu, item, &bounds));
        OffsetRect(&bounds, -frame.left, -frame.top);
        InflateRect(&bounds, -2, -2);
        const auto background = GetPixel(memory.get(), bounds.left, bounds.top);
        require(background != CLR_INVALID, "Menu item is outside the editor frame");
        unsigned ink{};
        for (LONG y = bounds.top; y < bounds.bottom; ++y) {
            for (LONG x = bounds.left; x < bounds.right; ++x) {
                const auto pixel = GetPixel(memory.get(), x, y);
                if (pixel != CLR_INVALID && pixel != background) { ++ink; }
            }
        }
        if (ink < 8) { return false; }
    }
    return true;
}

void check_first_menu_frame(composia::Application& app, HWND hwnd) {
    // The non-client frame is composed asynchronously after ShowWindow. Pump
    // queued paints while waiting, as the standalone editor's message loop does.
    const auto deadline = GetTickCount64() + 3000;
    do {
        pump_messages();
        app.commit();
        if (menu_labels_visible(hwnd)) { return; }
        MsgWaitForMultipleObjectsEx(0, nullptr, 16, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    } while (GetTickCount64() < deadline);
    require(false, "The editor menu label did not paint");
}

void check_document_helpers() {
    const auto empty = editor::count_stats(L"");
    require(empty.lines == 1 && empty.words == 0 && empty.characters == 0, "Empty document stats failed");

    const auto multi = editor::count_stats(L"Hello world\r\nSecond\tline\nThird\rFourth");
    require(multi.lines == 4 && multi.words == 6 && multi.characters == 37, "Multiline stats failed");

    const auto unicode = editor::count_stats(L"Caf\u00E9 \u6771\u4EAC\r  spaced   words  ");
    require(unicode.lines == 2 && unicode.words == 4, "Unicode word counting failed");
}

void check_find_and_replace(editor::Editor& window) {
    auto& field = window.document();
    field.set_text(L"Alpha alpha alphabet Alpha");
    field.select(6, 11);

    window.show_find(false);
    require(window.find_visible() && !window.replace_visible(), "Find bar did not open");
    require(window.find_input().text() == L"alpha", "Find bar did not prefill from selection");
    require(window.find_input().focused(), "Find input did not take focus");

    // Case-insensitive forward search and wrap-around.
    window.set_match_case(false);
    window.set_whole_word(false);
    require(window.find_next(true) && field.selection().start == 12 && field.selection().end == 17, "Find next missed substring match");
    require(window.find_next(true) && field.selection().start == 21 && field.selection().end == 26, "Find next missed final match");
    require(window.find_next(true) && field.selection().start == 0 && field.selection().end == 5, "Find next failed to wrap to top");

    // Backward search and wrap-around.
    require(window.find_next(false) && field.selection().start == 21 && field.selection().end == 26, "Find previous failed to wrap to bottom");
    require(window.find_next(false) && field.selection().start == 12 && field.selection().end == 17, "Find previous missed middle match");
    require(window.find_next(false) && field.selection().start == 6 && field.selection().end == 11, "Find previous missed lowercase match");

    // Case-sensitive + whole-word search.
    window.set_match_case(true);
    window.set_whole_word(true);
    field.select(0, 0);
    require(window.find_next(true) && field.selection().start == 6 && field.selection().end == 11, "Case-sensitive whole-word match failed");
    require(window.find_next(true) && field.selection().start == 6 && field.selection().end == 11, "Whole-word search matched partial word");

    // Replace current match.
    window.show_find(true);
    require(window.replace_visible(), "Replace row did not open");
    window.replace_input().set_text(L"beta");
    require(window.replace_current(), "Replace current failed");
    require(field.text() == L"Alpha beta alphabet Alpha", "Replace current produced unexpected text");

    // Replace all + single-step undo.
    window.set_match_case(false);
    window.set_whole_word(false);
    window.find_input().set_text(L"alpha");
    window.replace_input().set_text(L"omega");
    require(window.replace_all() == std::size_t{3}, "Replace all count mismatch");
    require(field.text() == L"omega beta omegabet omega", "Replace all produced unexpected text");
    require(field.undo() && field.text() == L"Alpha beta alphabet Alpha", "Replace all was not a single undo step");

    // Closing find bar restores focus to document.
    window.hide_find();
    require(!window.find_visible() && !window.replace_visible(), "Find bar did not close");
    require(field.focused(), "Closing find bar did not return focus to document");
    field.mark_saved();
}

void check_caret_zoom_and_recent(editor::Editor& window) {
    auto& field = window.document();
    field.set_text(L"First line\rSecond line\rThird");
    window.focus_element(field);
    field.select(11, 11);
    SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
    SendMessageW(window.hwnd(), WM_KEYUP, VK_RIGHT, 0xc0000001);
    SendMessageW(window.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
    SendMessageW(window.hwnd(), WM_KEYUP, VK_RIGHT, 0xc0000001);
    const auto caret = window.caret_location();
    require(caret.line == 2 && caret.column == 3 && caret.selected == 0, "Caret line/column did not track arrow navigation");

    field.select(11, 17);
    SendMessageW(window.hwnd(), WM_KEYUP, VK_SHIFT, 0xc0000001);
    require(window.caret_location().selected == 6, "Selection length did not update");

    window.refresh_word_count();
    require(window.word_count() == std::size_t{5} && window.line_count() >= std::size_t{3} &&
        window.character_count() == field.text().size(),
        "Document statistics did not match content");

    // Zoom commands and clamping, verifying layout remains intact at extreme zoom.
    require(window.zoom_percent() == 100, "Initial zoom must be 100%");
    SendMessageW(window.hwnd(), WM_COMMAND, VIEW_ZOOM_IN, 0);
    require(window.zoom_percent() == 110 && field.options().fontSize > 16.0f, "Zoom in did not scale font size");
    SendMessageW(window.hwnd(), WM_COMMAND, VIEW_ZOOM_OUT, 0);
    require(window.zoom_percent() == 100, "Zoom out did not restore 100%");
    window.set_zoom(500);
    require(window.zoom_percent() == 250, "Zoom upper clamp failed");
    window.elements().update_layout();
    require(field.bounds().width > 0.0f && field.bounds().height > 100.0f && field.bounds().y > 0.0f,
        "Document layout collapsed at maximum zoom");
    window.set_zoom(10);
    require(window.zoom_percent() == 50, "Zoom lower clamp failed");
    SendMessageW(window.hwnd(), WM_COMMAND, VIEW_ZOOM_RESET, 0);
    require(window.zoom_percent() == 100, "Reset zoom failed");
    field.mark_saved();

    // Recent files MRU ordering, deduplication, menu reopening, and clear.
    const auto first = unique_temp_file();
    const auto second = unique_temp_file();
    const auto cleanup = wil::scope_exit([&] {
        DeleteFileW(first.c_str());
        DeleteFileW(second.c_str());
    });
    std::ofstream(first, std::ios::binary) << "One";
    std::ofstream(second, std::ios::binary) << "Two";

    SendMessageW(window.hwnd(), WM_COMMAND, FILE_RECENT_CLEAR, 0);
    require(window.recent_files().empty(), "Clear recent did not empty list");
    window.open(first);
    window.open(second);
    window.open(first);
    require(window.recent_files().size() == 2 && window.recent_files()[0] == first.lexically_normal() &&
        window.recent_files()[1] == second.lexically_normal(), "Recent files MRU deduplication failed");

    SendMessageW(window.hwnd(), WM_COMMAND, FILE_RECENT_FIRST + 1, 0);
    require(field.text() == L"Two" && window.recent_files()[0] == second.lexically_normal(),
        "Opening from recent menu did not load or promote file");
    SendMessageW(window.hwnd(), WM_COMMAND, FILE_RECENT_CLEAR, 0);
    require(window.recent_files().empty(), "Clear recent failed after opens");
}
}

int main(int argc, char** argv) {
    return composia::testing::run(argc, argv, {{"documents", documents}, {"document", [](const auto& options) {
        composia::testing::reset_keyboard();
        check_document_helpers();

        const auto path = unique_temp_file();
        const auto cleanup = wil::scope_exit([&] { DeleteFileW(path.c_str()); });
        const std::string original = "\xef\xbb\xbf" "Café 東京\nSecond line\n";
        std::ofstream(path, std::ios::binary) << original;
        composia::Application app{options.warp};
        {
            editor::Editor window{app};
            window.open(path);
            window.show(SW_SHOWNOACTIVATE);
            UpdateWindow(window.hwnd());
            require(GetMenuItemCount(GetMenu(window.hwnd())) == 3, "File, Edit and View menus must be attached");
            check_first_menu_frame(app, window.hwnd());

            auto& field = window.document();
            require(field.text() == L"Café 東京\rSecond line\r", "UTF-8 import or newline handling failed");
            require(window.word_count() == std::size_t{4}, "Initial word count failed");

            // UI Automation exposure of the retained editor tree.
            SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
            require(!!composia::automation_peer(field), "Document editor must expose a UIA peer");

            window.focus_element(field);
            SendMessageW(window.hwnd(), WM_CHAR, L'!', 1);
            pump_messages();
            wchar_t title[128]{};
            GetWindowTextW(window.hwnd(), title, 128);
            require(title[0] == L'*', "Typing must mark the document modified");

            SendMessageW(window.hwnd(), WM_COMMAND, FILE_SAVE, 0);
            std::ifstream saved(path, std::ios::binary);
            std::string bytes{std::istreambuf_iterator<char>{saved}, {}};
            require(bytes == original.substr(0, 3) + "!" + original.substr(3), "Save must retain BOM, Unicode and LF");
            saved.close();
            GetWindowTextW(window.hwnd(), title, 128);
            require(title[0] != L'*', "Successful save must clear the modified flag");

            SendMessageW(window.hwnd(), WM_COMMAND, FILE_NEW, 0);
            require(field.text().empty() && window.character_count() == std::size_t{0} &&
                window.word_count() == std::size_t{0},
                "New must clear the document and stats");

            const auto recentBeforeInvalid = window.recent_files().size();
            {
                std::ofstream nulFile(path, std::ios::binary);
                nulFile.write("a\0b", 3);
            }
            require(composia::testing::throws<std::runtime_error>([&] { window.open(path); }), "Embedded NUL accepted");
            require(field.text().empty() && window.recent_files().size() == recentBeforeInvalid,
                "A failed open changed the document or recent list");
            std::ofstream(path, std::ios::binary) << "Caf\xe9";
            window.open(path);
            require(field.text().starts_with(L"Caf") && field.text().size() == 4, "A file that is not UTF-8 did not open as ANSI");

            check_find_and_replace(window);
            check_caret_zoom_and_recent(window);

            std::ofstream(path, std::ios::binary) << "Draft";
            window.open(path);
            PostMessageW(window.hwnd(), WM_CHAR, L'A', 1);
            PostMessageW(window.hwnd(), WM_COMMAND, FILE_SAVE, 0);
            PostQuitMessage(0);
            require(app.run() == 0 && editor::read_document(path).text == L"ADraft",
                "A character routed through the application loop did not reach the saved file");
            field.replace_selection(L" new words");
            pump_messages();
            const auto words = window.word_count();
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
            window.refresh_word_count();
            require(window.word_count() == words, "A pending word count updated a closed window");
            window.rethrow_callback_error();
        }
        app.close();
        return 0;
    }}});
}
