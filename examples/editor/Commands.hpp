#pragma once

#include <composia/Input.hpp>
#include <optional>
#include <string_view>

namespace editor {

// Everything the menus and the keyboard can ask for. Recent files follow from recentFirst.
enum class Command : unsigned {
    none, newTab, newWindow, open, save, saveAs, saveAll, pageSetup, print, closeTab, closeWindow, exit, clearRecent,
    undo, redo, cut, copy, paste, erase, searchWeb, find, findNext, findPrevious, replace, goTo, selectAll, timeDate,
    zoomIn, zoomOut, zoomReset, statusBar, wordWrap,
    nextTab, previousTab, reopenTab, closeOthers, closeRight, matchCase, wholeWord, wrapAround,
    learnWord, ignoreWord, rightToLeft,
    // In the order of Format.
    body, heading1, heading2, heading3, bullets, numbers, bold, italic, struck, link, table, clearFormat,
    formattedView, syntaxView,
    recentFirst = 1000,
    suggestionFirst = 2000,
    controlFirst = 3000,
};

// The menu text and shortcut of a command, from one table the keyboard shares.
[[nodiscard]] std::wstring_view menu_label(Command) noexcept;
[[nodiscard]] std::wstring_view shortcut_text(Command) noexcept;
[[nodiscard]] std::optional<Command> shortcut(const composia::KeyEvent&) noexcept;
}
