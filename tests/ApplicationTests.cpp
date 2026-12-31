#include <composia/Application.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/Log.hpp>
#include "TestHooks.hpp"
#include "support/TestSupport.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// The Application and its graphics device: device replacement, with failures injected at the
// points TestHooks.hpp defines (a replacement either completes or changes nothing), the
// fallback to WARP, shutdown, callback errors, and the UI thread rule.
using namespace composia;
using testing::require;

namespace {
// The Direct2D objects belong together: the context to the device, the device to the factory.
void require_consistent(GraphicsDevice& graphics) {
    wil::com_ptr<ID2D1Device> contextDevice;
    graphics.d2d_context()->GetDevice(contextDevice.put());
    wil::com_ptr<ID2D1Factory> deviceFactory;
    graphics.d2d_device()->GetFactory(deviceFactory.put());
    require(contextDevice.query<IUnknown>().get() == graphics.d2d_device().query<IUnknown>().get(), "The Direct2D context belongs to another device");
    require(deviceFactory.query<IUnknown>().get() == graphics.d2d_factory().query<IUnknown>().get(), "The Direct2D device belongs to another factory");
    require(graphics.d3d_context() && graphics.text_factory() && graphics.composition_device(), "A graphics object is missing");
}

int transaction(const testing::Options&) {
    Application app{true};
    auto& graphics = app.graphics();
    require(graphics.generation() == 1, "The first device is not generation 1");
    require_consistent(graphics);
    unsigned notifications{};
    auto connection = graphics.on_recreated([&](auto) { ++notifications; });
    for (auto point : {detail::FailurePoint::deviceCreated, detail::FailurePoint::removalRegistered, detail::FailurePoint::compositionSwitch}) {
        const auto device = graphics.d3d_device();
        const auto d2d = graphics.d2d_device().query<IUnknown>();
        const auto event = graphics.removed_event();
        const auto generation = graphics.generation();
        detail::failurePoint = point;
        require(testing::rejects(E_OUTOFMEMORY, [&] { graphics.recreate(); }), "Device replacement did not expose the injected failure");
        require(graphics.d3d_device().get() == device.get(), "Failed replacement changed the D3D device");
        require(graphics.removed_event() == event, "Failed replacement changed the removal subscription");
        require(graphics.generation() == generation && notifications == 0, "Failed replacement was published");
        wil::com_ptr<IUnknown> renderingDevice;
        THROW_IF_FAILED(graphics.composition_device().as<ABI::Windows::UI::Composition::ICompositionGraphicsDeviceInterop>()
            ->GetRenderingDevice(renderingDevice.put()));
        require(renderingDevice.query<IUnknown>().get() == d2d.get(), "Composition was switched before commit");
    }
    const auto previousContext = graphics.d2d_context().get();
    graphics.recreate();
    require(notifications == 1 && graphics.generation() == 2, "Recovery did not notify its consumer");
    require(graphics.d2d_context().get() != previousContext, "Recovery kept the old Direct2D context");
    require_consistent(graphics);
    connection.disconnect();
    graphics.recreate();
    require(notifications == 1, "Disconnected recovery callback was invoked");
    app.close();
    return 0;
}

int repeated_recovery(const testing::Options&) {
    Application app{true};
    const auto first = app.graphics().generation();
    unsigned notifications{};
    auto connection = app.graphics().on_recreated([&](auto generation) {
        ++notifications;
        require(generation == first + notifications, "Consumer saw an inconsistent generation");
        require(app.graphics().d3d_device()->GetDeviceRemovedReason() == S_OK, "Replacement device is unhealthy");
    });
    for (int index = 0; index != 8; ++index) {
        int attempts{};
        app.render([&] { if (++attempts == 1) { throw winrt::hresult_error(DXGI_ERROR_DEVICE_REMOVED); } });
        require(attempts == 2, "Recovery did not retry drawing exactly once");
    }
    require(notifications == 8, "Repeated recovery lost notifications");
    for (const auto error : {DXGI_ERROR_DEVICE_RESET, DXGI_ERROR_DEVICE_HUNG, D2DERR_RECREATE_TARGET}) {
        int attempts{};
        app.render([&] { if (++attempts == 1) { THROW_HR(error); } });
        require(attempts == 2, "A device loss reported through WIL was not retried");
    }
    {
        // A resize during WM_PAINT must participate in the same retry as drawing.
        auto root = std::make_shared<Element>();
        ElementWindow window{app, L"Resize recovery", 200, 100, root};
        const auto client = window.client_pixels();
        auto& target = window.composition_target();
        target.resize({client.cx + 1, client.cy}, window.dpi());
        const auto generation = app.graphics().generation();
        detail::failurePoint = detail::FailurePoint::surfaceResize;
        SendMessageW(window.hwnd(), WM_PAINT, 0, 0);
        window.rethrow_callback_error();
        require(app.graphics().generation() == generation + 1 &&
                target.logical_size().x == static_cast<float>(client.cx) / window.scale() && root->bounds().width == target.logical_size().x,
                "Paint did not recover and resize the surface to match the layout");
    }
    require(!app.graphics().is_device_loss(E_FAIL) && !app.graphics().is_device_loss(E_OUTOFMEMORY), "An ordinary error counted as device loss");
    app.close();
    return 0;
}

int failed_recovery(const testing::Options&) {
    Application app{true};
    auto generation = app.graphics().generation();
    int attempts{};
    require(testing::rejects(DXGI_ERROR_DEVICE_REMOVED, [&] { app.render([&] { ++attempts; throw winrt::hresult_error(DXGI_ERROR_DEVICE_REMOVED); }); }) &&
        attempts == 2 && app.graphics().generation() == generation + 1, "Persistent device loss did not stop after one recovery");
    generation = app.graphics().generation();
    detail::failurePoint = detail::FailurePoint::removalRegistered;
    require(testing::rejects(E_OUTOFMEMORY, [&] { app.render([] { throw winrt::hresult_error(DXGI_ERROR_DEVICE_REMOVED); }); }) &&
        app.graphics().generation() == generation, "Failed recovery corrupted published state");
    bool failed{};
    try { app.render([] { throw std::runtime_error("application error"); }); }
    catch (const std::runtime_error& error) { failed = std::string_view{error.what()} == "application error"; }
    require(failed && app.graphics().generation() == generation, "Unrelated exception triggered device recovery");
    app.close();
    require(testing::throws<std::logic_error>([&] { app.render([] {}); }), "A closed application accepted drawing");
    require(testing::throws<std::logic_error>([&] { (void)app.graphics(); }), "A closed application returned its graphics");
    return 0;
}

// One Application after another on the same thread: after a normal shutdown, and after a failure
// while one was being built, which undoes what was built.
int sequential(const testing::Options&) {
    const auto use = [](Application& app) {
        require(app.graphics().generation() == 1, "A later application did not start");
        {
            Window window{app, L"A later application", 100, 100};
            require(window.hwnd() != nullptr && app.post([] {}), "A later application does not work");
        }
        app.close();
    };
    for (int round = 0; round != 2; ++round) {
        Application app{true};
        use(app);
    }
    detail::failurePoint = detail::FailurePoint::deviceCreated;
    require(testing::rejects(E_OUTOFMEMORY, [] { Application failed{true}; }), "A failure while building the application was not reported");
    Application app{true};
    use(app);
    return 0;
}

// Without a hardware device, the application runs on WARP, reports why, and can recover to
// hardware when DXGI adapters change without disturbing surfaces while hardware stays unavailable.
int hardware_fallback(const testing::Options&) {
    {
        // Explicit forceWarp never watches adapters or switches away from software rendering.
        Application forced{true};
        require(forced.graphics().software() && forced.graphics().adapters_changed_event() == nullptr,
            "forceWarp did not report software or unexpectedly watched adapters");
        require(!forced.graphics().try_recover_hardware() && forced.graphics().generation() == 1,
            "forceWarp attempted hardware recovery");
        forced.close();
    }
    bool machineHasHardware{};
    {
        Application probe{false};
        machineHasHardware = !probe.graphics().software();
        require(!machineHasHardware || probe.graphics().adapters_changed_event() == nullptr,
            "A hardware device unexpectedly watched adapter changes");
        probe.close();
    }
    std::vector<std::string> events;
    std::function<void(std::string_view)> onLog;
    set_log_handler([&](LogLevel level, std::string_view message) {
        events.push_back((level == LogLevel::warning ? "warning " : "info ") + std::string{message});
        if (onLog) { onLog(message); }
    });
    const auto restore = wil::scope_exit([] { set_log_handler(nullptr); });
    detail::failurePoint = detail::FailurePoint::hardwareDevice;
    detail::failureCount = 2;
    Application app{false};
    const auto logged = [&](std::string_view text) {
        return std::ranges::any_of(events, [&](const std::string& event) { return event == text; });
    };
    require(logged("warning event=hardware_device_unavailable hresult=0x887A0004 fallback=warp"), "The hardware failure was not reported");
    require(logged("info event=graphics_device_created generation=1 driver=warp"), "The application did not fall back to WARP");
    require(app.graphics().software() && app.graphics().adapters_changed_event() != nullptr,
        "Automatic WARP fallback did not report software or arm adapter watching");
    require(app.graphics().d3d_device()->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0, "The fallback device has no usable feature level");

    unsigned notifications{};
    auto connection = app.graphics().on_recreated([&](auto) { ++notifications; });

    // Hardware still unavailable: existing WARP device and generation stay untouched, no invalidation.
    const auto warpDevice = app.graphics().d3d_device();
    detail::failurePoint = detail::FailurePoint::hardwareDevice;
    detail::failureCount = 1;
    require(!app.graphics().try_recover_hardware() && app.graphics().generation() == 1 && notifications == 0 &&
        app.graphics().software() && app.graphics().d3d_device().get() == warpDevice.get() &&
        app.graphics().adapters_changed_event() != nullptr,
        "Failed hardware recovery disturbed the existing WARP device");

    // Mid-switch failure during opportunistic recovery rolls back cleanly without throwing.
    if (machineHasHardware) {
        detail::failurePoint = detail::FailurePoint::compositionSwitch;
        detail::failureCount = 1;
        require(!app.graphics().try_recover_hardware() && app.graphics().generation() == 1 && notifications == 0 &&
            app.graphics().software() && app.graphics().d3d_device().get() == warpDevice.get() &&
            app.graphics().adapters_changed_event() != nullptr,
            "Mid-switch failure during hardware recovery corrupted or invalidated the WARP device");
    }

    // An adapter signal arriving during a WARP recreate() (after hardware failed and before WARP
    // commits) must survive recreate() so Application::run() immediately recovers to hardware.
    {
        bool signaledInFallback{};
        onLog = [&](std::string_view message) {
            if (message.starts_with("event=hardware_device_unavailable")) {
                const HANDLE event = app.graphics().adapters_changed_event();
                if (event && SetEvent(event)) { signaledInFallback = true; }
            }
        };
        detail::failurePoint = detail::FailurePoint::hardwareDevice;
        detail::failureCount = 2;
        app.graphics().recreate();
        onLog = {};
        require(signaledInFallback && app.graphics().software() && app.graphics().generation() == 2 &&
            notifications == 1 && app.graphics().adapters_changed_event() != nullptr,
            "Fallback recreate did not remain on WARP with an armed adapter event");
        Window window{app, L"Adapter recovery", 120, 80};
        require(app.post([&] { DestroyWindow(window.hwnd()); }), "Could not post window close");
        require(app.run() == 0, "Application loop failed during adapter recovery");
    }
    if (machineHasHardware) {
        require(!app.graphics().software() && app.graphics().generation() == 3 && notifications == 2 &&
            app.graphics().adapters_changed_event() == nullptr,
            "Adapter signal during WARP fallback did not survive to recover hardware in Application::run");

        // A transient single-attempt hardware failure during recreate() recovers immediately on the
        // re-probe after arming the watch instead of falling back to WARP.
        detail::failurePoint = detail::FailurePoint::hardwareDevice;
        detail::failureCount = 1;
        app.graphics().recreate();
        require(!app.graphics().software() && app.graphics().generation() == 4 && notifications == 3 &&
            app.graphics().adapters_changed_event() == nullptr,
            "Transient hardware failure during recreate did not recover on the post-watch probe");

        // An adapter whose identity cannot be classified is treated conservatively in both
        // recreate() (keeps software() true and adapter watching armed) and try_recover_hardware().
        detail::failurePoint = detail::FailurePoint::adapterIdentity;
        detail::failureCount = 2;
        app.graphics().recreate();
        const auto unknownDevice = app.graphics().d3d_device();
        require(app.graphics().software() && app.graphics().generation() == 5 && notifications == 4 &&
            app.graphics().adapters_changed_event() != nullptr &&
            logged("info event=graphics_device_created generation=5 driver=unknown"),
            "Unclassified adapter during recreate was falsely reported as confirmed hardware");
        detail::failurePoint = detail::FailurePoint::adapterIdentity;
        detail::failureCount = 1;
        require(!app.graphics().try_recover_hardware() && app.graphics().generation() == 5 && notifications == 4 &&
            app.graphics().software() && app.graphics().d3d_device().get() == unknownDevice.get() &&
            app.graphics().adapters_changed_event() != nullptr,
            "try_recover_hardware accepted an unclassified adapter");
        require(app.graphics().try_recover_hardware() && !app.graphics().software() &&
            app.graphics().generation() == 6 && notifications == 5 &&
            app.graphics().adapters_changed_event() == nullptr,
            "Hardware recovery after unclassified adapter did not succeed");
    }
    const auto beforeRecreate = app.graphics().generation();
    app.graphics().recreate();  // Each replacement tries hardware first again.
    require(app.graphics().generation() == beforeRecreate + 1, "Replacing the device failed");
    connection.disconnect();
    app.close();
    return 0;
}

int shutdown(const testing::Options&) {
    Application app{true};
    bool canceledCallbackRan{};
    bool rawCallbackHadGraphics{};
    require(app.post([&] { canceledCallbackRan = true; }), "Could not post application callback");
    require(app.dispatcher().DispatcherQueue().TryEnqueue([&] {
        try { rawCallbackHadGraphics = app.graphics().d3d_device()->GetDeviceRemovedReason() == S_OK; }
        catch (...) {}
    }), "Could not post dispatcher callback");
    app.close();
    require(!canceledCallbackRan, "A canceled application callback ran during shutdown");
    require(rawCallbackHadGraphics, "Graphics were destroyed before dispatcher work drained");
    require(!app.post([] {}), "Closed application accepted work");
    app.close();
    require(testing::throws<std::logic_error>([&] { (void)app.run(); }), "A closed application ran its loop");
    return 0;
}

int callback_error(const testing::Options&) {
    Application app{true};
    {
        Window window{app, L"Callback exception test", 320, 240};
        require(app.post([] { throw std::runtime_error("posted callback error"); }), "Could not enqueue callback");
        bool propagated{};
        try { (void)app.run(); }
        catch (const std::runtime_error& error) { propagated = std::string_view{error.what()} == "posted callback error"; }
        require(propagated, "Posted callback error did not reach run()");
        require(testing::throws<std::logic_error>([&] { app.close(); }), "close() accepted a live window");
    }
    app.close();
    return 0;
}

// Composia's objects belong to the thread that created the Application.
int wrong_thread(const testing::Options&) {
    Application app{true};
    {
        Window window{app, L"Thread test", 320, 240};
        bool rejected{}, posted{};
        std::thread other([&] {
            rejected = testing::throws<std::logic_error>([&] { (void)app.graphics(); }) &&
                testing::throws<std::logic_error>([&] { window.invalidate(); }) &&
                testing::throws<std::logic_error>([&] { Window stray{app, L"Stray", 10, 10}; });
            posted = app.post([&] { DestroyWindow(window.hwnd()); });
        });
        other.join();
        require(rejected, "A call from another thread was accepted");
        require(posted && app.run() == 0, "Work posted from another thread did not run");
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {
        {"transaction", transaction},
        {"repeated", repeated_recovery},
        {"failed", failed_recovery},
        {"sequential", sequential},
        {"hardware-fallback", hardware_fallback},
        {"shutdown", shutdown},
        {"callback-error", callback_error},
        {"wrong-thread", wrong_thread},
    });
}
