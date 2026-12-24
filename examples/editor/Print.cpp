#include "Print.hpp"
#include "Dialogs.hpp"
#include <composia/Native.hpp>
#include <commdlg.h>
#include <richedit.h>
#include <algorithm>
#include <stdexcept>

namespace editor {
namespace {
// The printer and paper chosen last, for the next dialog.
wil::unique_hglobal& device_mode() { static wil::unique_hglobal mode; return mode; }
wil::unique_hglobal& device_names() { static wil::unique_hglobal names; return names; }

void set_orientation(HGLOBAL mode, bool landscape) {
    if (!mode) { return; }
    if (auto* settings = static_cast<DEVMODEW*>(GlobalLock(mode))) {
        settings->dmFields |= DM_ORIENTATION;
        settings->dmOrientation = landscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
        GlobalUnlock(mode);
    }
}
}

Sheet sheet_of(HDC device) noexcept {
    const auto twips = [&](int pixels, int dpi) { return MulDiv(pixels, 1440, GetDeviceCaps(device, dpi)); };
    Sheet sheet;
    sheet.paper = {twips(GetDeviceCaps(device, PHYSICALWIDTH), LOGPIXELSX), twips(GetDeviceCaps(device, PHYSICALHEIGHT), LOGPIXELSY)};
    const auto left = twips(GetDeviceCaps(device, PHYSICALOFFSETX), LOGPIXELSX), top = twips(GetDeviceCaps(device, PHYSICALOFFSETY), LOGPIXELSY);
    sheet.printable = {left, top, left + twips(GetDeviceCaps(device, HORZRES), LOGPIXELSX), top + twips(GetDeviceCaps(device, VERTRES), LOGPIXELSY)};
    return sheet;
}

Running running_text(std::wstring_view codes, const std::wstring& name, int page, const SYSTEMTIME& time) {
    Running text;
    auto* part = &text.center;
    for (std::size_t i = 0; i < codes.size(); ++i) {
        if (codes[i] != L'&' || i + 1 == codes.size()) { *part += codes[i]; continue; }
        wchar_t value[128]{};
        switch (codes[++i]) {
        case L'f': case L'F': *part += name; break;
        case L'p': case L'P': *part += std::to_wstring(page); break;
        case L'd': case L'D':
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &time, nullptr, value, ARRAYSIZE(value), nullptr);
            *part += value;
            break;
        case L't': case L'T':
            GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, value, ARRAYSIZE(value));
            *part += value;
            break;
        case L'l': case L'L': part = &text.left; break;
        case L'c': case L'C': part = &text.center; break;
        case L'r': case L'R': part = &text.right; break;
        case L'&': *part += L'&'; break;
        default: (*part += L'&') += codes[i]; break;
        }
    }
    return text;
}

Paginator::Paginator(HDC device, const PrintJob& job, const Sheet& sheet) : device_(device), job_(job), sheet_(sheet) {
    GetLocalTime(&time_);
    const auto& m = job_.setup.margins;
    const auto inch = [](LONG thousandths) -> LONG { return MulDiv(thousandths, 1440, 1000); };
    body_ = {std::max(inch(m.left), sheet.printable.left), std::max(inch(m.top), sheet.printable.top),
        std::min(sheet.paper.cx - inch(m.right), sheet.printable.right), std::min(sheet.paper.cy - inch(m.bottom), sheet.printable.bottom)};
    if (body_.right - body_.left < 720 || body_.bottom - body_.top < 720) { throw std::runtime_error("The margins leave no room for text on this paper."); }
    THROW_LAST_ERROR_IF_NULL(LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    box_ = CreateWindowExW(0, MSFTEDIT_CLASS, nullptr, ES_MULTILINE, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    THROW_LAST_ERROR_IF_NULL(box_);
    auto cleanup = wil::scope_exit([this] { DestroyWindow(box_); });
    SendMessageW(box_, EM_SETTEXTMODE, TM_PLAINTEXT, 0);
    SendMessageW(box_, EM_EXLIMITTEXT, 0, LONG_MAX);
    CHARFORMAT2W style{};
    style.cbSize = sizeof(style);
    style.dwMask = CFM_FACE | CFM_SIZE | CFM_WEIGHT | CFM_ITALIC | CFM_COLOR;
    style.yHeight = job_.font.points * 20;
    style.wWeight = job_.font.bold ? FW_BOLD : FW_NORMAL;
    style.dwEffects = job_.font.italic ? CFE_ITALIC : 0;
    wcsncpy_s(style.szFaceName, job_.font.family.c_str(), _TRUNCATE);
    SendMessageW(box_, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&style));
    SetWindowTextW(box_, job_.text.c_str());
    SendMessageW(box_, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&style));
    GETTEXTLENGTHEX query{GTL_DEFAULT, 1200};
    const auto length = static_cast<LONG>(SendMessageW(box_, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&query), 0));
    starts_.push_back(0);
    do {
        const auto next = format(starts_.back(), false);
        if (next <= starts_.back()) { starts_.push_back(length); break; }   // Nothing more fits, or an empty document.
        starts_.push_back(next);
    } while (starts_.back() < length);
    cleanup.release();
}

Paginator::~Paginator() {
    if (!box_) { return; }
    SendMessageW(box_, EM_FORMATRANGE, FALSE, 0);
    DestroyWindow(box_);
}

LONG Paginator::format(LONG from, bool render) const {
    FORMATRANGE range{};
    range.hdc = range.hdcTarget = device_;
    // The device's origin is the corner of the area it can print on.
    range.rcPage = {0, 0, sheet_.paper.cx, sheet_.paper.cy};
    range.rc = body_;
    OffsetRect(&range.rc, -sheet_.printable.left, -sheet_.printable.top);
    range.chrg = {from, -1};
    return static_cast<LONG>(SendMessageW(box_, EM_FORMATRANGE, render, reinterpret_cast<LPARAM>(&range)));
}

void Paginator::draw(int page) const {
    (void)format(starts_[static_cast<std::size_t>(page) - 1], true);
    constexpr LONG gap = 360;   // A quarter of an inch from the text.
    draw_running(job_.setup.header, page, std::max(sheet_.printable.top, body_.top - gap - 200));
    draw_running(job_.setup.footer, page, std::min(sheet_.printable.bottom - 260, body_.bottom + gap - 200));
}

void Paginator::draw_running(const std::wstring& codes, int page, LONG top) const {
    const auto text = running_text(codes, job_.name, page, time_);
    const auto x = [&](LONG twips) { return MulDiv(twips - sheet_.printable.left, GetDeviceCaps(device_, LOGPIXELSX), 1440); };
    const auto y = [&](LONG twips) { return MulDiv(twips - sheet_.printable.top, GetDeviceCaps(device_, LOGPIXELSY), 1440); };
    const wil::unique_hfont font{CreateFontW(-MulDiv(9, GetDeviceCaps(device_, LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI")};
    const auto previous = wil::SelectObject(device_, font.get());
    SetBkMode(device_, TRANSPARENT);
    SetTextColor(device_, RGB(0, 0, 0));
    RECT box{x(body_.left), y(top), x(body_.right), y(top + 260)};
    for (const auto& [part, how] : {std::pair{&text.left, DT_LEFT}, std::pair{&text.center, DT_CENTER}, std::pair{&text.right, DT_RIGHT}}) {
        if (!part->empty()) { DrawTextW(device_, part->c_str(), -1, &box, static_cast<UINT>(how) | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER | DT_END_ELLIPSIS); }
    }
}

bool choose_page_setup(HWND owner, PageSetup& setup) {
    set_orientation(device_mode().get(), setup.landscape);
    PAGESETUPDLGW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.hDevMode = device_mode().release();
    dialog.hDevNames = device_names().release();
    dialog.Flags = PSD_MARGINS | PSD_INTHOUSANDTHSOFINCHES;
    dialog.rtMargin = setup.margins;
    const bool chosen = PageSetupDlgW(&dialog) != FALSE;
    device_mode().reset(dialog.hDevMode);
    device_names().reset(dialog.hDevNames);
    if (!chosen) {
        if (CommDlgExtendedError()) { throw std::runtime_error("Page setup needs a printer."); }
        return false;
    }
    setup.margins = dialog.rtMargin;
    if (const auto* mode = static_cast<const DEVMODEW*>(GlobalLock(device_mode().get()))) {
        setup.landscape = mode->dmOrientation == DMORIENT_LANDSCAPE;
        GlobalUnlock(device_mode().get());
    }
    return true;
}

std::jthread print(HWND owner, PrintJob job, std::function<void(std::wstring)> done) {
    set_orientation(device_mode().get(), job.setup.landscape);
    PRINTPAGERANGE range{1, 1};
    PRINTDLGEXW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.hDevMode = device_mode().release();
    dialog.hDevNames = device_names().release();
    dialog.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION | PD_NOCURRENTPAGE;
    dialog.nMaxPageRanges = 1;
    dialog.lpPageRanges = &range;
    dialog.nPageRanges = 0;
    dialog.nMinPage = 1;
    dialog.nMaxPage = 9999;
    dialog.nCopies = 1;
    dialog.nStartPage = START_PAGE_GENERAL;
    const auto result = PrintDlgExW(&dialog);
    device_mode().reset(dialog.hDevMode);
    device_names().reset(dialog.hDevNames);
    wil::unique_hdc device{dialog.hDC};
    THROW_IF_FAILED(result);
    if (dialog.dwResultAction != PD_RESULT_PRINT) { return {}; }
    if (!device) { throw std::runtime_error("The printer is not available."); }
    const bool some = (dialog.Flags & PD_PAGENUMS) != 0 && dialog.nPageRanges;
    // A printer can take its time. The document was copied, so editing goes on.
    return std::jthread{[device = std::move(device), job = std::move(job), some, range, done = std::move(done)](std::stop_token stop) {
        std::wstring error;
        try {
            const Paginator pages{device.get(), job, sheet_of(device.get())};
            const int first = some ? static_cast<int>(range.nFromPage) : 1;
            const int last = some ? std::min(static_cast<int>(range.nToPage), pages.pages()) : pages.pages();
            DOCINFOW info{sizeof(DOCINFOW), job.name.c_str(), nullptr, nullptr, 0};
            THROW_LAST_ERROR_IF(StartDocW(device.get(), &info) <= 0);
            auto abort = wil::scope_exit([&] { AbortDoc(device.get()); });
            for (int page = first; page <= last && !stop.stop_requested(); ++page) {
                THROW_LAST_ERROR_IF(StartPage(device.get()) <= 0);
                pages.draw(page);
                THROW_LAST_ERROR_IF(EndPage(device.get()) <= 0);
            }
            abort.release();
            THROW_LAST_ERROR_IF(EndDoc(device.get()) <= 0);
        } catch (...) { error = error_text(); }
        done(std::move(error));
    }};
}
}
