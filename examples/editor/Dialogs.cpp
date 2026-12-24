#include "Dialogs.hpp"
#include <commctrl.h>
#include <winrt/base.h>

namespace editor {
Dialogs Dialogs::system() {
    Dialogs dialogs;
    dialogs.ask = [](HWND owner, const Question& question) {
        const TASKDIALOG_BUTTON buttons[]{{IDYES, question.yes.c_str()}, {IDNO, question.no.c_str()}, {IDCANCEL, L"Cancel"}};
        const TASKDIALOG_BUTTON two[]{buttons[0], buttons[2]};
        TASKDIALOGCONFIG config{};
        config.cbSize = sizeof(config);
        config.hwndParent = owner;
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        config.pszWindowTitle = L"Composia Editor";
        config.pszMainInstruction = question.title.c_str();
        config.pszContent = question.detail.empty() ? nullptr : question.detail.c_str();
        config.pButtons = question.no.empty() ? two : buttons;
        config.cButtons = question.no.empty() ? 2 : 3;
        config.nDefaultButton = IDYES;
        int pressed{};
        THROW_IF_FAILED(TaskDialogIndirect(&config, &pressed, nullptr, nullptr));
        return pressed == IDYES ? Answer::yes : pressed == IDNO ? Answer::no : Answer::cancel;
    };
    dialogs.report = [](HWND owner, const std::wstring& message) {
        TaskDialog(owner, nullptr, L"Composia Editor", message.c_str(), nullptr, TDCBF_OK_BUTTON, TD_WARNING_ICON, nullptr);
    };
    dialogs.open = [](HWND owner, const std::filesystem::path& beside) { return choose_open(owner, beside); };
    dialogs.save = [](HWND owner, const std::filesystem::path& current, std::wstring_view name, Encoding encoding) {
        return choose_save(owner, current, name, encoding);
    };
    dialogs.pageSetup = choose_page_setup;
    dialogs.print = editor::print;
    return dialogs;
}

std::wstring error_text() {
    try { throw; }
    catch (const wil::ResultException& error) { return winrt::hresult_error{error.GetErrorCode()}.message().c_str(); }
    catch (const winrt::hresult_error& error) { return error.message().c_str(); }
    catch (const std::exception& error) { return winrt::to_hstring(error.what()).c_str(); }
}
}
