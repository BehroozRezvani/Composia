composia_example(composia-editor main.cpp Composia::Controls shell32)
target_sources(composia-editor PRIVATE
    Commands.cpp
    Dialogs.cpp
    Document.cpp
    Editor.cpp
    FileDialog.cpp
    Find.cpp
    Menu.cpp
    Session.cpp
    SettingsPage.cpp
    Store.cpp
    Text.cpp
    Theme.cpp
    TitleBar.cpp
    Workspace.cpp
)
