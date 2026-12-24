#include "support/TestSupport.hpp"
#include "Editor.hpp"
#include <spellcheck.h>
#include <fstream>
#include <string>

using namespace composia;
using namespace editor;
using testing::require;
using testing::throws;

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

int storage(const testing::Options&) {
    Settings settings;
    settings.theme = ThemeChoice::dark;
    settings.font = L"Cascadia Mono";
    settings.fontSize = 14;
    settings.italic = true;
    settings.wordWrap = settings.keepRecent = false;
    settings.find = {true, false, false};
    const std::vector<std::filesystem::path> recent{L"C:\\Notes\\caf\u00E9 list.txt", L"D:\\b.md"};
    Settings back;
    std::vector<std::filesystem::path> files;
    read_settings(write_settings(settings, recent), back, files);
    require(back == settings && files == recent, "Settings did not survive a round trip");
    back = {};
    read_settings("theme 9\nfont-size -5\nfont-size many\nword-wrap\nfuture-setting 3\r\n\nitalic 1\nbold", back, files);
    require(back.theme == ThemeChoice::dark && back.fontSize == 6 && back.wordWrap && back.italic && !back.bold && files.empty(),
        "A damaged settings file was not read as far as it goes");

    const Folder folder;
    {
        Store store{folder.path / L"kept"};
        require(!store.read(L"one"), "A missing file had contents");
        for (int i = 0; i < 500; ++i) { store.write(L"one", std::to_string(i)); }
        store.write(L"two", "gone soon");
        store.remove(L"two");
        store.flush();
        require(store.read(L"one") == "499" && !store.read(L"two"), "The last write did not win");
        store.write(L"three", "on the way out");
    }
    require(file_bytes(folder.path / L"kept" / L"three") == "on the way out", "Closing the store dropped a write");
    return 0;
}

int printing(const testing::Options&) {
    const SYSTEMTIME time{2026, 12, 4, 24, 6, 14, 0, 0};
    auto text = running_text(L"&f&lleft&rPage &p && more &x", L"notes.txt", 7, time);
    require(text.center == L"notes.txt" && text.left == L"left" && text.right == L"Page 7 & more &x", "The header codes were read wrongly");
    text = running_text(L"&d&r&t", {}, 1, time);
    require(text.center.find(L"24") != text.center.npos && text.right.find(L"14") != text.right.npos, "The date or time is missing");

    // A sheet of paper in memory, at 100 dots to the inch, read back as pixels.
    const wil::unique_hdc device{CreateCompatibleDC(nullptr)};
    const int dotsX = GetDeviceCaps(device.get(), LOGPIXELSX), dotsY = GetDeviceCaps(device.get(), LOGPIXELSY);
    const int width = dotsX * 17 / 2, height = dotsY * 11;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    std::uint32_t* pixels{};
    const wil::unique_hbitmap bitmap{CreateDIBSection(device.get(), &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0)};
    require(bitmap && pixels, "Could not make a sheet");
    const auto selected = wil::SelectObject(device.get(), bitmap.get());
    const auto ink = [&](int top, int bottom, int left, int right) {
        GdiFlush();
        int count{};
        for (int y = top; y < bottom; ++y) { for (int x = left; x < right; ++x) { count += (pixels[y * width + x] & 0xFFFFFF) < 0x808080; } }
        return count;
    };
    const auto blank = [&] { PatBlt(device.get(), 0, 0, width, height, WHITENESS); };

    PrintJob job{L"list.txt", {}, {L"Consolas", 11}, {}};
    for (int i = 1; i <= 150; ++i) { job.text += L"Line " + std::to_wstring(i) + L"\r"; }
    const Sheet sheet;
    Paginator pages{device.get(), job, sheet};
    require(pages.pages() >= 3 && pages.pages() <= 4, "150 lines did not take three or four pages");
    const int inchX = dotsX, inchY = dotsY;
    blank();
    pages.draw(1);
    require(ink(inchY, height - inchY, inchX / 2, width - inchX / 2) > 500, "The first page has no text");
    require(ink(inchY / 4, inchY - 4, inchX, width - inchX) > 20 && ink(height - inchY + 4, height - inchY / 4, inchX, width - inchX) > 20,
        "The header or footer is missing");
    require(ink(0, height, 0, inchX / 2) == 0 && ink(0, height, width - inchX / 2, width) == 0, "Text ran into the margins");
    blank();
    pages.draw(pages.pages());
    require(ink(inchY, inchY * 2, inchX / 2, width - inchX / 2) > 20 && ink(height - 3 * inchY, height - 2 * inchY, inchX / 2, width - inchX / 2) == 0,
        "The last page is empty or full");

    require(Paginator(device.get(), {L"empty", {}, {}, {}}, sheet).pages() == 1, "An empty document did not take one page");
    job.setup.margins = {4100, 1000, 4100, 1000};
    require(throws<std::runtime_error>([&] { Paginator(device.get(), job, sheet); }), "Margins wider than the paper were accepted");
    return 0;
}

// Dialogs that answer from a script and remember what they were asked.
struct Script {
    std::vector<Answer> answers;
    std::vector<std::wstring> asked, reported;
    std::vector<SaveChoice> saves;
    std::vector<PrintJob> printed;
    OpenChoice opens;
    Dialogs dialogs() {
        return {[this](HWND, const Question& question) {
                    asked.push_back(question.title);
                    require(!answers.empty(), "An unexpected question was asked");
                    const auto answer = answers.front();
                    answers.erase(answers.begin());
                    return answer;
                },
                [this](HWND, const std::wstring& message) { reported.push_back(message); },
                [this](HWND, const std::filesystem::path&) { return opens; },
                [this](HWND, const std::filesystem::path&, std::wstring_view, Encoding) {
                    require(!saves.empty(), "An unexpected Save as dialog opened");
                    const auto choice = saves.front();
                    saves.erase(saves.begin());
                    return choice;
                },
                [](HWND, PageSetup& setup) { setup.landscape = true; return true; },
                [this](HWND, PrintJob job, std::function<void(std::wstring)>) { printed.push_back(std::move(job)); return std::jthread{}; }};
    }
};

// Unlike settle(), this delivers timers and paints.
void run_for(Application& app, std::chrono::milliseconds time) {
    Timer done{app, [] { PostQuitMessage(0); }};
    done.start(time);
    app.run();
}

// Runs the message loop until what is queued now, and what that queues, has been handled.
void settle(Application& app) {
    for (int i = 0; i < 3; ++i) {
        require(app.post([] { PostQuitMessage(0); }), "Could not queue a stop");
        app.run();
    }
}

enum Keys : unsigned { none = 0, control = 1, shift = 2, alt = 4 };
// Key previews run only for messages that come through Application::run.
void press(Application& app, HWND window, unsigned key, unsigned modifiers = none) {
    BYTE keys[256]{};
    if (modifiers & control) { keys[VK_CONTROL] = keys[VK_LCONTROL] = 0x80; }
    if (modifiers & shift) { keys[VK_SHIFT] = keys[VK_LSHIFT] = 0x80; }
    if (modifiers & alt) { keys[VK_MENU] = keys[VK_LMENU] = 0x80; }
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys));
    PostMessageW(window, modifiers & alt ? WM_SYSKEYDOWN : WM_KEYDOWN, key, 1);
    PostMessageW(window, modifiers & alt ? WM_SYSKEYUP : WM_KEYUP, key, 0xC0000001);
    settle(app);
    testing::reset_keyboard();
}
void type(Application& app, HWND window, std::wstring_view text) {
    for (const wchar_t c : text) { PostMessageW(window, WM_CHAR, c, 1); }
    settle(app);
}

std::wstring title(HWND window) {
    wchar_t text[256]{};
    GetWindowTextW(window, text, 256);
    return text;
}

int tabs(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        const Folder folder;
        const auto first = folder.path / L"first.txt", second = folder.path / L"second.txt", third = folder.path / L"third.txt";
        const std::string original = "\xEF\xBB\xBF" "Caf\xC3\xA9 \xE6\x9D\xB1\xE4\xBA\xAC\nSecond line\n";
        write_bytes(first, original);
        write_bytes(second, "Two\r\n");
        Script script;
        Workspace workspace{app, script.dialogs()};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        settle(app);
        const auto hwnd = window.hwnd();
        require(window.pages().size() == 1 && title(hwnd) == L"Untitled - Composia Editor", "A window did not start with one empty tab");

        // Files.
        workspace.open(window, first);
        require(window.pages().size() == 1 && window.document().text() == L"Café 東京\rSecond line\r", "A file did not take the empty tab");
        require(window.status(4).text() == L"Unix (LF)" && window.status(5).text() == L"UTF-8 with BOM", "The status bar missed the file's format");
        workspace.open(window, second);
        workspace.open(window, first);
        require(window.pages().size() == 2 && window.page().path == first, "Opening an open file did not show its tab");
        require(workspace.recent().size() == 2 && workspace.recent().front() == second, "The recent files are out of order");
        require(window.document().focused(), "Switching tabs lost the keyboard");

        // A diary gets the time each time it opens, and is not saved until asked.
        const auto diary = folder.path / L"diary.txt";
        write_bytes(diary, ".LOG\r\nFirst entry");
        workspace.open(window, diary);
        const auto dated = window.document().text();
        require(dated.starts_with(L".LOG\rFirst entry\r") && dated.size() > 24 && dated.ends_with(L"\r") && window.page().modified() &&
            window.document().selection().start == static_cast<long>(dated.size()) && file_bytes(diary) == ".LOG\r\nFirst entry",
            "Opening a diary did not add the time");
        script.answers = {Answer::no};
        window.close(window.page());
        script.asked.clear();
        workspace.open(window, first);

        // The unsaved mark follows the text, back to the saved state too.
        type(app, hwnd, L"!");
        require(window.page().modified() && window.page().tab->modified() && title(hwnd).starts_with(L"*first.txt"), "Typing did not mark the tab");
        press(app, hwnd, 'Z', control);
        window.document().undo();
        settle(app);
        require(!window.page().modified() && !window.page().tab->modified() && title(hwnd) == L"first.txt - Composia Editor",
            "Undoing back to the saved text left the tab marked");
        type(app, hwnd, L"!");
        press(app, hwnd, 'S', control);
        require(file_bytes(first) == original.substr(0, 3) + "!" + original.substr(3) && !window.page().modified(),
            "Saving did not keep the mark, the Unicode text or the line endings");

        // Another program's change is not overwritten without asking.
        type(app, hwnd, L"?");
        write_bytes(first, "changed elsewhere");
        std::filesystem::last_write_time(first, std::filesystem::file_time_type::clock::now() + std::chrono::seconds{5});
        script.answers = {Answer::cancel};
        window.run(Command::save);
        require(script.asked.size() == 1 && file_bytes(first) == "changed elsewhere", "Saving replaced another program's change");
        script.answers = {Answer::yes};
        window.run(Command::save);
        require(file_bytes(first).ends_with("Second line\n"), "Save anyway did not save");

        // Save as, with an encoding that cannot hold the text.
        script.saves = {{third, Encoding::ansi}};
        if (GetACP() == 1252) { script.answers = {Answer::yes}; }
        window.run(Command::saveAs);
        require(window.page().path == third && title(hwnd).starts_with(L"third.txt"), "Save as did not move to the new file");
        if (GetACP() == 1252) { require(window.page().encoding == Encoding::utf8 && read_document(third).text == window.document().text(), "Save as lost characters"); }

        // Closing asks, and Cancel keeps everything.
        script.asked.clear();
        press(app, hwnd, 'N', control);
        require(window.pages().size() == 3 && window.document().text().empty(), "Ctrl+N did not add a tab");
        type(app, hwnd, L"Shopping list");
        require(window.page().tab->title() == L"Shopping list", "An unsaved tab was not named after its text");
        script.answers = {Answer::cancel};
        press(app, hwnd, 'W', control);
        require(window.pages().size() == 3 && script.asked.size() == 1, "Cancel did not keep the tab");
        script.answers = {Answer::no};
        press(app, hwnd, 'W', control);
        require(window.pages().size() == 2, "Don't save did not close the tab");
        press(app, hwnd, 'T', control | shift);
        require(window.pages().size() == 3 && window.document().text() == L"Shopping list" && window.page().modified(),
            "Reopening a closed tab lost its unsaved text");

        // Keyboard order: third, Shopping list, second.
        require(window.pages()[0]->path == third && &window.page() == window.pages()[1].get(), "A new tab did not follow the active one");
        press(app, hwnd, VK_TAB, control);
        require(&window.page() == window.pages()[2].get(), "Ctrl+Tab did not reach the next tab");
        press(app, hwnd, VK_TAB, control);
        require(&window.page() == window.pages()[0].get(), "Ctrl+Tab did not wrap");
        press(app, hwnd, VK_TAB, control | shift);
        require(&window.page() == window.pages()[2].get(), "Ctrl+Shift+Tab did not go back");
        press(app, hwnd, '2', control);
        require(&window.page() == window.pages()[1].get() && window.document().text() == L"Shopping list", "Ctrl+2 did not show the second tab");

        // Drag the second tab to the front, in the pixels Windows sends.
        window.elements().update_layout();
        const auto point = [&](float x, float y) { return MAKELPARAM(std::lround(x * window.scale()), std::lround(y * window.scale())); };
        const auto centre = [&](std::size_t i) { const auto b = window.pages()[i]->tab->viewport_bounds(); return layout::Point{b.x + b.width / 2, b.y + b.height / 2}; };
        auto from = centre(1);
        const auto to = centre(0);
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point(from.x, from.y));
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, point(from.x - 20, from.y));
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, point(to.x - 10, to.y));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, point(to.x - 10, to.y));
        window.rethrow_callback_error();
        require(window.pages()[0]->tab->title() == L"Shopping list" && window.title_bar().tabs()[0] == window.pages()[0]->tab &&
            window.pages()[1]->path == third, "Dragging a tab did not reorder the pages with it");
        // Capture lost in the middle of a drag puts the tab back.
        from = centre(0);
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point(from.x, from.y));
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, point(from.x + 600, from.y));
        SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
        window.rethrow_callback_error();
        require(window.title_bar().tabs()[0] == window.pages()[0]->tab && window.pages()[0]->tab->title() == L"Shopping list",
            "A cancelled drag left the tabs out of order");

        // The free part of the bar belongs to Windows, the tabs and buttons do not.
        RECT box{};
        GetWindowRect(hwnd, &box);
        const auto hit = [&](float x, float y) {
            POINT at{std::lround(x * window.scale()), std::lround(y * window.scale())};
            ClientToScreen(hwnd, &at);
            return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(at.x, at.y));
        };
        const auto width = window.client_bounds().width;
        require(hit(centre(0).x, 20) == HTCLIENT && hit(width - 160, 20) == HTCAPTION && hit(width - 70, 20) == HTMAXBUTTON &&
            hit(width / 2, 200) == HTCLIENT, "The title bar gave the wrong parts to Windows");

        // A page takes its undo history to another window and back.
        auto& moving = window.page();
        auto& other = workspace.add_window(true);
        other.adopt(window.take(moving), 0);
        other.show(SW_SHOWNOACTIVATE);
        settle(app);
        require(other.pages().size() == 1 && window.pages().size() == 2 && other.document().text() == L"Shopping list" &&
            other.document().undo() && other.document().text().empty(), "A tab lost its document or history between windows");
        other.document().redo();
        settle(app);
        window.adopt(other.take(moving), 1);
        settle(app);
        require(workspace.windows().size() == 1 && window.pages().size() == 3 && &window.page() == &moving, "Giving up its last tab did not close a window");
        window.take(moving)->field->mark_saved();

        window.run(Command::closeOthers);
        require(window.pages().size() == 1, "Close other tabs left some open");
        script.reported.clear();
        write_bytes(second, std::string_view{"a\0b", 3});
        script.opens = {{second}, {}};
        window.run(Command::open);
        require(script.reported.size() == 1 && window.pages().size() == 1, "A file that is not text was not refused with a message");
        window.document().replace_selection(L"unsaved");
        script.answers = {Answer::cancel};
        window.run(Command::exit);
        require(window.hwnd() != nullptr, "Cancel did not stop Exit");
        script.answers = {Answer::no};
        window.run(Command::exit);
        settle(app);
        require(std::ranges::none_of(workspace.windows(), [](const auto& w) { return w->hwnd() != nullptr; }), "Exit left a window behind");
    }
    app.close();
    return 0;
}

int search(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        Script script;
        Workspace workspace{app, script.dialogs()};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        auto& field = window.document();
        const auto hwnd = window.hwnd();
        const auto at = [&](long start, long end) { return field.selection().start == start && field.selection().end == end; };
        field.set_text(L"Alpha alpha alphabet Alpha");
        field.select(6, 11);
        settle(app);
        press(app, hwnd, 'F', control);
        require(window.find_bar() && !window.find_bar()->replacing() && window.find_bar()->query().focused() &&
            window.find_bar()->query().text() == L"alpha", "Ctrl+F did not open with the selection");
        press(app, hwnd, VK_RETURN);
        require(at(12, 17) && window.find_bar()->query().focused(), "Enter did not find the next match or lost the field");
        press(app, hwnd, VK_F3);
        require(at(21, 26), "F3 did not find the last match");
        press(app, hwnd, VK_F3);
        require(at(0, 5) && window.find_bar()->message() == L"From the top", "The search did not wrap");
        press(app, hwnd, VK_F3, shift);
        require(at(21, 26), "Shift+F3 did not wrap back");
        workspace.settings.find.wrapAround = false;
        require(!window.find(true) && at(21, 26) && window.find_bar()->message() == L"No results", "The search wrapped with wrap around off");
        workspace.settings.find = {true, true, true};
        field.select(0, 0);
        require(window.find(true) && at(6, 11) && window.find(true) && at(6, 11), "Match case or whole word was ignored");

        press(app, hwnd, 'H', control);
        require(window.find_bar()->replacing(), "Ctrl+H did not show the replacement");
        window.find_bar()->replacement().set_text(L"beta");
        require(window.replace() && field.text() == L"Alpha beta alphabet Alpha", "Replace changed the wrong text");
        workspace.settings.find = {};
        window.find_bar()->query().set_text(L"alpha");
        window.find_bar()->replacement().set_text(L"alphalpha");
        require(window.replace_all() == 3 && field.text() == L"alphalpha beta alphalphabet alphalpha", "Replace all missed a match or matched its own text");
        require(field.undo() && field.text() == L"Alpha beta alphabet Alpha", "Replace all took more than one undo");
        press(app, hwnd, VK_ESCAPE);
        require(!window.find_bar() && field.focused(), "Escape did not return to the document");

        // A match that would sit under the card scrolls clear of it.
        std::wstring many;
        for (int i = 0; i < 200; ++i) { many += L"filler\r"; }
        field.set_text(many + L"target\r" + many);
        field.select(0, 0);
        press(app, hwnd, 'F', control);
        window.find_bar()->query().set_text(L"target");
        POINT scrolled{0, 100000};
        field.send(EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scrolled));
        field.select(static_cast<long>(length_of(field)), static_cast<long>(length_of(field)));
        settle(app);
        require(window.find(false), "The match was not found");
        settle(app);
        POINTL top{};
        field.send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&top), field.selection().start);
        require(static_cast<float>(top.y) >= window.find_bar()->height() && static_cast<float>(top.y) < field.bounds().height,
            "The find bar covered the match");
        press(app, hwnd, VK_ESCAPE);

        // Lines are counted as Notepad does, not as they happen to wrap.
        const std::wstring longLine(400, L'x');
        field.set_text(longLine + L"\rSecond\rThird");
        settle(app);
        require(field.send(EM_GETLINECOUNT) > 3, "The long line did not wrap in the window");
        require(window.go_to(3) && window.position().line == 3 && window.position().column == 1, "Go to counted wrapped lines");
        require(!window.go_to(4) && !window.go_to(0) && window.position().line == 3, "Go to accepted a line that is not there");
        press(app, hwnd, 'G', control);
        require(window.go_to_bar() && window.go_to_bar()->line().text() == L"3", "Ctrl+G did not start from the current line");
        window.go_to_bar()->line().set_text(L"9");
        press(app, hwnd, VK_RETURN);
        require(window.go_to_bar() && window.go_to_bar()->message() == L"No such line", "An impossible line closed the bar");
        window.go_to_bar()->line().set_text(L"2");
        press(app, hwnd, VK_RETURN);
        require(!window.go_to_bar() && window.position().line == 2 && field.focused(), "Go to did not move the caret");
        field.select(401, 404);
        settle(app);
        require(window.status(0).text() == L"Ln 2, Col 4" && window.status(1).text() == L"3 of 413 characters", "The status bar miscounted a selection");

        // Zoom and wrap keep the document in place.
        window.set_zoom(5000);
        require(window.zoom() == 500 && window.status(3).text() == L"500%", "Zoom passed its limit");
        window.set_zoom(1);
        require(window.zoom() == 10, "Zoom fell below its limit");
        press(app, hwnd, '0', control);
        require(window.zoom() == 100, "Ctrl+0 did not restore the zoom");
        window.elements().update_layout();
        require(field.bounds().height > 200 && field.bounds().width == window.client_bounds().width, "Zooming resized the document area");
        window.run(Command::wordWrap);
        settle(app);
        require(!field.options().wordWrap && field.send(EM_GETLINECOUNT) == 3, "Word wrap did not turn off");
        window.run(Command::statusBar);
        settle(app);
        require(!workspace.settings.statusBar && field.bounds().height > 500, "The document did not take the status bar's space");
        field.set_text({});
        press(app, hwnd, VK_F5);
        require(field.text().size() > 8 && field.text().find(L' ') != field.text().npos, "F5 did not insert the time and date");
        field.mark_saved();
        DestroyWindow(hwnd);
        settle(app);
    }
    app.close();
    return 0;
}

int settings(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    const Folder folder;
    const auto file = folder.path / L"note.txt";
    write_bytes(file, "A note");
    {
        Script script;
        Workspace workspace{app, script.dialogs(), folder.path / L"state"};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        workspace.open(window, file);
        settle(app);
        const auto hwnd = window.hwnd();
        window.show_settings(true);
        settle(app);
        require(window.settings_page() && !window.document().focused(), "The settings page did not open");
        auto& page = *window.settings_page();
        press(app, hwnd, VK_F5);
        press(app, hwnd, 'S', control);
        require(window.document().text() == L"A note", "A shortcut edited the document behind the page");

        require(page.theme().select(1), "The theme could not be chosen");
        const auto& items = page.font().popup().items();
        std::size_t row{};
        while (row < items.count && items.label(row) != L"Courier New") { ++row; }
        require(row < items.count, "Courier New is not among the fonts");
        page.font().set_selected(row);
        window.focus_element(page.toggle(&Settings::wordWrap));
        press(app, hwnd, VK_SPACE);
        window.focus_element(page.toggle(&Settings::keepRecent));
        press(app, hwnd, VK_SPACE);
        require(workspace.settings.theme == ThemeChoice::light && !workspace.settings.wordWrap && !workspace.settings.keepRecent &&
            workspace.recent().empty(), "The page's controls did not reach the settings");
        page.font_size().set_selected(12);
        workspace.settings.font = L"Courier New";
        workspace.settings.fontSize = 24;
        workspace.apply();
        require(window.document().options().fontFamily == L"Courier New" && window.document().options().fontSize == 32 &&
            !window.document().options().wordWrap, "The document did not follow the settings");
        for (int i = 0; i < 40 && window.elements().focused(); ++i) { press(app, hwnd, VK_TAB); }
        window.invalidate();
        UpdateWindow(hwnd);
        window.rethrow_callback_error();
        press(app, hwnd, VK_ESCAPE);
        require(!window.settings_page() && window.document().focused(), "Escape did not return to the document");
        // Another window can change a setting meanwhile.
        workspace.settings.theme = ThemeChoice::dark;
        workspace.apply();
        window.show_settings(true);
        require(window.settings_page()->theme().selected() == 2 && window.settings_page()->theme().select(1), "The page missed a change from while it was closed");
        press(app, hwnd, 'N', control);
        require(!window.settings_page() && window.pages().size() == 2, "A new tab stayed behind the page");
        DestroyWindow(hwnd);
        settle(app);
    }
    {
        Workspace workspace{app, Script{}.dialogs(), folder.path / L"state"};
        require(workspace.settings.theme == ThemeChoice::light && workspace.settings.font == L"Courier New" && workspace.settings.fontSize == 24 &&
            !workspace.settings.wordWrap, "The settings did not outlive the program");
    }
    app.close();
    return 0;
}

int session(const testing::Options& options) {
    testing::reset_keyboard();
    // The format first: a round trip, and what survives a damaged file.
    Session kept{{{10, 20, 800, 600, true, 1, {{7, L"C:\\a b\\café.txt", Encoding::ansi, LineEnding::lf, 3, 9, false, 12345},
        {9, {}, Encoding::utf16_be, LineEnding::cr, 0, 0, true, 0}}}}};
    require(read_session(write_session(kept)) == kept, "A session did not survive a round trip");
    require(read_session("tab 1 3 0 0 0 1 0\nwindow 0 0\nnonsense\ntab x\ntab 5 99 7 -4 z 1 0\nwindow 1 1 1 1 0 0").windows.size() == 1,
        "A damaged session was not read as far as it goes");

    Application app{options.warp};
    const Folder folder;
    const auto state = folder.path / L"state", file = folder.path / L"kept.txt", other = folder.path / L"other.txt";
    write_bytes(file, "On disk\nline two\n");
    write_bytes(other, "Other");
    Script script;
    {
        Workspace workspace{app, script.dialogs(), state};
        require(!workspace.restore(), "An empty folder restored a session");
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        workspace.open(window, file);
        settle(app);
        type(app, window.hwnd(), L"Unsaved. ");
        window.add_page();
        window.document().replace_selection(L"Never saved \U0001F642\rsecond");
        window.document().select(2, 5);
        workspace.open(window, other);
        settle(app);
        window.activate(*window.pages()[1]);
        settle(app);
        // A crash: what the pause saved is all there is. Read it as another run would.
        workspace.save_session();
        settle(app);
        // Closing the last window asks nothing, because the session keeps the text.
        PostMessageW(window.hwnd(), WM_CLOSE, 0, 0);
        settle(app);
        require(workspace.windows().empty() && script.asked.empty(), "Closing asked about text the session keeps");
        require(file_bytes(file) == "On disk\nline two\n", "Closing wrote unsaved text to the file");
    }
    {
        Workspace workspace{app, script.dialogs(), state};
        require(workspace.restore() && workspace.windows().size() == 1, "The session did not come back");
        auto& window = *workspace.windows()[0];
        settle(app);
        require(window.pages().size() == 3 && &window.page() == window.pages()[1].get(), "The tabs or the active one were lost");
        auto& first = *window.pages()[0];
        require(first.path == file && first.modified() && first.field->text() == L"Unsaved. On disk\rline two\r" && first.ending == LineEnding::lf,
            "Unsaved changes to a file were lost");
        require(window.document().text() == L"Never saved \U0001F642\rsecond" && window.page().modified() &&
            window.document().selection().start == 2 && window.document().selection().end == 5, "A document never saved was lost");
        require(!window.pages()[2]->modified() && window.pages()[2]->field->text() == L"Other", "A saved file came back changed");
        window.save(first, false);
        require(script.asked.empty() && file_bytes(file) == "Unsaved. On disk\nline two\n" && !first.modified(), "Saving a restored tab failed");

        // A file that changed while the editor was closed is not overwritten silently.
        window.pages()[2]->field->replace_selection(L"!");
        settle(app);
        workspace.exit();
        settle(app);
        std::filesystem::last_write_time(other, std::filesystem::file_time_type::clock::now() + std::chrono::seconds{9});
    }
    {
        Workspace workspace{app, script.dialogs(), state};
        require(workspace.restore(), "The session did not come back twice");
        auto& window = *workspace.windows()[0];
        settle(app);
        script.answers = {Answer::cancel};
        require(!window.save(*window.pages()[2], false) && script.asked.size() == 1, "A change made between runs was overwritten without asking");

        // Files handed over by a second start.
        std::wstring list = (folder.path / L"third.txt").wstring() + L'\0' + file.wstring() + L'\0';
        write_bytes(folder.path / L"third.txt", "Third");
        COPYDATASTRUCT data{Editor::handOver, static_cast<DWORD>(list.size() * sizeof(wchar_t)), list.data()};
        require(SendMessageW(window.hwnd(), WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data)) == TRUE, "The files were not taken");
        settle(app);
        require(window.pages().size() == 4 && window.page().path == file, "A second start did not open its files");

        // With the session off, closing asks again and nothing stays behind.
        workspace.settings.restoreSession = false;
        workspace.apply();
        script.asked.clear();
        script.answers = {Answer::no, Answer::no};
        PostMessageW(window.hwnd(), WM_CLOSE, 0, 0);
        settle(app);
        require(workspace.windows().empty() && script.asked.size() == 2, "Closing did not ask with the session off");
    }
    {
        Workspace workspace{app, script.dialogs(), state};
        require(!workspace.restore(), "A session was kept after it was turned off");
        std::vector<std::wstring> left;
        for (const auto& entry : std::filesystem::directory_iterator{state}) { left.push_back(entry.path().filename().wstring()); }
        require(left.size() <= 2 && std::ranges::none_of(left, [](const auto& name) { return iswdigit(name[0]); }), "Unsaved text stayed on disk");
    }
    app.close();
    return 0;
}

int menus(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        Script script;
        Workspace workspace{app, script.dialogs()};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        settle(app);
        const auto hwnd = window.hwnd();
        const auto popup = [&](std::wstring_view name) { return FindWindowExW(nullptr, nullptr, nullptr, std::wstring{name}.c_str()); };
        const auto find = [&](const std::vector<MenuEntry>& entries, Command command) -> const MenuEntry& {
            const auto found = std::ranges::find(entries, static_cast<unsigned>(command), &MenuEntry::id);
            require(found != entries.end(), "A command is missing from its menu");
            return *found;
        };
        require(!find(window.menu_entries(1), Command::undo).enabled && !find(window.menu_entries(1), Command::cut).enabled &&
            find(window.menu_entries(0), Command::save).keys == L"Ctrl+S", "The menus do not reflect an empty document");
        // No two commands of a menu may share an access key.
        for (std::size_t menu = 0; menu < 3; ++menu) {
            std::wstring seen;
            for (const auto& item : window.menu_entries(menu)) {
                const auto key = access_key(item.label);
                require(item.label.empty() || (key && seen.find(key) == seen.npos), "Two menu commands share an access key");
                seen += key;
            }
        }

        SendMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, L'f');
        settle(app);
        require(window.menu().is_open() && popup(L"File"), "Alt+F did not open the File menu");
        press(app, popup(L"File"), VK_RIGHT);
        require(window.menu().is_open() && popup(L"Edit"), "Right did not move to the Edit menu");
        press(app, popup(L"Edit"), VK_RIGHT);
        const auto view = popup(L"View");
        require(view != nullptr, "Right did not reach the View menu");
        press(app, view, VK_RIGHT);
        require(window.menu().submenu() && popup(L"Zoom"), "Right did not open the Zoom submenu");
        press(app, popup(L"Zoom"), VK_LEFT);
        require(!window.menu().submenu() && window.menu().is_open(), "Left did not close only the submenu");
        press(app, view, VK_RIGHT);
        press(app, popup(L"Zoom"), VK_RETURN);
        require(window.zoom() == 110 && !window.menu().is_open(), "Choosing in a submenu did not run the command and close the menus");
        require(window.document().focused(), "Closing the menu did not return the keyboard to the document");

        SendMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, L'v');
        settle(app);
        press(app, popup(L"View"), 'W');
        require(!workspace.settings.wordWrap, "An access key did not run its command");
        window.document().replace_selection(L"text");
        window.document().select(0, -1);
        settle(app);
        const auto edit = window.menu_entries(1);
        require(find(edit, Command::undo).enabled && find(edit, Command::cut).enabled && find(edit, Command::searchWeb).enabled,
            "The Edit menu missed a selection");
        SendMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, 0);
        settle(app);
        require(!window.document().focused(), "Alt did not reach the menu row");
        press(app, hwnd, VK_ESCAPE);
        require(window.document().focused(), "Escape did not leave the menu row");
        SendMessageW(hwnd, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(hwnd), -1);
        settle(app);
        require(window.menu().is_open() && window.menu().entries().size() == 14, "The keyboard did not open the document's menu");
        window.menu().close();

        // The reading order mirrors the document without editing it.
        auto& field = window.document();
        field.set_text(L"text\rmore");
        window.page().mark_saved(field.text());
        field.select(0, 0);
        const auto left = field.caret_bounds().x;
        window.run(Command::rightToLeft);
        require(right_to_left(field) && field.caret_bounds().x > left + 100 && !window.page().modified() && !field.can_undo(),
            "Right to left did not mirror the document, or edited it");
        window.run(static_cast<Command>(static_cast<unsigned>(Command::controlFirst) + 1));
        require(field.text() == L"\u200Ftext\rmore", "The control character was not inserted");
        window.run(Command::rightToLeft);
        require(!right_to_left(field) && field.caret_bounds().x < left + 100, "The reading order did not go back");
        app.graphics().recreate();
        window.invalidate();
        UpdateWindow(hwnd);
        window.rethrow_callback_error();
        window.document().mark_saved();
        window.document().set_text({});
        DestroyWindow(hwnd);
        settle(app);
    }
    app.close();
    return 0;
}

int spelling(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        const auto factory = wil::CoCreateInstanceNoThrow<ISpellCheckerFactory>(__uuidof(SpellCheckerFactory));
        BOOL english{};
        if (!factory || FAILED(factory->IsSupported(L"en-US", &english)) || !english) { return testing::skipped; }
        wchar_t user[LOCALE_NAME_MAX_LENGTH]{};
        GetUserDefaultLocaleName(user, ARRAYSIZE(user));
        if (std::wstring_view{user}.substr(0, 2) != L"en") { return testing::skipped; }   // The words below are spelled alike in every English dictionary.
        const Folder folder;
        Script script;
        Workspace workspace{app, script.dialogs()};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        auto& field = window.document();
        const auto hwnd = window.hwnd();
        // The checker answers from its own thread, after a pause in typing.
        const auto until = [&](auto&& done, const char* message) {
            const auto deadline = GetTickCount64() + 8000;
            while (!done()) {
                require(GetTickCount64() < deadline, message);
                run_for(app, std::chrono::milliseconds{20});
            }
        };
        const auto marks = [&] { return window.proof() ? window.proof()->found().size() : std::size_t{}; };
        field.replace_selection(L"A sentense about the water and its mispeled signs. ");
        until([&] { return marks() == 2; }, "The misspellings were not marked");
        const auto first = window.proof()->found()[0];
        require(first.start == 2 && first.end == 10, "The mark is in the wrong place");

        // Marks move with an edit before them, at once.
        field.select(0, 0);
        field.replace_selection(L"Well: ");
        settle(app);
        require(marks() == 2 && window.proof()->found()[0].start == 8, "The marks did not move with the text");

        field.select(10, 10);
        SendMessageW(hwnd, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(hwnd), -1);
        settle(app);
        const auto& entries = window.menu().entries();
        require(window.menu().is_open() && entries.size() > 12 && entries[0].label == L"sentence", "The menu did not suggest the right word");
        window.menu().choose(0);
        settle(app);
        require(field.text().starts_with(L"Well: A sentence about"), "Choosing a suggestion did not correct the word");
        until([&] { return marks() == 1; }, "The corrected word stayed marked");
        field.select(window.proof()->found()[0].start, window.proof()->found()[0].start);
        SendMessageW(hwnd, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(hwnd), -1);
        settle(app);
        window.menu().close();
        window.run(Command::ignoreWord);
        until([&] { return marks() == 0; }, "An ignored word stayed marked");

        // A slip is fixed after the space, and undo keeps what was typed. Not every dictionary
        // says which mistakes are safe to fix.
        field.set_text({});
        settle(app);
        type(app, hwnd, L"over teh");
        until([&] { return marks() == 1; }, "The slip was not found");
        const bool fixes = !window.proof()->found()[0].correction.empty();
        type(app, hwnd, L" ");
        if (fixes) {
            until([&] { return field.text() == L"over the "; }, "Autocorrect did not fix the word");
            require(field.selection().start == 9 && field.undo() && field.text() == L"over teh ", "Autocorrect moved the caret or took more than one undo");
        }
        settle(app);
        run_for(app, std::chrono::milliseconds{600});
        require(field.text() == L"over teh ", "Undoing a correction brought it back");

        // Scrolling brings unchecked text into view.
        std::wstring many;
        for (int i = 0; i < 300; ++i) { many += L"A plain line\r"; }
        field.set_text(many + L"The last wrod");
        until([&] { return field.bounds().height > 0 && marks() == 0; }, "Plain text was marked");
        run_for(app, std::chrono::milliseconds{600});
        require(marks() == 0, "Text out of view was checked");
        field.select(static_cast<long>(many.size()), static_cast<long>(many.size()));
        until([&] { return marks() == 1; }, "Scrolling did not check the text it showed");

        // Code is not prose.
        const auto code = folder.path / L"code.cpp";
        write_bytes(code, "int mispeled;\n");
        workspace.open(window, code);
        run_for(app, std::chrono::milliseconds{600});
        require(marks() == 0, "Source code was spell checked");
        for (const auto& page : window.pages()) { page->field->set_text({}); page->mark_saved({}); }
        DestroyWindow(hwnd);
        settle(app);
    }
    app.close();
    return 0;
}

int markdown(const testing::Options& options) {
    testing::reset_keyboard();
    // The parser.
    const auto text = [](std::wstring_view source) { return parse_inline(source); };
    auto line = text(L"Plain **bold *both*** and `a*b*` \\*not\\* snake_case_name");
    require(line.text == L"Plain bold both and a*b* *not* snake_case_name" && line.spans.size() == 3 &&
        line.spans[0] == Inline::Span{6, 5, Inline::bold} && line.spans[1] == Inline::Span{11, 4, Inline::bold | Inline::italic} &&
        line.spans[2].style == Inline::code, "Inline styles were read wrongly");
    line = text(L"[the **map**](https://example.com \"title\") and https://a.b/c, ~~old~~");
    require(line.text == L"the map and https://a.b/c, old" && line.spans.size() == 4 && line.spans[0].link == L"https://example.com" &&
        line.spans[1].style == Inline::bold && line.spans[2].link == L"https://a.b/c" && line.spans[3].style == Inline::struck, "Links were read wrongly");
    require(text(L"** not bold ** and 2 * 3 * 4").spans.empty() && text(L"**open").text == L"**open", "Loose marks were taken for formatting");
    const auto started = GetTickCount64();
    (void)text(std::wstring(200'000, L'*'));
    (void)text(std::wstring(100'000, L'['));
    require(GetTickCount64() - started < 4000, "A line of marks took too long to read");

    const auto blocks = parse_markdown(L"# Title\rText\rmore\r\r- one\r  - two\r    1. deep\r- [x] done\r\r> quoted\r> twice\r\r```cpp\r# not a title\r```\r---\r"
        L"| A | B |\r|---|:-:|\r| 1 | **2** |\r| 3 |\r#hashtag");
    using Kind = Block::Kind;
    const std::array kinds{Kind::heading, Kind::paragraph, Kind::item, Kind::item, Kind::item, Kind::item, Kind::quote, Kind::code, Kind::rule, Kind::table, Kind::paragraph};
    require(std::ranges::equal(blocks, kinds, {}, &Block::kind), "The blocks are wrong");
    require(blocks[0].level == 1 && blocks[1].content.text == L"Text\nmore" && blocks[3].level == 1 && blocks[4].level == 2 && blocks[4].marker == L"1." &&
        blocks[5].level == 0 && blocks[5].marker == L"\u2611" && blocks[7].content.text == L"# not a title", "Lists or code were read wrongly");
    require(blocks[9].rows.size() == 3 && blocks[9].rows[1][1].text == L"2" && blocks[9].rows[2].size() == 2, "The table was read wrongly");
    require(is_markdown(L"Notes.MD") && !is_markdown(L"notes.txt") && !is_markdown(L".md"), "Markdown files are recognized wrongly");

    Application app{options.warp};
    {
        Script script;
        Workspace workspace{app, script.dialogs()};
        auto& window = workspace.add_window();
        window.show(SW_SHOWNOACTIVATE);
        window.focus_element(window.document());
        auto& field = window.document();
        const auto hwnd = window.hwnd();
        const auto expect = [&](std::wstring_view wanted, const char* message) { settle(app); require(field.text() == wanted, message); };
        // Every command toggles, and each is one undo step.
        field.set_text(L"one two three");
        field.select(5, 5);
        settle(app);
        press(app, hwnd, 'B', control);
        expect(L"one **two** three", "Bold did not take the word at the caret");
        press(app, hwnd, 'I', control);
        expect(L"one ***two*** three", "Italic did not join bold");
        press(app, hwnd, 'B', control);
        expect(L"one *two* three", "Bold did not leave italic alone");
        press(app, hwnd, 'I', control);
        expect(L"one two three", "Italic did not turn off");
        window.run(Command::struck);
        require(field.undo() && field.text() == L"one two three", "Formatting took more than one undo");
        field.select(4, 7);
        press(app, hwnd, 'K', control);
        expect(L"one [two](https://) three", "Link did not wrap the selection");
        require(field.selection().start == 10 && field.selection().end == 18, "The address is not ready to type over");
        field.set_text(L"a\rb\rc");
        field.select(0, 3);
        window.run(Command::numbers);
        expect(L"1. a\r2. b\rc", "The list did not take the selected lines");
        window.run(Command::bullets);
        expect(L"- a\r- b\rc", "One kind of list did not replace the other");
        window.run(Command::bullets);
        expect(L"a\rb\rc", "The list did not turn off");
        field.select(0, 0);
        window.run(Command::heading2);
        expect(L"## a\rb\rc", "The heading was not set");
        window.run(Command::heading1);
        expect(L"# a\rb\rc", "The heading level did not change");
        window.run(Command::body);
        expect(L"a\rb\rc", "Body text kept the heading");
        field.set_text(L"## **a** [b](https://c) `d`");
        window.run(Command::clearFormat);
        expect(L"a b d", "Clearing left formatting behind");

        // The formatted view reads the text and gives way to an edit.
        field.set_text(L"# Title\r\rSome *text* with a [link](https://example.com).\r\r- item\r\r| A | B |\r|---|---|\r| long cell | 2 |");
        settle(app);
        window.run(Command::formattedView);
        settle(app);
        require(window.formatted_view() && window.formatted_view()->blocks() == 4 && !field.enabled() && window.status(2).text() == L"Markdown",
            "The formatted view did not show the document");
        window.invalidate();
        UpdateWindow(hwnd);
        window.rethrow_callback_error();
        window.set_zoom(150);
        app.graphics().recreate();
        window.invalidate();
        UpdateWindow(hwnd);
        window.rethrow_callback_error();
        press(app, hwnd, 'F', control);
        require(!window.formatted_view() && field.enabled() && window.find_bar(), "Searching did not return to the text");
        press(app, hwnd, VK_ESCAPE);
        window.run(Command::formattedView);
        workspace.settings.formatting = false;
        workspace.apply();
        settle(app);
        require(!window.formatted_view() && field.enabled(), "Turning formatting off kept the formatted view");
        field.set_text({});
        field.mark_saved();
        window.page().mark_saved({});
        DestroyWindow(hwnd);
        settle(app);
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"documents", documents}, {"storage", storage}, {"printing", printing}, {"settings", settings}, {"session", session},
        {"tabs", tabs}, {"search", search}, {"menus", menus}, {"spelling", spelling}, {"markdown", markdown}});
}
