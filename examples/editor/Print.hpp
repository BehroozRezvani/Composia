#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace editor {

struct PageSetup {
    RECT margins{750, 1000, 750, 1000};    // Thousandths of an inch.
    bool landscape{};
    // Notepad's codes: &f file, &p page, &d date, &t time, && an ampersand, and &l &c &r to
    // align what follows. Centered by default.
    std::wstring header{L"&f"}, footer{L"Page &p"};
    bool operator==(const PageSetup& other) const {
        return EqualRect(&margins, &other.margins) && landscape == other.landscape && header == other.header && footer == other.footer;
    }
};

struct PrintFont {
    std::wstring family{L"Consolas"};
    int points{11};
    bool bold{}, italic{};
};

struct PrintJob {
    std::wstring name, text;
    PrintFont font;
    PageSetup setup;
};

// A sheet in twips, 1/1440 inch, and the part of it the device can print on.
struct Sheet {
    SIZE paper{12240, 15840};
    RECT printable{0, 0, 12240, 15840};
};
[[nodiscard]] Sheet sheet_of(HDC) noexcept;

// Text for the left, the middle and the right of a header or footer.
struct Running { std::wstring left, center, right; };
[[nodiscard]] Running running_text(std::wstring_view codes, const std::wstring& name, int page, const SYSTEMTIME&);

// Lays text out for a device with a hidden Rich Edit window and draws a page at a time. Use it
// on one thread. The text prints black whatever the editor's theme.
class Paginator {
public:
    Paginator(HDC, const PrintJob&, const Sheet&);
    ~Paginator();
    Paginator(const Paginator&) = delete;
    Paginator& operator=(const Paginator&) = delete;
    [[nodiscard]] int pages() const noexcept { return static_cast<int>(starts_.size()) - 1; }
    void draw(int page) const;   // From 1.
private:
    [[nodiscard]] LONG format(LONG from, bool render) const;
    void draw_running(const std::wstring& codes, int page, LONG top) const;
    HDC device_;
    PrintJob job_;
    Sheet sheet_;
    RECT body_{};
    SYSTEMTIME time_{};
    HWND box_{};
    std::vector<LONG> starts_;
};

// The system's dialogs. Printing continues on the returned thread, which reports an error's
// text or an empty string through done, on that thread.
[[nodiscard]] bool choose_page_setup(HWND owner, PageSetup&);
[[nodiscard]] std::jthread print(HWND owner, PrintJob, std::function<void(std::wstring error)> done);
}
