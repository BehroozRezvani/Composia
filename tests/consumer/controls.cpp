// A 0.3 application built unchanged against both the release overlay and the new SDK.
#include <composia/Controls.hpp>

namespace ui = composia::controls;

constexpr ui::State selected{false, false, true, false, true};
static_assert(selected.focused && selected.selected && !selected.disabled);

int main() {
    int calls{};
    auto command = std::make_shared<ui::Command>([&] { ++calls; });
    ui::Items items{1, [](std::size_t) { return L"Stereo"; },
        [command](std::size_t) { return command; },
        [](std::wstring_view, std::size_t) { return ui::List::Index{0}; }};
    ui::List list{L"Channels", items};
    if (!list.select(0) || !list.activate_selected() || calls != 1) { return 1; }
    if (!list.select(std::nullopt) || list.selected() || list.activate_selected() || calls != 1) { return 2; }

    ui::Dropdown choices{L"Output", ui::Items::strings({L"Stereo"})};
    const ui::StyleTokens palette{0, 0xffffff, 0x123456, 8, 2};
    choices.set_tokens(palette);
    choices.set_popup_tokens(palette);
    choices.set_selected(0);
    if (choices.selected_text() != L"Stereo" || choices.tokens().accent != palette.accent ||
        choices.popup().tokens().padding != palette.padding) { return 3; }
    return 0;
}
