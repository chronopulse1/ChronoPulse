# Splash focus handoff: design and behavior

## Purpose

ChronoPulse must transfer foreground ownership from its always-on-top splash
window to the main window deterministically. The main window should open
maximized and in front when startup completes, without depending on native
window-manager timing.

## Failure mode

The former startup order showed the main window while the splash was still the
active always-on-top window. It then closed the splash without explicitly
activating the main window. Depending on native mapping and focus timing, the
operating system could restore another application's window above ChronoPulse.

## Startup sequence

1. `MainWindow` is constructed while the video splash continues to play.
2. The main window's maximized state is recorded without showing it.
3. `VideoSplashScreen::finish()` stops playback and ensures that the splash is
   dismissed before the main window is shown.
4. `Main.cpp` makes an immediate activation request for the visible main
   window.
5. A queued activation request repeats the operation on the first event-loop
   turn, after the platform has mapped the native window.
6. `DeferredInit` is then allowed to perform the existing heavy initialization
   without owning or changing focus policy.

The still-image splash follows its required `QSplashScreen::finish()` contract:
the main window is shown first, the splash is finished, and the same shared
activation helper performs the foreground transfer.

## Ownership and structure

- `VideoSplashScreen` owns media shutdown and splash visibility order.
- `Main.cpp` owns the desired main-window state and foreground activation.
- `MainWindow::DeferredInit()` remains responsible only for deferred
  application initialization.
- The queued activation uses the main window as its Qt context object, so Qt
  cancels the callback automatically if the window is destroyed.

## Cross-platform policy

The implementation uses only `QWidget::show()`, `raise()`,
`activateWindow()`, and a zero-delay `QTimer`. No platform-specific foreground
API is introduced, so the same behavior is retained on Windows, macOS, Linux,
Android, and iOS. Desktop window managers remain free to enforce their normal
anti-focus-stealing policies.

## Verification

`Tools/verify_splash_focus_handoff.py` checks the ordering and ownership
contract without requiring a graphical desktop. It verifies that the video
splash is hidden and closed before the main window is shown, the video path
does not map the main window behind the splash, both activation requests are
present, activation precedes `DeferredInit`, and the solution remains
cross-platform.
