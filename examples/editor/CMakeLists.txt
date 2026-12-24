composia_example(composia-editor main.cpp Composia::Controls shell32 comdlg32 shlwapi)
target_sources(composia-editor PRIVATE
    Commands.cpp
    Dialogs.cpp
    Document.cpp
    Editor.cpp
    FileDialog.cpp
    Find.cpp
    Markdown.cpp
    MarkdownView.cpp
    Menu.cpp
    Print.cpp
    Session.cpp
    SettingsPage.cpp
    Spelling.cpp
    Store.cpp
    Text.cpp
    Theme.cpp
    TitleBar.cpp
    Workspace.cpp
)
