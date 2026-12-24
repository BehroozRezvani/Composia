#include "Commands.hpp"
#include <windows.h>
#include <algorithm>

namespace editor {
namespace {
enum Modifiers : unsigned { plain = 0, control = 1, shift = 2, alt = 4 };
struct Binding {
    Command command;
    std::wstring_view label, keys{};
    unsigned key{}, modifiers{};
};

constexpr Binding bindings[]{
    {Command::newTab, L"&New tab", L"Ctrl+N", 'N', control},
    {Command::newWindow, L"New &window", L"Ctrl+Shift+N", 'N', control | shift},
    {Command::open, L"&Open", L"Ctrl+O", 'O', control},
    {Command::save, L"&Save", L"Ctrl+S", 'S', control},
    {Command::saveAs, L"Save &as", L"Ctrl+Shift+S", 'S', control | shift},
    {Command::saveAll, L"Sa&ve all", L"Ctrl+Alt+S", 'S', control | alt},
    {Command::pageSetup, L"Page set&up"},
    {Command::print, L"&Print", L"Ctrl+P", 'P', control},
    {Command::closeTab, L"&Close tab", L"Ctrl+W", 'W', control},
    {Command::closeWindow, L"C&lose window", L"Ctrl+Shift+W", 'W', control | shift},
    {Command::exit, L"E&xit"},
    {Command::clearRecent, L"&Clear list"},
    {Command::undo, L"&Undo", L"Ctrl+Z"},
    {Command::redo, L"&Redo", L"Ctrl+Y"},
    {Command::cut, L"Cu&t", L"Ctrl+X"},
    {Command::copy, L"&Copy", L"Ctrl+C"},
    {Command::paste, L"&Paste", L"Ctrl+V"},
    {Command::erase, L"De&lete", L"Del"},
    {Command::searchWeb, L"&Search with Bing", L"Ctrl+E", 'E', control},
    {Command::find, L"&Find", L"Ctrl+F", 'F', control},
    {Command::findNext, L"Find &next", L"F3", VK_F3, plain},
    {Command::findPrevious, L"Find pre&vious", L"Shift+F3", VK_F3, shift},
    {Command::replace, L"R&eplace", L"Ctrl+H", 'H', control},
    {Command::goTo, L"&Go to", L"Ctrl+G", 'G', control},
    {Command::selectAll, L"Select &all", L"Ctrl+A"},
    {Command::timeDate, L"Time/&date", L"F5", VK_F5, plain},
    {Command::zoomIn, L"Zoom &in", L"Ctrl+Plus", VK_OEM_PLUS, control},
    {Command::zoomOut, L"Zoom &out", L"Ctrl+Minus", VK_OEM_MINUS, control},
    {Command::zoomReset, L"&Restore default zoom", L"Ctrl+0", '0', control},
    {Command::statusBar, L"&Status bar"},
    {Command::wordWrap, L"&Word wrap"},
    {Command::nextTab, L"Next tab", L"Ctrl+Tab", VK_TAB, control},
    {Command::previousTab, L"Previous tab", L"Ctrl+Shift+Tab", VK_TAB, control | shift},
    {Command::reopenTab, L"&Reopen closed tab", L"Ctrl+Shift+T", 'T', control | shift},
    {Command::closeOthers, L"Close &other tabs"},
    {Command::closeRight, L"Close tabs to the &right"},
    {Command::matchCase, L"Match &case"},
    {Command::wholeWord, L"Match &whole word"},
    {Command::wrapAround, L"Wrap &around"},
    {Command::rightToLeft, L"&Right to left reading order"},
    {Command::learnWord, L"Add to d&ictionary"},
    {Command::ignoreWord, L"I&gnore"},
    {Command::body, L"&Body"},
    {Command::heading1, L"Heading &1"},
    {Command::heading2, L"Heading &2"},
    {Command::heading3, L"Heading &3"},
    {Command::bullets, L"&Bulleted list"},
    {Command::numbers, L"&Numbered list"},
    {Command::bold, L"Bold", L"Ctrl+B", 'B', control},
    {Command::italic, L"Italic", L"Ctrl+I", 'I', control},
    {Command::struck, L"Strikethrough"},
    {Command::link, L"Link", L"Ctrl+K", 'K', control},
    {Command::table, L"Table"},
    {Command::clearFormat, L"Clear formatting", L"Ctrl+Space", VK_SPACE, control},
    {Command::formattedView, L"&Formatted"},
    {Command::syntaxView, L"&Syntax"},
};

const Binding* find(Command command) noexcept {
    const auto* found = std::ranges::find(bindings, command, &Binding::command);
    return found == std::ranges::end(bindings) ? nullptr : found;
}
}

std::wstring_view menu_label(Command command) noexcept {
    const auto* binding = find(command);
    return binding ? binding->label : std::wstring_view{};
}

std::wstring_view shortcut_text(Command command) noexcept {
    const auto* binding = find(command);
    return binding ? binding->keys : std::wstring_view{};
}

std::optional<Command> shortcut(const composia::KeyEvent& e) noexcept {
    // The right Alt key types characters on many layouts and arrives as Ctrl+Alt.
    if (!e.down || (e.control && e.alt && GetKeyState(VK_RMENU) < 0)) { return {}; }
    const auto key = e.key == VK_ADD ? VK_OEM_PLUS : e.key == VK_SUBTRACT ? VK_OEM_MINUS : e.key == VK_NUMPAD0 ? '0' : e.key;
    // Plus is a shifted key on most layouts.
    const bool shifted = e.shift && key != VK_OEM_PLUS;
    const unsigned modifiers = (e.control ? control : 0) | (shifted ? shift : 0) | (e.alt ? alt : 0);
    // Rich Edit has its own keys for editing. The table lists them only for the menus.
    const auto* found = std::ranges::find_if(bindings, [&](const Binding& b) { return b.key && b.key == key && b.modifiers == modifiers; });
    if (found == std::ranges::end(bindings)) { return {}; }
    return found->command;
}
}
