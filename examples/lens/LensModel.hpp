#pragma once

#include "Color.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lens {

struct IntSize {
    int width{};
    int height{};

    [[nodiscard]] constexpr bool empty() const noexcept { return width <= 0 || height <= 0; }
    bool operator==(const IntSize&) const = default;
};

struct IntPoint {
    int x{};
    int y{};

    bool operator==(const IntPoint&) const = default;
};

struct FloatPoint {
    float x{};
    float y{};

    bool operator==(const FloatPoint&) const = default;
};

struct FloatSize {
    float width{};
    float height{};

    bool operator==(const FloatSize&) const = default;
};

// A rectangle of whole pixels, from the first pressed to the last, both included.
struct Measurement {
    IntPoint from{}, to{};
    [[nodiscard]] IntSize size() const noexcept { return {(to.x > from.x ? to.x - from.x : from.x - to.x) + 1, (to.y > from.y ? to.y - from.y : from.y - to.y) + 1}; }
    bool operator==(const Measurement&) const = default;
};

enum class ViewMode { empty, live, frozen_a, frozen_b, compare_ab };

struct SlotInfo {
    bool populated{};
    IntSize size{};
    std::wstring sourceName;
};

struct SwatchEntry {
    RgbColor color{};
    IntPoint pixel{};
    std::wstring sourceName;

    bool operator==(const SwatchEntry&) const = default;
};

class LensModel {
public:
    static constexpr float minZoom = 1.0f;
    static constexpr float maxZoom = 48.0f;
    static constexpr float defaultZoom = 8.0f;
    static constexpr float minSplit = 0.05f;
    static constexpr float maxSplit = 0.95f;
    static constexpr float splitHitHalfWidthDip = 8.0f;
    static constexpr std::size_t maxHistory = 64;

    [[nodiscard]] ViewMode mode() const noexcept { return mode_; }
    [[nodiscard]] bool has_live_frame() const noexcept { return !liveSize_.empty(); }
    [[nodiscard]] bool has_any_frame() const noexcept { return has_live_frame() || slotA_.populated || slotB_.populated; }
    [[nodiscard]] bool can_compare() const noexcept { return slotA_.populated && slotB_.populated; }
    [[nodiscard]] bool frozen() const noexcept {
        return mode_ == ViewMode::frozen_a || mode_ == ViewMode::frozen_b || mode_ == ViewMode::compare_ab;
    }

    [[nodiscard]] IntSize live_size() const noexcept { return liveSize_; }
    [[nodiscard]] const std::wstring& live_source_name() const noexcept { return liveSourceName_; }
    [[nodiscard]] const SlotInfo& slot_a() const noexcept { return slotA_; }
    [[nodiscard]] const SlotInfo& slot_b() const noexcept { return slotB_; }
    [[nodiscard]] IntSize active_frame_size() const noexcept;
    [[nodiscard]] std::wstring active_source_label() const;

    [[nodiscard]] float zoom() const noexcept { return zoom_; }
    [[nodiscard]] bool show_grid() const noexcept { return showGrid_; }
    [[nodiscard]] FloatPoint center() const noexcept { return center_; }
    [[nodiscard]] IntPoint inspected_pixel() const noexcept;
    [[nodiscard]] float split_ratio() const noexcept { return splitRatio_; }
    [[nodiscard]] std::optional<IntPoint> hover_pixel() const noexcept { return hoverPixel_; }

    [[nodiscard]] std::optional<RgbColor> primary_color() const noexcept { return primaryColor_; }
    [[nodiscard]] std::optional<RgbColor> secondary_color() const noexcept { return secondaryColor_; }
    [[nodiscard]] std::span<const SwatchEntry> history() const noexcept { return history_; }

    // Frame & slot lifecycle
    void on_live_frame(IntSize frameSize, std::wstring_view sourceName);
    void clear_live_capture();
    void clear_gpu_frames(); // Called on device loss: clears GPU-backed frames while keeping user preferences & history.

    bool store_slot_a(IntSize frameSize, std::wstring_view sourceName);
    bool store_slot_b(IntSize frameSize, std::wstring_view sourceName);

    bool set_mode(ViewMode mode);
    bool toggle_compare();
    bool swap_slots();

    // Navigation & zoom
    void set_zoom(float zoom);
    void zoom_step(int direction);
    void zoom_by_wheel(float wheelDetents);
    void set_show_grid(bool show) noexcept { showGrid_ = show; }
    void toggle_grid() noexcept { showGrid_ = !showGrid_; }

    void set_center(FloatPoint center);
    void center_on_pixel(IntPoint pixel);
    void reset_view();
    void pan_by_dips(float deltaDipX, float deltaDipY);
    void step_pixel(int dx, int dy);

    void set_split_ratio(float ratio);
    void nudge_split(float delta);
    [[nodiscard]] bool hit_split_handle(FloatPoint localDip, FloatSize viewportDip) const noexcept;

    // Coordinate mapping in DIPs (zoom is DIPs per source pixel so UI scale stays consistent across DPIs).
    [[nodiscard]] FloatPoint dip_to_source(FloatPoint localDip, FloatSize viewportDip) const noexcept;
    [[nodiscard]] FloatPoint source_to_dip(FloatPoint sourcePixel, FloatSize viewportDip) const noexcept;
    [[nodiscard]] std::optional<IntPoint> hit_pixel(FloatPoint localDip, FloatSize viewportDip) const noexcept;
    void set_hover_pixel(std::optional<IntPoint> pixel) noexcept { hoverPixel_ = pixel; }

    // Kept while the picture keeps its size.
    void measure(IntPoint from, IntPoint to) noexcept { measurement_ = {from, to}; }
    void clear_measurement() noexcept { measurement_.reset(); }
    [[nodiscard]] std::optional<Measurement> measurement() const noexcept;

    // Color inspection & history
    void set_sampled_colors(std::optional<RgbColor> primary, std::optional<RgbColor> secondary = std::nullopt) noexcept;
    bool record_swatch(RgbColor color, IntPoint pixel, std::wstring_view sourceName);
    bool record_current_swatch();
    void clear_history() noexcept { history_.clear(); }
    void set_history(std::vector<SwatchEntry> colors);   // At most maxHistory, newest first.

private:
    void clamp_center();
    [[nodiscard]] IntSize reference_size_for_mode(ViewMode mode) const noexcept;

    ViewMode mode_{ViewMode::empty};
    IntSize liveSize_{};
    std::wstring liveSourceName_;
    SlotInfo slotA_{};
    SlotInfo slotB_{};

    float zoom_{defaultZoom};
    bool showGrid_{true};
    FloatPoint center_{};
    float splitRatio_{0.5f};
    std::optional<IntPoint> hoverPixel_;
    std::optional<Measurement> measurement_;

    std::optional<RgbColor> primaryColor_;
    std::optional<RgbColor> secondaryColor_;
    std::vector<SwatchEntry> history_;
};

} // namespace lens
