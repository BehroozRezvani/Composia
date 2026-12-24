# Composia Editor

A text editor with the tabs, menus and shortcuts of Windows 11's Notepad. From the
repository root, run `.\out\build\release\examples\editor\composia-editor.exe`. Pass
file paths on the command line, or drop files on the window, to open them in tabs. A second
start hands its files to the open window. `--profile <folder>` runs beside it with settings
and a session of its own.

![Composia Editor showing a Markdown file formatted, with two more tabs](editor.png)

- Ctrl+N adds a tab and Ctrl+Shift+N a window. Drag a tab along the strip to reorder it,
  out of the window to give it one of its own, or onto another window's strip to move it
  there. The document keeps its undo history. Ctrl+Tab and Ctrl+1 to Ctrl+9 switch tabs,
  a middle click or Ctrl+W closes one and Ctrl+Shift+T brings it back.
- Tabs, unsaved text and windows come back at the next start, even after a crash. Closing
  a single tab with unsaved changes asks first. Settings can turn the session off.
- A dot marks unsaved changes until you save or undo them all. Saving asks before it
  replaces a file that another program changed.
- Ctrl+F searches and Ctrl+H replaces, with match case, whole word and wrap around.
  Replace all is one undo step. Ctrl+G goes to a line, counted by paragraph as Notepad
  does. Ctrl+E searches the web for the selection.
- The context menu reads the document from right to left and inserts Unicode control
  characters.
- F5 inserts the time and date. A file that starts with `.LOG` gets them whenever it opens.
- The View menu zooms from 10% to 500% and turns word wrap and the status bar on or off.
  Ctrl with the wheel zooms too.
- A toolbar writes Markdown: headings, lists, bold (Ctrl+B), italic (Ctrl+I), links (Ctrl+K)
  and tables. The book at its end shows the document formatted. Settings can hide it.
- Windows' spell checker underlines mistakes in text and Markdown files. The context menu
  suggests corrections, ignores a word or adds it to your dictionary. Slips such as "teh"
  are fixed while you type, and undo brings them back.
- Ctrl+P prints while editing goes on. **Page setup** sets the paper and margins, and the
  settings hold a header and footer with Notepad's codes, such as `&f` for the file name.
- Alt opens the menus from the keyboard. The gear opens the settings: the theme, the
  document's font and size with a preview, word wrap and the list of recent files.
  They are kept in `%LOCALAPPDATA%\Composia\Editor`.

## How it is built

The window draws its own title bar over Mica and hands the empty part of it back to
Windows, which keeps moving, snapping and maximizing the window. The text is one
retained `TextBox` for each tab. Only the active one is in the element tree.

| Source | What it shows |
| --- | --- |
| [Editor.cpp](Editor.cpp) | The window: layout, commands and status |
| [TitleBar.cpp](TitleBar.cpp) | Tabs that reorder by dragging, and caption buttons with Snap Layouts |
| [Menu.cpp](Menu.cpp) | Submenus from `PopupWindow` and a `List` with menu roles |
| [Find.cpp](Find.cpp) | Rich Edit's search, and scrollbars drawn from its ranges |
| [Workspace.cpp](Workspace.cpp) | Several windows, moving tabs between them and closing them safely |
| [SettingsPage.cpp](SettingsPage.cpp) | Radio buttons, switches and dropdowns drawn by the application |
| [Session.cpp](Session.cpp) | A small text format that survives damage and newer versions |
| [Store.cpp](Store.cpp) | Small files written on a worker thread, where the latest version wins |
| [Markdown.cpp](Markdown.cpp) | A small Markdown parser, and toolbar edits that are one undo step each |
| [MarkdownView.cpp](MarkdownView.cpp) | Rich text from DirectWrite ranges, with links the keyboard and UI Automation reach |
| [Spelling.cpp](Spelling.cpp) | The spell checker on a worker, asked only about the text on screen |
| [Print.cpp](Print.cpp) | Pages laid out by Rich Edit and printed from a worker thread |
| [Document.cpp](Document.cpp) | Encodings, line endings and replacing a file in one step |

Files can be up to 16 MiB in UTF-8, UTF-16 or the system's ANSI code page. The editor
detects the encoding and keeps it with the byte order mark. Mixed line endings follow the
first one found. Files with embedded NULs are refused. New files use UTF-8 and CRLF.
[EditorTests.cpp](../../tests/EditorTests.cpp) drives all of this with scripted dialogs.
