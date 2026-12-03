#!/usr/bin/env python3
"""Static contract checks for the splash-to-main-window focus handoff."""

from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def between(text: str, start: str, end: str) -> str:
    start_index = text.find(start)
    end_index = text.find(end, start_index + len(start))
    require(start_index >= 0 and end_index > start_index,
            f"Unable to inspect source section: {start} ... {end}")
    return text[start_index:end_index]


def main() -> int:
    main_cpp = (ROOT / "Main.cpp").read_text(encoding="utf-8")
    splash_cpp = (ROOT / "Splash/VideoSplashScreen.cpp").read_text(
        encoding="utf-8")
    splash_h = (ROOT / "Splash/VideoSplashScreen.h").read_text(
        encoding="utf-8")
    design = (
        ROOT / "Documents/SupportingDocuments"
        / "SplashFocusHandoffDesignAndBehavior.md"
    ).read_text(encoding="utf-8")
    release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_Splash_Focus_Handoff_Fix_ReleaseNotes.md"
    ).read_text(encoding="utf-8")

    finish_body = between(
        splash_cpp,
        "void VideoSplashScreen::finish(QWidget *mainWindow)",
        "void VideoSplashScreen::resizeEvent",
    )
    hide_position = finish_body.find("hide();")
    close_position = finish_body.find("close();")
    show_position = finish_body.find("mainWindow->show();")
    require(hide_position >= 0 and close_position >= 0 and show_position >= 0,
            "Splash finish sequence is incomplete")
    require(hide_position < close_position < show_position,
            "The always-on-top splash must be dismissed before the main window is shown")

    video_startup = between(
        main_cpp,
        "#if SPLASH_MODE == VIDEO_SPLASH\n // Record the desired state",
        "#else\n // QSplashScreen::finish()",
    )
    require("w.setWindowState(w.windowState() | Qt::WindowMaximized);" in video_startup,
            "The video startup path does not preserve maximized state before mapping")
    require("w.showMaximized();" not in video_startup,
            "The main window is still mapped behind the video splash")

    activation_helper = between(
        main_cpp,
        "static void requestForegroundActivation(QWidget *window)",
        "} // namespace",
    )
    require(activation_helper.count("window->raise();") == 2,
            "Foreground handoff must raise the window immediately and once when mapped")
    require(activation_helper.count("window->activateWindow();") == 2,
            "Foreground handoff must activate the window immediately and once when mapped")
    require("QTimer::singleShot(0, window" in activation_helper,
            "Foreground handoff lacks the queued native-window activation request")

    finish_call = main_cpp.find("splash.finish(&w);")
    activation_call = main_cpp.find("requestForegroundActivation(&w);", finish_call)
    deferred_init = main_cpp.find(
        "QTimer::singleShot(0, &w, &MainWindow::DeferredInit);",
        activation_call,
    )
    require(finish_call >= 0 and finish_call < activation_call < deferred_init,
            "Startup must dismiss the splash, transfer focus, then queue heavy initialization")

    require("caller retains responsibility for requesting foreground" in splash_h,
            "VideoSplashScreen's ownership contract is not documented")
    require("SetForegroundWindow" not in main_cpp + splash_cpp,
            "The focus fix must remain Qt-based instead of adding Windows-only forcing")

    for phrase in (
        "dismissed before the main window is shown",
        "immediate activation request",
        "queued activation request",
        "DeferredInit",
        "Windows, macOS, Linux",
    ):
        require(phrase in design, f"Splash design document is missing: {phrase}")

    for phrase in (
        "intermittent background-window startup",
        "No platform-specific focus API",
        "verification",
    ):
        require(phrase in release_notes,
                f"Splash release notes are missing: {phrase}")

    print("Splash focus-handoff contract: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as error:
        print(f"Splash focus-handoff contract: FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
