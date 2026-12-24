#pragma once

#include "Find.hpp"
#include "Print.hpp"
#include "Theme.hpp"
#include <string>

namespace editor {

struct Settings {
    ThemeChoice theme{};
    std::wstring font{L"Consolas"};
    int fontSize{11};               // Points.
    bool bold{}, italic{};
    bool wordWrap{true}, statusBar{true};
    bool openInTabs{true};          // Files from Explorer or the command line join the open window.
    bool restoreSession{true};      // Tabs and unsaved text come back at the next start.
    bool keepRecent{true};
    bool spelling{true}, autocorrect{true};
    bool formatting{true};          // The Markdown toolbar and the formatted view.
    FindOptions find;
    PageSetup page;
    bool operator==(const Settings&) const = default;
};
}
