#include "MarkdownView.hpp"
#include <composia/ElementAccessibility.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/Application.hpp>
#include <algorithm>
#include <array>
#include <cmath>

using namespace composia;
using Kind = ElementLayout::Kind;

namespace editor {
namespace {
constexpr std::array headingScale{2.f, 1.6f, 1.3f, 1.15f, 1.f, .9f};

// A block's text with its spans. Links take their color at each paint, because a brush lives
// only as long as the drawing scope.
class RichText {
public:
    void set(Inline content, float size, bool bold, bool mono) {
        content_ = std::move(content);
        size_ = size;
        bold_ = bold;
        mono_ = mono;
        layout_.reset();
    }
    TextLayout& layout(IDWriteFactory7* factory, float width) {
        if (!layout_) {
            layout_.emplace(factory, content_.text, size_, bold_ ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                mono_ ? L"Consolas" : L"Segoe UI");
            auto* text = layout_->layout().get();
            for (const auto& span : content_.spans) {
                const DWRITE_TEXT_RANGE range{static_cast<UINT32>(span.start), static_cast<UINT32>(span.length)};
                if (span.style & Inline::bold) { THROW_IF_FAILED(text->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range)); }
                if (span.style & Inline::italic) { THROW_IF_FAILED(text->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range)); }
                if (span.style & Inline::struck) { THROW_IF_FAILED(text->SetStrikethrough(TRUE, range)); }
                if (span.style & Inline::code) { THROW_IF_FAILED(text->SetFontFamilyName(L"Consolas", range)); }
                if (!span.link.empty()) { THROW_IF_FAILED(text->SetUnderline(TRUE, range)); }
            }
        }
        layout_->resize(std::max(1.f, width), 1'000'000.f);
        return *layout_;
    }
    layout::Size measure(IDWriteFactory7* factory, float width) {
        const auto m = layout(factory, std::isfinite(width) ? width : 100'000.f).metrics();
        return {std::ceil(m.widthIncludingTrailingWhitespace) + 1, std::ceil(m.height)};
    }
    void draw(ScopedSurfaceDraw& draw, float x, float y, float width, std::uint32_t ink, std::uint32_t accent, const Inline::Span* current) {
        auto* text = layout(draw.text_factory().get(), width).layout().get();
        const auto color = [&](IUnknown* brush) {
            for (const auto& span : content_.spans) {
                if (!span.link.empty()) { THROW_IF_FAILED(text->SetDrawingEffect(brush, {static_cast<UINT32>(span.start), static_cast<UINT32>(span.length)})); }
            }
        };
        color(draw.solid_brush(accent));
        const auto release = wil::scope_exit([&] { try { color(nullptr); } catch (...) { LOG_CAUGHT_EXCEPTION(); } });
        if (current) {
            for (const auto& r : boxes(*current, x, y)) { draw.context()->DrawRectangle(r, draw.solid_brush(ink), 1); }
        }
        draw.context()->DrawTextLayout({x, y}, text, draw.solid_brush(ink));
    }
    std::vector<D2D1_RECT_F> boxes(const Inline::Span& span, float x, float y) const {
        std::array<DWRITE_HIT_TEST_METRICS, 16> hits{};
        UINT32 count{};
        std::vector<D2D1_RECT_F> found;
        if (!layout_ || FAILED(layout_->layout()->HitTestTextRange(static_cast<UINT32>(span.start), static_cast<UINT32>(span.length), x, y,
                hits.data(), static_cast<UINT32>(hits.size()), &count))) { return found; }
        for (UINT32 i = 0; i < count; ++i) { found.push_back({hits[i].left - 1, hits[i].top, hits[i].left + hits[i].width + 1, hits[i].top + hits[i].height}); }
        return found;
    }
    const Inline::Span* link_at(float x, float y) const {
        for (const auto& span : content_.spans) {
            if (span.link.empty()) { continue; }
            for (const auto& r : boxes(span, 0, 0)) { if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) { return &span; } }
        }
        return nullptr;
    }
    [[nodiscard]] const Inline& content() const noexcept { return content_; }
private:
    Inline content_;
    float size_{14};
    bool bold_{}, mono_{};
    std::optional<TextLayout> layout_;
};
}

class MarkdownView::BlockView final : public Element {
public:
    BlockView(const Theme& theme, IDWriteFactory7* factory, Block block, float size, const std::function<void(const std::wstring&)>& open)
        : theme_(theme), factory_(factory), block_(std::move(block)), size_(size), open_(open) {
        const bool heading = block_.kind == Block::Kind::heading;
        if (heading) { size_ *= headingScale[static_cast<std::size_t>(block_.level) - 1]; }
        text_.set(block_.content, size_, heading, block_.kind == Block::Kind::code);
        for (std::size_t i = 0; i < block_.content.spans.size(); ++i) { if (!block_.content.spans[i].link.empty()) { links_.push_back(i); } }
        set_focusable(!links_.empty());
        if (block_.kind == Block::Kind::rule) { return; }
        ElementAccessibility a;
        a.name = (block_.marker.empty() || block_.marker == L"\u2022" ? L"" : block_.marker + L" ") + block_.content.text;
        a.controlType = heading ? UIA_HeaderControlTypeId : block_.kind == Block::Kind::item ? UIA_ListItemControlTypeId :
            links_.empty() ? UIA_TextControlTypeId : UIA_HyperlinkControlTypeId;
        a.level = heading ? block_.level : block_.kind == Block::Kind::item ? block_.level + 1 : 0;
        if (!links_.empty()) { a.invoke = [this] { follow(); }; }
        set_accessibility(std::move(a));
    }
private:
    [[nodiscard]] float left() const noexcept {
        return block_.kind == Block::Kind::item ? size_ * 1.7f * static_cast<float>(block_.level + 1) : block_.kind == Block::Kind::quote ? size_ * 1.2f :
            block_.kind == Block::Kind::code ? 14.f : 0.f;
    }
    [[nodiscard]] float above() const noexcept {
        return block_.kind == Block::Kind::heading ? size_ * .5f : block_.kind == Block::Kind::item ? 1.f : block_.kind == Block::Kind::code ? 14.f : 5.f;
    }
    [[nodiscard]] float below() const noexcept { return block_.kind == Block::Kind::heading ? 4.f : above(); }
    [[nodiscard]] float right() const noexcept { return block_.kind == Block::Kind::code ? 14.f : 0.f; }

    layout::Size measure_content(layout::Size available) const override {
        if (block_.kind == Block::Kind::rule) { return {40, 21}; }
        const auto text = text_.measure(factory_, available.width - left() - right());
        return {text.width + left() + right(), text.height + above() + below()};
    }
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        const auto& t = theme_.tokens;
        const auto ink = block_.kind == Block::Kind::quote ? theme_.muted : t.foreground;
        if (block_.kind == Block::Kind::rule) { dc->FillRectangle({0, 10, b.width, 11}, draw.solid_brush(t.border)); return; }
        if (block_.kind == Block::Kind::quote) { dc->FillRoundedRectangle({{2, 2, 5, b.height - 2}, 1.5f, 1.5f}, draw.solid_brush(t.accent)); }
        if (block_.kind == Block::Kind::code) { dc->FillRoundedRectangle({{0, 3, b.width, b.height - 3}, 5, 5}, draw.solid_brush(t.foreground, .06f)); }
        if (block_.kind == Block::Kind::item) {
            const bool task = block_.marker == L"\u2610" || block_.marker == L"\u2611";
            const auto marker = !task ? block_.marker : std::wstring(1, block_.marker == L"\u2611" ? glyph::ticked : glyph::box);
            marker_.draw(draw, marker, {left() - size_ * 1.7f, above(), size_ * 1.45f, size_ * 1.35f}, theme_.muted, {.size = size_, .icon = task, .align = Label::Align::right});
        }
        const auto* current = focus_visible() ? &block_.content.spans[links_[link_]] : nullptr;
        text_.draw(draw, left(), above(), b.width - left() - right(), ink, theme_.link, current);
    }
    [[nodiscard]] std::optional<Cursor> cursor_at(layout::Point p) const override {
        return text_.link_at(p.x - left(), p.y - above()) ? Cursor::hand : Cursor::arrow;
    }
    bool on_pointer(const PointerEvent& e) override {
        if (e.kind != PointerEvent::Kind::up || e.button != PointerEvent::Button::left) { return false; }
        const auto* span = text_.link_at(e.position.x - left(), e.position.y - above());
        if (!span) { return false; }
        // Copied: the handler can replace the document that holds this block.
        const auto open = open_;
        const auto address = span->link;
        open(address);
        return true;
    }
    bool on_key(const KeyEvent& e) override {
        if (!e.down || links_.empty()) { return false; }
        if (e.key == VK_RETURN || e.key == VK_SPACE) { follow(); return true; }
        if ((e.key == VK_LEFT || e.key == VK_RIGHT) && links_.size() > 1) {
            link_ = (link_ + (e.key == VK_RIGHT ? 1 : links_.size() - 1)) % links_.size();
            invalidate();
            return true;
        }
        return false;
    }
    void on_focus_changed(bool) override { invalidate(); }
    void follow() {
        const auto open = open_;
        const auto address = block_.content.spans[links_[link_]].link;
        open(address);
    }
    const Theme& theme_;
    IDWriteFactory7* factory_;
    Block block_;
    float size_;
    const std::function<void(const std::wstring&)>& open_;
    std::vector<std::size_t> links_;
    std::size_t link_{};
    mutable RichText text_;
    Label marker_;
};

class MarkdownView::TableView final : public Element {
public:
    TableView(const Theme& theme, IDWriteFactory7* factory, Block block, float size) : theme_(theme), factory_(factory) {
        std::wstring name;
        for (std::size_t row = 0; row < block.rows.size(); ++row) {
            auto& cells = cells_.emplace_back(block.rows[row].size());
            for (std::size_t i = 0; i < cells.size(); ++i) {
                name += (i ? L", " : row ? L"; " : L"") + block.rows[row][i].text;
                cells[i].set(std::move(block.rows[row][i]), size, row == 0, false);
            }
        }
        set_accessibility({.name = std::move(name), .controlType = UIA_TableControlTypeId});
    }
private:
    static constexpr float across = 12, down = 7;
    // Columns take their natural width and share what is missing in proportion.
    void fit(float width) const {
        if (width == width_ && !columns_.empty()) { return; }
        width_ = width;
        columns_.assign(cells_.front().size(), 0);
        for (auto& row : cells_) {
            for (std::size_t i = 0; i < row.size(); ++i) { columns_[i] = std::max(columns_[i], row[i].measure(factory_, INFINITY).width + 2 * across); }
        }
        float total{};
        for (const float column : columns_) { total += column; }
        if (total > width) { for (float& column : columns_) { column = std::max(2 * across + 12, column * width / total); } }
        heights_.clear();
        for (auto& row : cells_) {
            float height{};
            for (std::size_t i = 0; i < row.size(); ++i) { height = std::max(height, row[i].measure(factory_, columns_[i] - 2 * across).height + 2 * down); }
            heights_.push_back(height);
        }
    }
    layout::Size measure_content(layout::Size available) const override {
        fit(std::isfinite(available.width) ? available.width : 100'000.f);
        layout::Size size{1, 13};
        for (const float column : columns_) { size.width += column; }
        for (const float height : heights_) { size.height += height; }
        return size;
    }
    void paint(ScopedSurfaceDraw& draw) override {
        fit(bounds().width);
        auto* dc = draw.context().get();
        auto* line = draw.solid_brush(theme_.tokens.border);
        float width{}, y = 6;
        for (const float column : columns_) { width += column; }
        dc->FillRectangle({0, y, width, y + heights_.front()}, draw.solid_brush(theme_.tokens.foreground, .06f));
        for (std::size_t row = 0; row < cells_.size(); ++row) {
            float x{};
            for (std::size_t i = 0; i < columns_.size(); ++i) {
                cells_[row][i].draw(draw, x + across, y + down, columns_[i] - 2 * across, theme_.tokens.foreground, theme_.link, nullptr);
                dc->DrawRectangle({x + .5f, y + .5f, x + columns_[i] + .5f, y + heights_[row] + .5f}, line);
                x += columns_[i];
            }
            y += heights_[row];
        }
    }
    const Theme& theme_;
    IDWriteFactory7* factory_;
    mutable std::vector<std::vector<RichText>> cells_;
    mutable std::vector<float> columns_, heights_;
    mutable float width_{-1};
};

MarkdownView::MarkdownView(const Theme& theme, std::function<void(const std::wstring&)> open)
    : theme_(theme), open_(std::move(open)), scroll_(std::make_shared<ui::ScrollView>(L"Formatted document")),
      column_(std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .padding = {24, 14, 28, 32}})) {
    scroll_->set_content(column_);
    add(scroll_);
}

void MarkdownView::show(std::wstring_view text, float fontSize) {
    while (!column_->children().empty()) { column_->remove(*column_->children().back()); }
    scroll_->set_scroll_offset(0);
    auto* factory = host_window()->application().graphics().text_factory().get();
    for (auto& block : parse_markdown(text)) {
        if (block.kind == Block::Kind::table) { column_->add(std::make_shared<TableView>(theme_, factory, std::move(block), fontSize)); }
        else { column_->add(std::make_shared<BlockView>(theme_, factory, std::move(block), fontSize, open_)); }
    }
}

void MarkdownView::paint(ScopedSurfaceDraw& draw) {
    draw.context()->FillRectangle({0, 0, bounds().width, bounds().height}, draw.solid_brush(theme_.page));
}
}
