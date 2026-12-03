# ChronoPulse v12.3 splash focus-handoff fix

## Summary

Corrected the intermittent background-window startup that could leave the
ChronoPulse main window behind another application after the video splash
closed.

## Corrections

- The video startup path now records the maximized state without prematurely
  mapping the main window behind the always-on-top splash.
- The splash is hidden and closed before the main window is shown.
- The main window is raised and activated immediately after the splash closes.
- Activation is repeated on the first event-loop turn to cover native-window
  mapping timing.
- Heavy `DeferredInit` work remains separate from focus ownership.
- No platform-specific focus API was added; the implementation uses Qt's
  cross-platform window controls.

## Design and verification

The behavior and component responsibilities are documented in
`SplashFocusHandoffDesignAndBehavior.md`. The new static verification contract
checks visibility order, maximized startup, immediate and queued activation,
initialization order, documentation, and the absence of a Windows-only focus
override.
