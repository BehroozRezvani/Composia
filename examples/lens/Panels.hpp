#pragma once

#include "LensModel.hpp"
#include "Theme.hpp"
#include <composia/List.hpp>
#include <memory>
#include <string>

namespace lens {

// The parts around the picture. Each reads the model when it paints. The window invalidates
// the ones a change concerns.
class Panel final : public composia::Element {
public:
    Panel(const LensTheme& theme, composia::ElementLayout layout, bool lineBelow) : Element(layout), theme_(theme), lineBelow_(lineBelow) {}
private:
    void paint(composia::ScopedSurfaceDraw&) override;
    const LensTheme& theme_;
    bool lineBelow_;
};

class Heading final : public composia::Element {
public:
    Heading(const LensTheme& theme, std::wstring text, Text::Style style, bool muted) : theme_(theme), text_(std::move(text)), style_(style), muted_(muted) {}
    void set_text(std::wstring);
private:
    void paint(composia::ScopedSurfaceDraw&) override;
    const LensTheme& theme_;
    std::wstring text_;
    Text::Style style_;
    bool muted_;
    Text label_;
};

// What the window shows before there is a picture.
class Launch final : public composia::Element {
public:
    Launch(const LensTheme&, bool supported, std::shared_ptr<ui::Button> choose, std::shared_ptr<ui::Button> follow);
private:
    void paint(composia::ScopedSurfaceDraw&) override;
    const LensTheme& theme_;
    bool supported_;
    Text title_, detail_, hints_;
};

class StatusBar final : public composia::Element {
public:
    StatusBar(const LensTheme& theme, const LensModel& model) : theme_(theme), model_(model) { set_preferred_size({0, 28}); }
    void set_notice(std::wstring text) { notice_ = std::move(text); invalidate(); }     // Until the next one.
    void set_feedback(std::wstring text) { feedback_ = std::move(text); invalidate(); } // Over the notice, for a moment.
    [[nodiscard]] const std::wstring& notice() const noexcept { return notice_; }
private:
    void paint(composia::ScopedSurfaceDraw&) override;
    const LensTheme& theme_;
    const LensModel& model_;
    std::wstring notice_, feedback_;
    Text badge_, left_, right_;
};

// The sampled color, or both sides of a comparison with their contrast.
class SwatchCard final : public composia::Element {
public:
    SwatchCard(const LensTheme& theme, const LensModel& model) : theme_(theme), model_(model) { set_preferred_size({0, 118}); }
private:
    void paint(composia::ScopedSurfaceDraw&) override;
    const LensTheme& theme_;
    const LensModel& model_;
    Text first_, second_, third_, fourth_;
};

[[nodiscard]] ui::Control::Renderer slider_renderer(const LensTheme*);
[[nodiscard]] ui::Control::Renderer copy_renderer(const LensTheme*, const LensModel*, ColorFormat, std::wstring tag);
[[nodiscard]] ui::Control::Renderer slot_renderer(const LensTheme*, const LensModel*, bool slotA);
[[nodiscard]] ui::Control::Renderer history_renderer(const LensTheme*, const LensModel*);
[[nodiscard]] ui::List::RowRenderer history_row_renderer(const LensTheme*, const LensModel*);
// WCAG's name for a contrast ratio of normal text.
[[nodiscard]] std::wstring_view contrast_grade(double ratio) noexcept;
}
