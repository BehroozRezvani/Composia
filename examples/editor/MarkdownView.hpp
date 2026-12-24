#pragma once

#include "Markdown.hpp"
#include "Theme.hpp"
#include <composia/Control.hpp>
#include <functional>

namespace editor {

// Reads a Markdown document as formatted text. Each block is an element that shapes its text
// once for a width, so scrolling and hovering reuse it.
class MarkdownView final : public composia::Element {
public:
    static constexpr std::size_t limit = 256 * 1024;   // Longer documents stay in the syntax view.
    MarkdownView(const Theme&, std::function<void(const std::wstring&)> open);
    void show(std::wstring_view text, float fontSize);
    [[nodiscard]] composia::Element& focus_target() const noexcept { return *scroll_; }
    [[nodiscard]] std::size_t blocks() const noexcept { return column_->children().size(); }

private:
    class BlockView;
    class TableView;
    void paint(composia::ScopedSurfaceDraw&) override;
    const Theme& theme_;
    std::function<void(const std::wstring&)> open_;
    std::shared_ptr<ui::ScrollView> scroll_;
    std::shared_ptr<composia::Element> column_;
};
}
