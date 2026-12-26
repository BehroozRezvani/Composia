#pragma once

#include <composia/Appearance.hpp>
#include <functional>
#include <optional>

// Hooks for the tests, compiled in only for the composia-testing library: failure points, a
// stand-in for the system appearance, and the wait for the compositor.
namespace composia::detail {
enum class FailurePoint { none, hardwareDevice, deviceCreated, removalRegistered, compositionSwitch, surfaceResize };
#ifdef COMPOSIA_TESTING
inline thread_local FailurePoint failurePoint = FailurePoint::none;
// Throws when the test armed this point.
inline void checkpoint(FailurePoint point, HRESULT error = E_OUTOFMEMORY) {
    if (failurePoint == point) {
        failurePoint = FailurePoint::none;
        throw winrt::hresult_error(error);
    }
}
// The operation's result, or DXGI_ERROR_UNSUPPORTED when the test armed this point.
inline HRESULT injected(FailurePoint point, HRESULT actual) {
    if (failurePoint != point) { return actual; }
    failurePoint = FailurePoint::none;
    return DXGI_ERROR_UNSUPPORTED;
}
// What Appearance::current() reports instead of the system's settings, while set.
inline thread_local std::optional<Appearance> appearanceOverride;
// Runs once a new size has waited for the compositor.
inline thread_local std::function<void()> onFrameAwaited;
inline void frame_awaited() { if (onFrameAwaited) { onFrameAwaited(); } }
#else
inline void checkpoint(FailurePoint, HRESULT = E_OUTOFMEMORY) noexcept {}
inline HRESULT injected(FailurePoint, HRESULT actual) noexcept { return actual; }
inline void frame_awaited() noexcept {}
#endif
}
