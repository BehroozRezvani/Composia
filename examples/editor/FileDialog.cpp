#include "FileDialog.hpp"
#include <shobjidl_core.h>
#include <array>
#include <string>

namespace editor {
namespace {
constexpr DWORD group = 1, box = 2, automatic = 100;
constexpr std::array encodings{Encoding::ansi, Encoding::utf16_le, Encoding::utf16_be, Encoding::utf8, Encoding::utf8_bom};
constexpr COMDLG_FILTERSPEC filters[]{{L"Text documents (*.txt)", L"*.txt"},
    {L"Markdown files (*.md;*.markdown)", L"*.md;*.markdown"}, {L"All files", L"*.*"}};

void add_encodings(IFileDialog& dialog, DWORD selected, bool detect) {
    wil::com_ptr<IFileDialogCustomize> custom;
    THROW_IF_FAILED(dialog.QueryInterface(IID_PPV_ARGS(custom.put())));
    THROW_IF_FAILED(custom->StartVisualGroup(group, L"Encoding:"));
    THROW_IF_FAILED(custom->AddComboBox(box));
    if (detect) { THROW_IF_FAILED(custom->AddControlItem(box, automatic, L"Auto-Detect")); }
    for (const auto encoding : encodings) {
        THROW_IF_FAILED(custom->AddControlItem(box, static_cast<DWORD>(encoding), std::wstring{label(encoding)}.c_str()));
    }
    THROW_IF_FAILED(custom->SetSelectedControlItem(box, selected));
    THROW_IF_FAILED(custom->EndVisualGroup());
}

DWORD chosen_encoding(IFileDialog& dialog) {
    wil::com_ptr<IFileDialogCustomize> custom;
    THROW_IF_FAILED(dialog.QueryInterface(IID_PPV_ARGS(custom.put())));
    DWORD item{};
    THROW_IF_FAILED(custom->GetSelectedControlItem(box, &item));
    return item;
}

void start_in(IFileDialog& dialog, const std::filesystem::path& folder) {
    wil::com_ptr<IShellItem> item;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(item.put())))) {
        THROW_IF_FAILED(dialog.SetFolder(item.get()));
    }
}

bool show(IFileDialog& dialog, HWND owner) {
    const auto result = dialog.Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) { return false; }
    THROW_IF_FAILED(result);
    return true;
}

std::filesystem::path path_of(IShellItem& item) {
    wil::unique_cotaskmem_string name;
    THROW_IF_FAILED(item.GetDisplayName(SIGDN_FILESYSPATH, name.put()));
    return name.get();
}
}

OpenChoice choose_open(HWND owner, const std::filesystem::path& beside) {
    const auto dialog = wil::CoCreateInstance<IFileOpenDialog>(CLSID_FileOpenDialog);
    THROW_IF_FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT));
    THROW_IF_FAILED(dialog->SetFileTypes(ARRAYSIZE(filters), filters));
    start_in(*dialog, beside);
    add_encodings(*dialog, automatic, true);
    if (!show(*dialog, owner)) { return {}; }
    OpenChoice choice;
    if (const auto item = chosen_encoding(*dialog); item != automatic) { choice.encoding = static_cast<Encoding>(item); }
    wil::com_ptr<IShellItemArray> items;
    THROW_IF_FAILED(dialog->GetResults(items.put()));
    DWORD count{};
    THROW_IF_FAILED(items->GetCount(&count));
    for (DWORD i = 0; i < count; ++i) {
        wil::com_ptr<IShellItem> item;
        THROW_IF_FAILED(items->GetItemAt(i, item.put()));
        choice.paths.push_back(path_of(*item));
    }
    return choice;
}

SaveChoice choose_save(HWND owner, const std::filesystem::path& current, std::wstring_view name, Encoding encoding) {
    const auto dialog = wil::CoCreateInstance<IFileSaveDialog>(CLSID_FileSaveDialog);
    THROW_IF_FAILED(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT));
    THROW_IF_FAILED(dialog->SetFileTypes(ARRAYSIZE(filters), filters));
    const auto extension = current.extension().wstring();
    const bool markdown = _wcsicmp(extension.c_str(), L".md") == 0 || _wcsicmp(extension.c_str(), L".markdown") == 0;
    const bool other = !extension.empty() && !markdown && _wcsicmp(extension.c_str(), L".txt") != 0;
    THROW_IF_FAILED(dialog->SetFileTypeIndex(markdown ? 2 : other ? 3 : 1));
    if (!other) { THROW_IF_FAILED(dialog->SetDefaultExtension(markdown ? L"md" : L"txt")); }
    start_in(*dialog, current.parent_path());
    THROW_IF_FAILED(dialog->SetFileName(std::wstring{name}.c_str()));
    add_encodings(*dialog, static_cast<DWORD>(encoding), false);
    if (!show(*dialog, owner)) { return {}; }
    wil::com_ptr<IShellItem> item;
    THROW_IF_FAILED(dialog->GetResult(item.put()));
    return {path_of(*item), static_cast<Encoding>(chosen_encoding(*dialog))};
}
}
