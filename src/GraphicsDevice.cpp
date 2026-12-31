#include <composia/GraphicsDevice.hpp>
#include <windows.ui.composition.interop.h>
#include <atomic>
#include <string>
#include "TestHooks.hpp"
#include "Logging.hpp"

namespace composia {
namespace abi = ABI::Windows::UI::Composition;

namespace {
enum class AdapterKind { hardware, software, unknown };

AdapterKind classify_adapter(IDXGIDevice* dxgi) noexcept {
    if (detail::injected_flag(detail::FailurePoint::adapterIdentity)) { return AdapterKind::unknown; }
    wil::com_ptr<IDXGIAdapter> adapter;
    if (!dxgi || FAILED(dxgi->GetAdapter(adapter.put()))) { return AdapterKind::unknown; }
    const auto adapter1 = adapter.try_query<IDXGIAdapter1>();
    if (!adapter1) { return AdapterKind::unknown; }
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter1->GetDesc1(&desc))) { return AdapterKind::unknown; }
    return (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? AdapterKind::software : AdapterKind::hardware;
}

struct AdapterWatch {
    wil::com_ptr<IDXGIFactory7> factory;
    wil::unique_handle event;
    DWORD cookie{};
    bool registered{};

    AdapterWatch() = default;
    ~AdapterWatch() { reset(); }
    AdapterWatch(const AdapterWatch&) = delete;
    AdapterWatch& operator=(const AdapterWatch&) = delete;
    AdapterWatch(AdapterWatch&& other) noexcept
        : factory(std::move(other.factory)), event(std::move(other.event)),
          cookie(std::exchange(other.cookie, 0)), registered(std::exchange(other.registered, false)) {}
    AdapterWatch& operator=(AdapterWatch&& other) noexcept {
        if (this != &other) {
            reset();
            factory = std::move(other.factory);
            event = std::move(other.event);
            cookie = std::exchange(other.cookie, 0);
            registered = std::exchange(other.registered, false);
        }
        return *this;
    }

    void reset() noexcept {
        if (registered && factory) { factory->UnregisterAdaptersChangedEvent(cookie); }
        registered = false;
        cookie = 0;
        factory.reset();
        event.reset();
    }
};

AdapterWatch create_adapter_watch() noexcept {
    AdapterWatch watch;
    if (FAILED(CreateDXGIFactory2(0, __uuidof(IDXGIFactory7), watch.factory.put_void()))) {
        detail::log(LogLevel::warning, "event=adapter_watch_unavailable");
        return {};
    }
    watch.event.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!watch.event) {
        detail::log(LogLevel::warning, "event=adapter_watch_unavailable");
        return {};
    }
    if (FAILED(watch.factory->RegisterAdaptersChangedEvent(watch.event.get(), &watch.cookie))) {
        detail::log(LogLevel::warning, "event=adapter_watch_unavailable");
        return {};
    }
    watch.registered = true;
    return watch;
}
}

GraphicsDevice::GraphicsDevice(const composition::Compositor& compositor, bool forceWarp)
    : compositor_(compositor), forceWarp_(forceWarp) {
    D2D1_FACTORY_OPTIONS options{};
    THROW_IF_FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
        __uuidof(ID2D1Factory7), &options, d2dFactory_.put_void()));
    THROW_IF_FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory7),
        reinterpret_cast<IUnknown**>(textFactory_.put())));
    recreate();
}

GraphicsDevice::~GraphicsDevice() {
    unwatch_adapters();
    unregister_device();
}

void GraphicsDevice::unregister_device() noexcept {
    if (registered_) {
        d3d_->UnregisterDeviceRemoved(removedCookie_);
        registered_ = false;
    }
}

void GraphicsDevice::unwatch_adapters() noexcept {
    if (adaptersRegistered_ && adapterFactory_) {
        adapterFactory_->UnregisterAdaptersChangedEvent(adaptersCookie_);
    }
    adaptersRegistered_ = false;
    adaptersCookie_ = 0;
    adapterFactory_.reset();
    adaptersChangedEvent_.reset();
}

void GraphicsDevice::watch_adapters() noexcept {
    if (!software_ || forceWarp_) {
        unwatch_adapters();
        return;
    }
    auto watch = create_adapter_watch();
    if (!watch.registered) { return; }   // Keep an existing working watch if creating a new one fails.
    unwatch_adapters();
    adapterFactory_ = std::move(watch.factory);
    adaptersChangedEvent_ = std::move(watch.event);
    adaptersCookie_ = std::exchange(watch.cookie, 0);
    adaptersRegistered_ = std::exchange(watch.registered, false);
}

bool GraphicsDevice::create_device(bool hardwareOnly) {
    wil::com_ptr<ID3D11Device> baseDevice;
    wil::com_ptr<ID3D11DeviceContext> context;
    constexpr D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    auto create = [&](D3D_DRIVER_TYPE driver) {
        baseDevice.reset();
        context.reset();
        return D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, baseDevice.put(), nullptr,
            context.put());
    };
    auto driver = (!hardwareOnly && forceWarp_) ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    auto result = create(driver);
    if (driver == D3D_DRIVER_TYPE_HARDWARE) { result = detail::injected(detail::FailurePoint::hardwareDevice, result); }

    AdapterWatch candidateWatch;
    wil::com_ptr<ID3D11Device5> device;
    wil::com_ptr<IDXGIDevice> dxgi;
    AdapterKind kind = AdapterKind::unknown;
    if (SUCCEEDED(result)) {
        device = baseDevice.query<ID3D11Device5>();
        dxgi = device.query<IDXGIDevice>();
        kind = classify_adapter(dxgi.get());
    }

    if (hardwareOnly) {
        if (FAILED(result) || kind != AdapterKind::hardware) { return false; }
    } else if (driver == D3D_DRIVER_TYPE_HARDWARE && (FAILED(result) || kind != AdapterKind::hardware)) {
        // Arm the DXGI adapter watch before re-probing hardware and building WARP so an adapter
        // arriving during the fallback window is not missed.
        candidateWatch = create_adapter_watch();
        const auto retryResult = detail::injected(detail::FailurePoint::hardwareDevice, create(D3D_DRIVER_TYPE_HARDWARE));
        if (SUCCEEDED(retryResult)) {
            device = baseDevice.query<ID3D11Device5>();
            dxgi = device.query<IDXGIDevice>();
            kind = classify_adapter(dxgi.get());
            result = retryResult;
            if (kind == AdapterKind::hardware) { candidateWatch.reset(); }
        } else {
            result = retryResult;
            device.reset();
            dxgi.reset();
            kind = AdapterKind::unknown;
        }
        if (FAILED(result)) {
            detail::log(LogLevel::warning, "event=hardware_device_unavailable hresult=" + detail::hex(result) + " fallback=warp");
            driver = D3D_DRIVER_TYPE_WARP;
            result = create(driver);
            THROW_IF_FAILED(result);
            device = baseDevice.query<ID3D11Device5>();
            dxgi = device.query<IDXGIDevice>();
            kind = AdapterKind::software;
        }
    } else {
        THROW_IF_FAILED(result);
    }

    const bool software = driver == D3D_DRIVER_TYPE_WARP || kind != AdapterKind::hardware;
    wil::com_ptr<ID2D1Device6> d2d;
    wil::com_ptr<ID2D1DeviceContext6> d2dContext;
    THROW_IF_FAILED(d2dFactory_->CreateDevice(dxgi.get(), d2d.put()));
    THROW_IF_FAILED(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2dContext.put()));
    detail::checkpoint(detail::FailurePoint::deviceCreated);

    wil::unique_handle removedEvent{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    THROW_LAST_ERROR_IF_NULL(removedEvent);
    DWORD cookie{};
    THROW_IF_FAILED(device->RegisterDeviceRemovedEvent(removedEvent.get(), &cookie));
    auto unregisterCandidate = wil::scope_exit([&] { device->UnregisterDeviceRemoved(cookie); });
    detail::checkpoint(detail::FailurePoint::removalRegistered);
    detail::checkpoint(detail::FailurePoint::compositionSwitch);

    const char* driverName = driver == D3D_DRIVER_TYPE_WARP ? "warp"
        : (kind == AdapterKind::hardware ? "hardware" : (kind == AdapterKind::software ? "software" : "unknown"));
    // Allocate the diagnostic line before switching Composition so the post-commit block is nonthrowing.
    const std::string createdLog = "event=graphics_device_created generation=" +
        std::to_string(generation_ + 1) + " driver=" + driverName;

    if (compositionDevice_) {
        THROW_IF_FAILED(compositionDevice_.as<abi::ICompositionGraphicsDeviceInterop>()->SetRenderingDevice(d2d.get()));
    } else {
        THROW_IF_FAILED(compositor_.as<abi::ICompositorInterop>()->CreateGraphicsDevice(d2d.get(),
            reinterpret_cast<abi::ICompositionGraphicsDevice**>(wil::put_abi(compositionDevice_))));
    }

    unregister_device();
    unregisterCandidate.release();
    removedEvent_ = std::move(removedEvent);
    removedCookie_ = cookie;
    d3d_ = std::move(device);
    d3dContext_ = std::move(context);
    d2d_ = std::move(d2d);
    d2dContext_ = std::move(d2dContext);
    registered_ = true;
    software_ = software;
    if (software_ && !forceWarp_) {
        if (candidateWatch.registered) {
            const bool oldSignaled = adaptersChangedEvent_ &&
                WaitForSingleObject(adaptersChangedEvent_.get(), 0) == WAIT_OBJECT_0;
            unwatch_adapters();
            adapterFactory_ = std::move(candidateWatch.factory);
            adaptersChangedEvent_ = std::move(candidateWatch.event);
            adaptersCookie_ = std::exchange(candidateWatch.cookie, 0);
            adaptersRegistered_ = std::exchange(candidateWatch.registered, false);
            if (oldSignaled && adaptersChangedEvent_) { (void)SetEvent(adaptersChangedEvent_.get()); }
        }
    } else {
        unwatch_adapters();
    }
    static std::atomic<std::uint64_t> nextToken{0};
    ++generation_;
    deviceToken_ = nextToken.fetch_add(1, std::memory_order_relaxed) + 1;
    detail::log(LogLevel::info, createdLog);
    return true;
}

void GraphicsDevice::recreate() {
    (void)create_device(false);
    recreated_.emit(generation_);
}

bool GraphicsDevice::try_recover_hardware() {
    if (!software_ || forceWarp_) { return false; }
    // Re-arm the watcher before probing hardware so an adapter arriving during the probe is not missed.
    watch_adapters();
    bool switched{};
    try {
        switched = create_device(true);
    } catch (...) {
        detail::log(LogLevel::warning, "event=hardware_recovery_failed hresult=" + detail::hex(wil::ResultFromCaughtException()));
        return false;
    }
    if (switched) { recreated_.emit(generation_); }
    return switched;
}

bool GraphicsDevice::is_device_loss(HRESULT error) const noexcept {
    return error == DXGI_ERROR_DEVICE_REMOVED || error == DXGI_ERROR_DEVICE_RESET ||
        error == DXGI_ERROR_DEVICE_HUNG || error == D2DERR_RECREATE_TARGET ||
        (d3d_ && FAILED(d3d_->GetDeviceRemovedReason()));
}

}
