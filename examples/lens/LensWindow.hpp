#pragma once

#include "Color.hpp"
#include "LensModel.hpp"
#include "LensRenderer.hpp"

#include <composia/Application.hpp>
#include <composia/Controls.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/HostedVisual.hpp>
#include <composia/ScreenCapture.hpp>
#include <composia/SwapChainSurface.hpp>
#include <composia/Timer.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lens {

struct LensTheme {
    composia::controls::StyleTokens controls{};
    std::uint32_t windowBg{};
    std::uint32_t surfaceBg{};
    std::uint32_t cardBg{};
    std::uint32_t border{};
    std::uint32_t subtleBorder{};
    std::uint32_t text{};
    std::uint32_t mutedText{};
    std::uint32_t liveBadge{};
    std::uint32_t frozenBadge{};
    std::uint32_t compareBadge{};
    float textScale{1.0f};
    bool dark{};
    bool highContrast{};

    [[nodiscard]] static LensTheme from(const composia::Appearance&) noexcept;
};

class LensWindow final : public composia::ElementWindow {
public:
    explicit LensWindow(composia::Application&);
    ~LensWindow() override;
    bool start_capture(const composia::capture::GraphicsCaptureItem&);
    const LensModel& model() const noexcept { return model_; }

protected:
    void on_paint() override;
    void on_resize() override;
    void on_graphics_recreated() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    class SurfacePanel;
    class ViewportElement;
    class LaunchOverlay;
    class StatusBarElement;
    class SwatchCardElement;
    class LabelElement;

    explicit LensWindow(composia::Application&, std::shared_ptr<composia::controls::StyleScope> root);

    void build_ui();
    void apply_theme();
    void update_controls();
    void update_history_list();
    void update_viewport_overlay();
    void watch_frames();
    void close_capture() noexcept;

    void choose_capture();
    void picked();
    void cancel_picker() noexcept;
    void stop_capture(std::wstring_view statusMessage);
    void capture_failed(HRESULT hr);
    void next_frame();
    bool pull_capture_frame(IntSize& outSize, std::wstring& outName);

    void freeze_toggle();
    void store_slot(bool slotA);
    void view_slot(bool slotA);
    void toggle_compare();
    void swap_slots();

    void resample_colors();
    void present_viewport();
    void sync_swap_chain_size();

    void copy_color(ColorFormat format);
    void copy_text_to_clipboard(std::wstring_view text, std::wstring_view confirmation);
    void save_current_swatch();
    void show_feedback(std::wstring message);

    bool handle_key_preview(const composia::KeyEvent&);
    void cleanup() noexcept;

    [[nodiscard]] const GpuFrame* primary_gpu_frame() const noexcept;
    [[nodiscard]] const GpuFrame* secondary_gpu_frame() const noexcept;

    std::shared_ptr<composia::controls::StyleScope> root_;
    LensTheme theme_{};
    LensModel model_;
    LensRenderer renderer_;
    composia::SwapChainSurface swapChain_;
    composia::ScreenCapture capture_;

    GpuFrame liveFrame_;
    GpuFrame frozenA_;
    GpuFrame frozenB_;

    composia::capture::GraphicsCapturePicker picker_{nullptr};
    winrt::Windows::Foundation::IAsyncOperation<composia::capture::GraphicsCaptureItem> pickOperation_{nullptr};

    composia::composition::SpriteVisual spriteVisual_{nullptr};
    composia::composition::CompositionRoundedRectangleGeometry viewportClip_{nullptr};

    std::shared_ptr<composia::controls::Command> chooseCommand_;
    std::shared_ptr<composia::controls::Command> stopCommand_;
    std::shared_ptr<composia::controls::Toggle> freezeToggle_;
    std::shared_ptr<composia::controls::Button> storeAButton_;
    std::shared_ptr<composia::controls::Button> storeBButton_;
    std::shared_ptr<composia::controls::Toggle> compareToggle_;
    std::shared_ptr<composia::controls::Toggle> gridToggle_;
    std::shared_ptr<composia::controls::Button> zoomOutButton_;
    std::shared_ptr<composia::controls::Slider> zoomSlider_;
    std::shared_ptr<composia::controls::Button> zoomInButton_;
    std::shared_ptr<LabelElement> zoomReadout_;

    std::shared_ptr<ViewportElement> viewport_;
    std::shared_ptr<composia::HostedVisual> hostedVisual_;
    std::shared_ptr<LaunchOverlay> launchOverlay_;
    std::shared_ptr<StatusBarElement> statusBar_;

    std::shared_ptr<SwatchCardElement> swatchCard_;
    std::shared_ptr<composia::controls::Button> copyHexButton_;
    std::shared_ptr<composia::controls::Button> copyRgbButton_;
    std::shared_ptr<composia::controls::Button> copyHslButton_;
    std::shared_ptr<composia::controls::Button> slotAButton_;
    std::shared_ptr<composia::controls::Button> slotBButton_;
    std::shared_ptr<composia::controls::Button> swapSlotsButton_;
    std::shared_ptr<LabelElement> historyHeading_;
    std::shared_ptr<composia::controls::Button> saveSwatchButton_;
    std::shared_ptr<composia::controls::Button> clearHistoryButton_;
    std::shared_ptr<composia::controls::List> historyList_;

    composia::capture::Direct3D11CaptureFramePool::FrameArrived_revoker frames_;
    composia::capture::GraphicsCaptureItem::Closed_revoker closed_;
    std::shared_ptr<std::atomic_bool> queued_;
    composia::Timer sourceCloseTimer_;
    composia::Timer feedbackTimer_;
    std::vector<composia::Connection> connections_;

    std::wstring feedbackText_;
    std::wstring statusNotice_;
    bool captureSupported_{};
    bool ticking_{};
    bool syncingControls_{};
    bool presentPending_{};
    bool awaitingLiveFrame_{};
    bool captureNeedsDevice_{};
    bool closeAfterPick_{};
    bool launchAttached_{};
    bool cleanedUp_{};
};

} // namespace lens
