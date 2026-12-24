# Composia Clock

A clock, timer, stopwatch and alarm in a small borderless window. From the repository
root, run `.\out\build\release\examples\clock\composia-clock.exe`. Drag the face to move
it. **Mini view** keeps the time in a small strip above other windows and **Full view**
brings back the dial.

![The clock's dial with the time and date](clock.png)

- **Clock** shows local time and the date, in 12 or 24 hours.
- **Timer** counts down from a minute to a day. The taskbar button shows its progress. At
  zero it rings, flashes and tells screen readers.
- **Stopwatch** records laps and marks the quickest and slowest. Roll the wheel for
  older ones.
- **Alarm** rings once a day while the clock is running.

Tab and Shift+Tab move between buttons. The keys 1 to 4 choose a page, S starts and
stops, L records a lap, R resets and F switches between the two views. Settings, laps and
the window's place are kept in `%LOCALAPPDATA%\Composia\Clock`. A timer or stopwatch goes
on counting while the program is closed.

## How it is built

This is the example that links only `Composia::UI`. It has no element tree: every button
is a child window with its own painter and UI Automation element.

| Source | What it shows |
| --- | --- |
| [Timing.cpp](Timing.cpp) | Time as plain values. Nothing in it counts timer callbacks |
| [Clock.cpp](Clock.cpp) | `Window`, `Button`, `Accessible` and `CompositionWindowTarget` |

Windows Composition draws the hands and the countdown arc. The arc runs in the compositor
for the whole countdown without waking this process. One one-shot `Timer` sleeps until the
next change on screen: a second for the clock, a tenth for a running stopwatch, and nothing
at all while the window is minimized with no timer or alarm to wait for. A tick repaints
just the digits. [ClockTests.cpp](../../tests/ClockTests.cpp) checks the timekeeping
without a window and then presses every button.
