#pragma once

#include "Text.hpp"
#include "Theme.hpp"
#include <functional>

namespace editor {

struct FindOptions {
    bool matchCase{}, wholeWord{}, wrapAround{true};
    bool operator==(const FindOptions&) const = default;
};

// The next match of a query in a document from its selection. Offsets are Rich Edit's own.
struct Match {
    composia::TextBox::Selection range;
    bool wrapped{};
};
[[nodiscard]] std::optional<Match> find_match(composia::TextBox&, const std::wstring& query, bool forward, const FindOptions&);
// Replaces every match in one undoable edit and returns their number.
std::size_t replace_matches(composia::TextBox&, const std::wstring& query, std::wstring_view replacement, const FindOptions&);
[[nodiscard]] bool selection_matches(composia::TextBox&, const std::wstring& query, const FindOptions&);

// The card over the top of the document. It only collects input. The window searches.
class FindBar final : public Panel {
public:
    struct Actions {
        std::function<void(bool forward)> find;
        std::function<void()> replace, replaceAll, close;
        std::function<void(bool)> expand;
        std::function<void(composia::layout::Rect anchor)> options;
    };
    FindBar(const Theme&, IDWriteFactory7*, Actions);
    [[nodiscard]] composia::TextBox& query() noexcept { return *query_; }
    [[nodiscard]] composia::TextBox& replacement() noexcept { return *replacement_; }
    [[nodiscard]] bool replacing() const noexcept { return replacing_; }
    void set_replacing(bool);
    void set_message(std::wstring text) { message_->set_text(std::move(text)); }
    [[nodiscard]] const std::wstring& message() const noexcept { return message_->text(); }
    void restyle();
    [[nodiscard]] float height() const noexcept;

private:
    void update_expander();
    std::shared_ptr<composia::TextBox> query_, replacement_;
    std::shared_ptr<composia::Element> second_;
    std::shared_ptr<ui::Button> expand_, options_;
    std::shared_ptr<Caption> message_;
    composia::Connection queryChanged_, replacementChanged_;
    bool replacing_{};
};

// Ctrl+G: a line number and a button.
class GoToBar final : public Panel {
public:
    GoToBar(const Theme&, IDWriteFactory7*, std::function<void()> go, std::function<void()> close);
    [[nodiscard]] composia::TextBox& line() noexcept { return *line_; }
    void set_message(std::wstring text) { message_->set_text(std::move(text)); }
    [[nodiscard]] const std::wstring& message() const noexcept { return message_->text(); }
    void restyle();
private:
    std::shared_ptr<composia::TextBox> line_;
    std::shared_ptr<Caption> label_, message_;
    composia::Connection changed_;
};

// Draws and drives a scrollbar over a document from the ranges Rich Edit keeps.
class Scrollbar final : public composia::Element {
public:
    static constexpr float breadth = 14;
    Scrollbar(const Theme& theme, composia::layout::Axis axis) : theme_(theme), axis_(axis) {}
    void attach(std::shared_ptr<composia::TextBox> field) { field_ = std::move(field); invalidate(); }
    struct Range { float limit{}, position{}, page{}; };
    [[nodiscard]] Range range() const;
    void scroll_to(float position);

private:
    struct Thumb { float start, length; };
    [[nodiscard]] std::optional<Thumb> thumb() const;
    [[nodiscard]] float along(composia::layout::Point p) const noexcept { return axis_ == composia::layout::Axis::vertical ? p.y : p.x; }
    void paint(composia::ScopedSurfaceDraw&) override;
    bool on_pointer(const composia::PointerEvent&) override;
    void on_hover_changed(bool) override { invalidate(); }
    void on_capture_lost() noexcept override { grab_.reset(); }
    const Theme& theme_;
    composia::layout::Axis axis_;
    std::shared_ptr<composia::TextBox> field_;
    std::optional<float> grab_;
};
}
