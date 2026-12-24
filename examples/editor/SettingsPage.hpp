#pragma once

#include "Settings.hpp"
#include <composia/Control.hpp>
#include <composia/Picker.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace editor {

// The page behind the gear. Controls write straight to the settings and report each change.
class SettingsPage final : public composia::Element {
public:
    struct Actions {
        std::function<void()> changed, back;
    };
    SettingsPage(const Theme&, IDWriteFactory7*, Settings&, Actions);
    // Shows the current settings again, after another window changed them or the theme did.
    void refresh();
    [[nodiscard]] ui::RadioGroup& theme() noexcept { return *themes_; }
    [[nodiscard]] ui::Dropdown& font() noexcept { return *font_; }
    [[nodiscard]] ui::Dropdown& font_size() noexcept { return *size_; }
    [[nodiscard]] ui::Toggle& toggle(bool Settings::*) noexcept;

private:
    class Sample;
    std::shared_ptr<Element> card(std::wstring title, std::wstring detail, std::shared_ptr<Element> control);
    std::shared_ptr<ui::Dropdown> dropdown(std::wstring name, std::vector<std::wstring> choices, std::function<void(std::size_t)> chosen, float width);
    std::shared_ptr<ui::Toggle> add_switch(std::wstring name, bool Settings::* member);
    std::shared_ptr<ui::RadioGroup> radios(std::wstring name, std::vector<std::wstring> labels, std::function<void(std::size_t)> chosen);
    std::shared_ptr<composia::TextBox> field(std::wstring name, std::wstring PageSetup::* member);
    std::shared_ptr<composia::Element> heading(std::wstring text);
    std::shared_ptr<composia::Text> caption(std::wstring text, float size = 14, bool muted = false, DWRITE_FONT_WEIGHT = DWRITE_FONT_WEIGHT_NORMAL);
    void paint(composia::ScopedSurfaceDraw&) override;
    void commit(const std::function<void()>& change);

    const Theme& theme_;
    IDWriteFactory7* factory_;
    Settings& settings_;
    Actions actions_;
    std::vector<std::wstring> fonts_;
    std::vector<Caption> captions_;
    std::vector<std::pair<bool Settings::*, std::shared_ptr<ui::Toggle>>> toggles_;
    std::shared_ptr<ui::RadioGroup> themes_, opening_, startup_;
    std::shared_ptr<ui::Dropdown> font_, style_, size_;
    std::shared_ptr<Sample> sample_;
    std::vector<std::pair<std::wstring PageSetup::*, std::shared_ptr<composia::TextBox>>> fields_;
    std::shared_ptr<ui::ScrollView> scroll_;
    std::vector<composia::Connection> connections_;
    bool refreshing_{};
};
}
