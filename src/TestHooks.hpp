#pragma once

#include <composia/Appearance.hpp>
#include <functional>
#include <optional>

// Hooks for the tests, compiled in only for the composia-testing library: failure points, a
// stand-in for the system appearance, and the wait for the compositor.
namespace composia::detail {
enum class FailurePoint { none, hardwareDevice, adapterIdentity, deviceCreated, removalRegistered, compositionSwitch, surfaceResize };
#ifdef COMPOSIA_TESTING
inline thread_local FailurePoint failurePoint = FailurePoint::none;
inline thread_local unsigned failureCount = 1;
inline bool consume_failure(FailurePoint point) noexcept {
    if (failurePoint != point) { return false; }
    if (failureCount <= 1) {
        failurePoint = FailurePoint::none;
        failureCount = 1;
    } else {
        --failureCount;
    }
    return true;
}
inline bool injected_flag(FailurePoint point) noexcept { return consume_failure(point); }
// Throws when the test armed this point.
inline void checkpoint(FailurePoint point, HRESULT error = E_OUTOFMEMORY) {
    if (consume_failure(point)) { throw winrt::hresult_error(error); }
}
// The operation's result, or DXGI_ERROR_UNSUPPORTED when the test armed this point.
inline HRESULT injected(FailurePoint point, HRESULT actual) {
    return consume_failure(point) ? DXGI_ERROR_UNSUPPORTED : actual;
}
// What Appearance::current() reports instead of the system's settings, while set.
inline thread_local std::optional<Appearance> appearanceOverride;
// Runs once a new size has waited for the compositor.
inline thread_local std::function<void()> onFrameAwaited;
inline void frame_awaited() { if (onFrameAwaited) { onFrameAwaited(); } }
#else
inline bool injected_flag(FailurePoint) noexcept { return false; }
inline void checkpoint(FailurePoint, HRESULT = E_OUTOFMEMORY) noexcept {}
inline HRESULT injected(FailurePoint, HRESULT actual) noexcept { return actual; }
inline void frame_awaited() noexcept {}
#endif
}
