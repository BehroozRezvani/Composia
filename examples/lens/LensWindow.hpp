#pragma once

#include "LensModel.hpp"
#include "LensRenderer.hpp"
#include "Palette.hpp"
#include "Panels.hpp"
#include "Viewport.hpp"
#include <composia/Application.hpp>
#include <composia/Controls.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/Lifetime.hpp>
#include <composia/ScreenCapture.hpp>
#include <composia/SwapChainSurface.hpp>
#include <composia/Text.hpp>
#include <composia/Timer.hpp>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace lens {

class LensWindow final : public composia::ElementWindow {
public:
    // Saved colors are kept in the file. Without one they last until the window closes.
    explicit LensWindow(composia::Application&, std::filesystem::path palette = {});
    ~LensWindow() override;

    bool start_capture(const composia::capture::GraphicsCaptureItem&);
    // Magnifies whatever is under the pointer, on any monitor, while other programs keep the
    // keyboard. Ctrl+Alt+Space freezes and resumes from anywhere.
    void follow_pointer(bool);
    [[nodiscard]] bool following() const noexcept { return following_; }
    [[nodiscard]] const LensModel& model() const noexcept { return model_; }
    // The frame on view as a PNG, and the saved colors. Ask with the system dialog without a path.
    void save_image(std::filesystem::path = {});
    void save_palette(std::filesystem::path = {});

private:
    LensWindow(composia::Application&, std::filesystem::path, std::shared_ptr<ui::StyleScope> root);

    // Layout.
    void build();
    std::shared_ptr<composia::Element> build_toolbar();
    std::shared_ptr<composia::Text> caption(std::wstring text, composia::Text::Style, bool muted = true);
    std::shared_ptr<composia::Element> build_inspector();
    void apply_theme();
    void refresh();              // Every control, after a command or a new source.
    void refresh_color();        // Only what shows the sampled color.
    void refresh_history();
    void keep_history();
    void refresh_view();         // The picture moved or zoomed.

    // Capture.
    void choose_source();
    void picked();
    void cancel_picker() noexcept;
    void capture_monitor(HMONITOR);
    void track_pointer();
    [[nodiscard]] bool same_picture();
    void stop(std::wstring notice);
    void failed(HRESULT);
    void close_capture() noexcept;
    void watch_frames();
    void next_frame();
    bool take_frame(IntSize&, std::wstring& name);

    // Frames and colors.
    void freeze();
    void store(bool slotA);
    void view(bool slotA);
    void compare();
    void swap();
    void sample();
    void present();
    void fit_swap_chain();
    void copy(ColorFormat);
    void copy_text(const std::wstring&);
    void save_color();
    void set_measuring(bool);
    void feedback(std::wstring);
    [[nodiscard]] const GpuFrame* primary() const noexcept;
    [[nodiscard]] const GpuFrame* secondary() const noexcept;

    bool on_shortcut(const composia::KeyEvent&);
    void release() noexcept;
    void on_paint() override;
    void on_resize() override;
    void on_graphics_recreated() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;

    std::filesystem::path file_;
    std::shared_ptr<ui::StyleScope> root_;
    LensTheme theme_;
    LensModel model_;
    LensRenderer renderer_;
    composia::SwapChainSurface swapChain_;
    composia::ScreenCapture capture_;
    GpuFrame live_, frozenA_, frozenB_;

    composia::capture::GraphicsCapturePicker picker_{nullptr};
    winrt::Windows::Foundation::IAsyncOperation<composia::capture::GraphicsCaptureItem> picking_{nullptr};
    composia::capture::Direct3D11CaptureFramePool::FrameArrived_revoker frames_;
    composia::capture::GraphicsCaptureItem::Closed_revoker closed_;
    std::shared_ptr<std::atomic_bool> queued_;   // One wake-up at a time from the capture thread.
    HMONITOR monitor_{};
    LensRenderer::Pixels seen_;                  // What following last drew, and from where.
    FloatPoint seenAt_{};

    std::shared_ptr<ui::Command> choose_, stop_, saveImage_, savePalette_;
    std::shared_ptr<ui::Toggle> follow_, freeze_, compare_, grid_, measure_;
    std::shared_ptr<ui::Button> storeA_, storeB_, zoomOut_, zoomIn_, slotA_, slotB_, swap_, save_, clear_;
    std::vector<std::shared_ptr<ui::Button>> copies_;
    std::shared_ptr<ui::Slider> zoom_;
    struct Caption { std::shared_ptr<composia::Text> text; composia::Text::Style style; bool muted; };
    std::vector<Caption> captions_;              // Every label, and how it looks at the usual text size.
    std::shared_ptr<composia::Text> zoomText_, historyHeading_;
    std::shared_ptr<Viewport> viewport_;
    std::shared_ptr<composia::Panel> launch_;
    std::shared_ptr<StatusBar> status_;
    std::shared_ptr<SwatchCard> card_;
    std::shared_ptr<ui::List> history_;

    composia::Timer sourceGone_, feedbackEnd_;
    std::vector<composia::Connection> connections_;
    composia::Lifetime lifetime_;
    std::jthread writer_, keeper_;   // Encode a saved image, and keep the colors.
    bool supported_{}, following_{}, refreshing_{}, presentPending_{}, awaitingFrame_{}, needsDevice_{}, inFrame_{}, closeAfterPick_{}, released_{};
};
}
