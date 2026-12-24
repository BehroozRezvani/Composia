# Composia Editor

Open a text file or start a new one. From the repository root, run
`.\out\build\release\examples\composia-editor.exe`. Pass a file path on the
command line to open it directly.

![Composia Editor with a document open](editor.png)

Use the native File menu to open, save or revisit files from this session.
Ctrl+F opens Find and Ctrl+H adds the replacement field. F3 and Shift+F3
wrap at the end and start of the document. Esc returns to the text. Replace
All is one undoable edit. Ctrl+wheel zooms the text and Ctrl+0 resets it.

[Editor.cpp](Editor.cpp) uses `Composia::UI` and a retained `TextBox` for the
document. It sends searches to Rich Edit. The status bar counts words after
typing pauses and omits that count above 262,144 UTF-16 code units.

[Document.cpp](Document.cpp) handles files up to 16 MiB in UTF-8, UTF-16 and the
system's ANSI code page. It detects the encoding, keeps it with the byte order
mark, and normalizes mixed line endings to the first convention found. Open and
Save As offer a choice of encoding. Saving to ANSI asks first if it would lose
characters. Files with embedded NULs are refused. New files use UTF-8 and CRLF.
Saving flushes a temporary file in the same directory before replacing the original.
