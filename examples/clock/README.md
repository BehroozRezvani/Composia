# Composia Clock

From the repository root, run `.\out\build\release\examples\clock\composia-clock.exe`.
Drag the face to move the clock. Float keeps a smaller readout above other windows.
Expand restores the dial.

- Clock shows local time and the system's date. Switch between 12 and 24 hours.
- Timer counts down from 1 to 99 minutes. Pause to change the duration. Switching
  tabs leaves the timer running. At zero the window shows the timer and announces it.
- Stopwatch records splits. Review them with Previous and Next, even while timing.
  Pause and Reset to clear the history.

Use Tab and Shift+Tab to move between buttons and Space or Enter to press them.
The window exposes the readout through UI Automation's Value pattern.

![Clock in 24-hour mode](clock.png)

The buttons, window and timer use only `Composia::UI`. Windows Composition animates
the countdown arc. A one-shot timer wakes at the next display change, normally once
per second or ten times per second for a running stopwatch. The watch keeps elapsed
time independently of the number of callbacks. A paused timer or stopwatch with no
other deadline has no timer running.
