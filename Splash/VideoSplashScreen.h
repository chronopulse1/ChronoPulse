// VideoSplashScreen.h
// ChronoPulse splash screen for Qt 6 applications.
//
// Cross-platform: Windows, macOS, Linux (X11 and Wayland), Android, iOS.
//
// Uses QGraphicsVideoItem inside a QGraphicsView for rendering. This path
// is more reliable than QVideoWidget across compositors — in particular,
// QVideoWidget has known issues on Wayland (e.g. Raspberry Pi OS Bookworm
// with Wayfire) and is unsupported on Android. QGraphicsVideoItem renders
// through Qt's scene graph on every platform.
//
// Supports two playback sources:
//   1. A filesystem path (e.g. next to the executable)
//   2. A Qt resource path (e.g. ":/video/chronopulse_real_audio.mp4")
//      — auto-extracted to a temp file because QMediaPlayer's underlying
//        OS codecs can't reliably stream from qrc:// URLs.
//
// The version label (e.g. "v1.3.2") is drawn at runtime as a
// QGraphicsTextItem overlaid on the video, NOT baked into the video
// frames. The default version comes from the CHRONOPULSE_SPLASH_VERSION
// compile-time macro (set by CMake from the VERSION file at the package
// root) but can be overridden per-instance via setVersion().
//
// Requires Qt 6 modules: Widgets, Multimedia, MultimediaWidgets
//
// Codec backend notes:
//   - Windows: H.264 plays out of the box (Media Foundation)
//   - macOS:   H.264 plays out of the box (AVFoundation)
//   - Linux:   needs gstreamer1.0-libav (or equivalent) for H.264,
//              or set QT_MEDIA_BACKEND=ffmpeg to use Qt's bundled ffmpeg
//   - Android: H.264 plays out of the box (MediaCodec)

#pragma once

#include <QGraphicsView>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QTemporaryFile>
#include <memory>

// Default version label, baked in at compile time. Override on the CMake
// command line or in CMakeLists.txt with target_compile_definitions().
#ifndef CHRONOPULSE_SPLASH_VERSION
#define CHRONOPULSE_SPLASH_VERSION "0.0"
#endif

class QGraphicsScene;
class QGraphicsVideoItem;
class QGraphicsTextItem;

class VideoSplashScreen : public QGraphicsView {
    Q_OBJECT
public:
    // Construct from any path: a regular filesystem path OR a Qt resource
    // path starting with ":/". Resource paths are automatically extracted
    // to a temp file for playback.
    explicit VideoSplashScreen(const QString &videoPath, QWidget *parent = nullptr);

    // Override the version string drawn over the video. Call before
    // start() for guaranteed effect. The default comes from the
    // CHRONOPULSE_SPLASH_VERSION compile-time macro.
    void setVersion(const QString &version);

    // Start playback. Call this right after construction.
    void start();

    // Stop and dismiss the always-on-top splash before showing the main
    // window. The caller retains responsibility for requesting foreground
    // activation after this method returns. Mirrors QSplashScreen::finish()
    // closely enough to keep the startup paths interchangeable.
    void finish(QWidget *mainWindow);

    // Returns true if the video has not yet reached its end. Useful when
    // the caller constructs the main window in parallel with playback and
    // only needs to wait if the window finished construction first.
    bool isPlaying() const { return !m_finished; }

    // Returns true only after a valid decoded video frame has reached the
    // QGraphicsVideoItem. Unlike QMediaPlayer::PlayingState, this confirms
    // that the video rendering pipeline has produced an actual frame.
    bool hasFirstFrame() const { return m_firstFrameReceived; }

signals:
    void playbackStarted();
    void playbackFinished();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QString resolvePath(const QString &path);
    void fitVideoToView();

    QMediaPlayer       *m_player;
    QGraphicsScene     *m_scene;
    QGraphicsVideoItem *m_videoItem;
    QGraphicsTextItem  *m_versionItem;
    QAudioOutput       *m_audio;

    std::unique_ptr<QTemporaryFile> m_extractedFile;

    bool m_finished = false;
    bool m_startNotified = false;
    bool m_firstFrameReceived = false;
};
