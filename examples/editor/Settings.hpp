#pragma once

#include "Find.hpp"
#include "Theme.hpp"
#include <string>

namespace editor {

struct Settings {
    ThemeChoice theme{};
    std::wstring font{L"Consolas"};
    int fontSize{11};               // Points.
    bool bold{}, italic{};
    bool wordWrap{true}, statusBar{true};
    bool keepRecent{true};
    FindOptions find;
    bool operator==(const Settings&) const = default;
};
}
