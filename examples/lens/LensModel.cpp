#include "LensModel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace lens {
namespace {

constexpr std::array<float, 11> zoomStops{1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f, 24.0f, 32.0f, 48.0f};

} // namespace

IntSize LensModel::reference_size_for_mode(ViewMode mode) const noexcept {
    switch (mode) {
    case ViewMode::empty: return {};
    case ViewMode::live: return liveSize_;
    case ViewMode::frozen_a: return slotA_.populated ? slotA_.size : IntSize{};
    case ViewMode::frozen_b: return slotB_.populated ? slotB_.size : IntSize{};
    case ViewMode::compare_ab:
        if (!slotA_.populated || !slotB_.populated) {
            return {};
        }
        return {std::max(slotA_.size.width, slotB_.size.width), std::max(slotA_.size.height, slotB_.size.height)};
    }
    return {};
}

IntSize LensModel::active_frame_size() const noexcept {
    return reference_size_for_mode(mode_);
}

std::wstring LensModel::active_source_label() const {
    switch (mode_) {
    case ViewMode::empty: return L"No source";
    case ViewMode::live: return liveSourceName_.empty() ? L"Live capture" : liveSourceName_;
    case ViewMode::frozen_a: return slotA_.sourceName.empty() ? L"Frozen A" : slotA_.sourceName;
    case ViewMode::frozen_b: return slotB_.sourceName.empty() ? L"Frozen B" : slotB_.sourceName;
    case ViewMode::compare_ab: return L"Compare A / B";
    }
    return {};
}

IntPoint LensModel::inspected_pixel() const noexcept {
    const auto size = active_frame_size();
    if (size.empty()) {
        return {};
    }
    const int x = std::clamp(static_cast<int>(std::floor(center_.x)), 0, size.width - 1);
    const int y = std::clamp(static_cast<int>(std::floor(center_.y)), 0, size.height - 1);
    return {x, y};
}

void LensModel::on_live_frame(IntSize frameSize, std::wstring_view sourceName) {
    if (frameSize.empty()) {
        return;
    }
    const bool firstFrame = liveSize_.empty();
    const bool sizeChanged = liveSize_ != frameSize;
    liveSize_ = frameSize;
    if (!sourceName.empty()) {
        liveSourceName_ = std::wstring(sourceName);
    }
    if (firstFrame) {
        mode_ = ViewMode::live;
        center_on_pixel({frameSize.width / 2, frameSize.height / 2});
    } else if (sizeChanged && mode_ == ViewMode::live) {
        clamp_center();
    }
}

void LensModel::clear_live_capture() {
    liveSize_ = {};
    liveSourceName_.clear();
    if (mode_ == ViewMode::live) {
        if (slotA_.populated) {
            mode_ = ViewMode::frozen_a;
            clamp_center();
        } else if (slotB_.populated) {
            mode_ = ViewMode::frozen_b;
            clamp_center();
        } else {
            mode_ = ViewMode::empty;
            primaryColor_.reset();
            secondaryColor_.reset();
            hoverPixel_.reset();
        }
    }
}

void LensModel::clear_gpu_frames() {
    liveSize_ = {};
    slotA_ = {};
    slotB_ = {};
    mode_ = ViewMode::empty;
    primaryColor_.reset();
    secondaryColor_.reset();
    hoverPixel_.reset();
}

bool LensModel::store_slot_a(IntSize frameSize, std::wstring_view sourceName) {
    if (frameSize.empty()) {
        return false;
    }
    slotA_ = {true, frameSize, std::wstring(sourceName.empty() ? L"Frozen A" : sourceName)};
    return true;
}

bool LensModel::store_slot_b(IntSize frameSize, std::wstring_view sourceName) {
    if (frameSize.empty()) {
        return false;
    }
    slotB_ = {true, frameSize, std::wstring(sourceName.empty() ? L"Frozen B" : sourceName)};
    return true;
}

bool LensModel::set_mode(ViewMode mode) {
    if (mode == mode_) {
        return true;
    }
    switch (mode) {
    case ViewMode::empty:
        mode_ = ViewMode::empty;
        primaryColor_.reset();
        secondaryColor_.reset();
        hoverPixel_.reset();
        return true;
    case ViewMode::live:
        if (!has_live_frame()) {
            return false;
        }
        mode_ = ViewMode::live;
        secondaryColor_.reset();
        clamp_center();
        return true;
    case ViewMode::frozen_a:
        if (!slotA_.populated) {
            return false;
        }
        mode_ = ViewMode::frozen_a;
        secondaryColor_.reset();
        clamp_center();
        return true;
    case ViewMode::frozen_b:
        if (!slotB_.populated) {
            return false;
        }
        mode_ = ViewMode::frozen_b;
        secondaryColor_.reset();
        clamp_center();
        return true;
    case ViewMode::compare_ab:
        if (!can_compare()) {
            return false;
        }
        mode_ = ViewMode::compare_ab;
        clamp_center();
        return true;
    }
    return false;
}

bool LensModel::toggle_compare() {
    if (mode_ == ViewMode::compare_ab) {
        if (has_live_frame()) {
            return set_mode(ViewMode::live);
        }
        return set_mode(ViewMode::frozen_a);
    }
    return set_mode(ViewMode::compare_ab);
}

bool LensModel::swap_slots() {
    if (!slotA_.populated && !slotB_.populated) {
        return false;
    }
    std::swap(slotA_, slotB_);
    if (mode_ == ViewMode::frozen_a && !slotA_.populated && slotB_.populated) {
        mode_ = ViewMode::frozen_b;
    } else if (mode_ == ViewMode::frozen_b && !slotB_.populated && slotA_.populated) {
        mode_ = ViewMode::frozen_a;
    }
    clamp_center();
    return true;
}

void LensModel::set_zoom(float zoom) {
    if (!std::isfinite(zoom)) {
        return;
    }
    zoom_ = std::clamp(zoom, minZoom, maxZoom);
}

void LensModel::zoom_step(int direction) {
    if (direction > 0) {
        for (const float stop : zoomStops) {
            if (stop > zoom_ + 0.01f) {
                zoom_ = stop;
                return;
            }
        }
        zoom_ = maxZoom;
    } else if (direction < 0) {
        for (auto it = zoomStops.rbegin(); it != zoomStops.rend(); ++it) {
            if (*it < zoom_ - 0.01f) {
                zoom_ = *it;
                return;
            }
        }
        zoom_ = minZoom;
    }
}

void LensModel::zoom_by_wheel(float wheelDetents) {
    if (!std::isfinite(wheelDetents) || std::abs(wheelDetents) < 1e-4f) {
        return;
    }
    const float factor = std::pow(1.25f, wheelDetents);
    float next = std::clamp(zoom_ * factor, minZoom, maxZoom);
    // Snap cleanly to integer zoom levels above 2x so the pixel grid stays crisp.
    if (next >= 2.0f) {
        next = std::round(next);
        if (std::abs(next - zoom_) < 0.5f) {
            next = std::clamp(zoom_ + (wheelDetents > 0 ? 1.0f : -1.0f), minZoom, maxZoom);
        }
    }
    zoom_ = std::clamp(next, minZoom, maxZoom);
}

void LensModel::set_center(FloatPoint center) {
    if (!std::isfinite(center.x) || !std::isfinite(center.y)) {
        return;
    }
    center_ = center;
    clamp_center();
}

void LensModel::center_on_pixel(IntPoint pixel) {
    center_ = {static_cast<float>(pixel.x) + 0.5f, static_cast<float>(pixel.y) + 0.5f};
    clamp_center();
}

void LensModel::reset_view() {
    zoom_ = defaultZoom;
    splitRatio_ = 0.5f;
    const auto size = active_frame_size();
    if (!size.empty()) {
        center_on_pixel({size.width / 2, size.height / 2});
        clamp_center();
    }
}

void LensModel::pan_by_dips(float deltaDipX, float deltaDipY) {
    if (!std::isfinite(deltaDipX) || !std::isfinite(deltaDipY) || active_frame_size().empty()) {
        return;
    }
    // Dragging the canvas right reveals pixels further left.
    center_.x -= deltaDipX / zoom_;
    center_.y -= deltaDipY / zoom_;
    clamp_center();
}

void LensModel::step_pixel(int dx, int dy) {
    const auto size = active_frame_size();
    if (size.empty()) {
        return;
    }
    const auto current = inspected_pixel();
    const int nx = std::clamp(current.x + dx, 0, size.width - 1);
    const int ny = std::clamp(current.y + dy, 0, size.height - 1);
    center_on_pixel({nx, ny});
}

void LensModel::set_split_ratio(float ratio) {
    if (!std::isfinite(ratio)) {
        return;
    }
    splitRatio_ = std::clamp(ratio, minSplit, maxSplit);
}

void LensModel::nudge_split(float delta) {
    set_split_ratio(splitRatio_ + delta);
}

bool LensModel::hit_split_handle(FloatPoint localDip, FloatSize viewportDip) const noexcept {
    if (mode_ != ViewMode::compare_ab || viewportDip.width <= 0.0f || viewportDip.height <= 0.0f) {
        return false;
    }
    const float splitX = viewportDip.width * splitRatio_;
    return std::abs(localDip.x - splitX) <= splitHitHalfWidthDip && localDip.y >= 0.0f && localDip.y <= viewportDip.height;
}

FloatPoint LensModel::dip_to_source(FloatPoint localDip, FloatSize viewportDip) const noexcept {
    return {
        center_.x + (localDip.x - viewportDip.width * 0.5f) / zoom_,
        center_.y + (localDip.y - viewportDip.height * 0.5f) / zoom_,
    };
}

FloatPoint LensModel::source_to_dip(FloatPoint sourcePixel, FloatSize viewportDip) const noexcept {
    return {
        viewportDip.width * 0.5f + (sourcePixel.x - center_.x) * zoom_,
        viewportDip.height * 0.5f + (sourcePixel.y - center_.y) * zoom_,
    };
}

std::optional<IntPoint> LensModel::hit_pixel(FloatPoint localDip, FloatSize viewportDip) const noexcept {
    const auto size = active_frame_size();
    if (size.empty() || viewportDip.width <= 0.0f || viewportDip.height <= 0.0f) {
        return std::nullopt;
    }
    const auto src = dip_to_source(localDip, viewportDip);
    const int px = static_cast<int>(std::floor(src.x));
    const int py = static_cast<int>(std::floor(src.y));
    if (px < 0 || py < 0 || px >= size.width || py >= size.height) {
        return std::nullopt;
    }
    return IntPoint{px, py};
}

void LensModel::set_sampled_colors(std::optional<RgbColor> primary, std::optional<RgbColor> secondary) noexcept {
    primaryColor_ = primary;
    secondaryColor_ = secondary;
}

bool LensModel::record_swatch(RgbColor color, IntPoint pixel, std::wstring_view sourceName) {
    SwatchEntry entry{color, pixel, std::wstring(sourceName)};
    if (!history_.empty() && history_.front().color == entry.color && history_.front().pixel == entry.pixel) {
        return false;
    }
    // Move existing identical RGB color to top so the swatch palette stays tidy without duplicates.
    const auto existing = std::ranges::find_if(history_, [&](const SwatchEntry& item) { return item.color == entry.color; });
    if (existing != history_.end()) {
        history_.erase(existing);
    }
    history_.insert(history_.begin(), std::move(entry));
    if (history_.size() > maxHistory) {
        history_.resize(maxHistory);
    }
    return true;
}

bool LensModel::record_current_swatch() {
    if (!primaryColor_ || active_frame_size().empty()) {
        return false;
    }
    return record_swatch(*primaryColor_, inspected_pixel(), active_source_label());
}

std::optional<Measurement> LensModel::measurement() const noexcept {
    const auto size = active_frame_size();
    const auto inside = [&](IntPoint p) { return p.x >= 0 && p.y >= 0 && p.x < size.width && p.y < size.height; };
    return measurement_ && inside(measurement_->from) && inside(measurement_->to) ? measurement_ : std::nullopt;
}

void LensModel::set_history(std::vector<SwatchEntry> colors) {
    history_ = std::move(colors);
    if (history_.size() > maxHistory) { history_.resize(maxHistory); }
}

void LensModel::clamp_center() {
    const auto size = active_frame_size();
    if (size.empty()) {
        return;
    }
    const float maxX = std::max(0.5f, static_cast<float>(size.width) - 0.001f);
    const float maxY = std::max(0.5f, static_cast<float>(size.height) - 0.001f);
    center_.x = std::clamp(center_.x, 0.0f, maxX);
    center_.y = std::clamp(center_.y, 0.0f, maxY);
}

} // namespace lens
