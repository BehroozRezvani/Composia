# Engineering Principles and Development Guidelines

Composia is a small, modular C++23 UI framework for native Windows desktop applications.
It simplifies working with Win32, Windows Composition, Direct2D, DirectWrite and
Direct3D 11. Applications retain direct access to the platform and control their
architecture, appearance and behavior.

Aim for fast startup, responsive interaction and near-zero CPU and GPU work at idle.
Keep memory use, executable size and dependencies small. Keyboard navigation,
accessibility and reliable recovery from device loss are core requirements.

**Every byte, dependency, abstraction and redraw should justify its existence.**

## Decide where a change belongs

| Responsibility | Owner | Example |
| --- | --- | --- |
| Windowing, rendering, layout and platform integration | `Composia::UI` | Route input and expose UI Automation providers. |
| Reusable interaction and control state | Optional `Composia::Controls` | A splitter handles capture, keys and range changes. |
| Data, scheduling, visual design and product decisions | Application | Choose the pane limits, paint the divider and save its position. |

Start with a concrete use case. If existing APIs compose cleanly, show how in an
example. Keep new APIs small and easy to combine. Each should remove repeated
work or make a platform contract easier to get right. Keep `Composia::UI`
independent of `Composia::Controls`. Weigh dependencies against their cost to
everyone building and shipping the target.

Choose the smallest change that preserves these boundaries. Avoid unnecessary
abstractions and global state. Justify large changes by explaining where a simpler
design falls short. Favor long-term architectural quality over workarounds for a
single application. Honor the [compatibility policy](releases.md) and give consumers
a migration path when an API needs to change.

## Make APIs predictable

- Write readable, idiomatic C++23. Keep public headers
  [self-contained](architecture.md#choosing-a-dependency) with minimal includes.
  Follow neighboring types for naming and error reporting.
- Make ownership explicit. Document units, thread affinity, callback timing and
  who keeps returned objects alive.
- Keep native handles and interfaces available for interop. State which guarantees
  depend on letting Composia manage them.
- Use RAII for deterministic cleanup of resources and subscriptions. A callback can
  reenter a handler, replace a model, detach an element or close a window.
  Recheck any state you still need after calling user code.
  See [callback lifetime](architecture.md#callback-lifetime).

## Keep work proportional to the change

- Let the message loop sleep between events. Prefer compositor animations. Keep
  blocking and expensive work off the UI thread. Discard obsolete results on return.
- Avoid redundant layout passes. Invalidate only the affected bounds. Repaint
  every intersecting layer and respect the drawing clip. A device-loss retry can
  run a painter twice, so keep model changes and one-time actions outside it.
- Rebuild device-dependent resources when the graphics device changes.
- Bound caches and virtualize large collections. Track work outside painting too.
  A single accessibility query can visit more rows than the viewport shows.
- Measure before optimizing. Look for avoidable allocation, copying, synchronization
  and repeated computation. Repeat the same [benchmark](../benchmarks/README.md)
  after the change. Check latency, CPU and GPU work, and memory growth over repeated
  use. For startup, distinguish a composition commit from the first visible frame.

## Preserve native interaction

Give pointer, keyboard and UI Automation actions the same state transitions.
Handle cancellation, focus changes and disabled controls. Keep painting, hit testing
and accessible bounds aligned as windows move between monitors with different DPI
settings. Expose enough state for application painters to show focus and respect
contrast, text size and animation preferences.

## Verify changes

Inspect the source at the revision under review. Check assumptions against
test results and relevant measurements. Investigate reported findings
independently and state what remains unverified.

Follow the [contributor guide](../CONTRIBUTING.md) for implementation, testing
and review before committing.
