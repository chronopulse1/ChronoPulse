// VideoSplashScreen.cpp

#include "VideoSplashScreen.h"

#include <QGraphicsScene>
#include <QGraphicsVideoItem>
#include <QGraphicsTextItem>
#include <QVideoSink>
#include <QVideoFrame>
#include <QPainter>
#include <QScreen>
#include <QGuiApplication>
#include <QUrl>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QResizeEvent>
#include <QKeyEvent>
#include <QTimer>
#include <QDebug>

namespace {
// Native video dimensions, used for aspect-correct scaling
constexpr qreal kVideoW = 1280.0;
constexpr qreal kVideoH = 750.0;

// Dark navy backdrop that matches the splash's UI panel, so any
// letterboxing on aspect-mismatched screens is invisible.
constexpr QColor kBackground{5, 9, 19};

// Version overlay placement and styling — matches the position/font/colour
// of the label that v1.3.1 baked into the video.
constexpr qreal kVersionX = 80.0;
constexpr qreal kVersionY = 220.0;
constexpr int   kVersionFontPx = 14;
constexpr QColor kVersionColor{138, 166, 216};

constexpr int kDesktopWidth  = 1280;
constexpr int kDesktopHeight = 750;
}

VideoSplashScreen::VideoSplashScreen(const QString &videoPath, QWidget *parent)
    : QGraphicsView(parent)
    , m_player(new QMediaPlayer(this))
    , m_scene(new QGraphicsScene(this))
    , m_videoItem(new QGraphicsVideoItem)
    , m_versionItem(new QGraphicsTextItem)
    , m_audio(new QAudioOutput(this))
{
    // --- Window appearance ---
    setWindowFlags(Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    // NOTE: WA_DeleteOnClose is intentionally NOT set here. This class is
    // designed for stack allocation in main(). If you allocate with `new`,
    // either re-enable that attribute or delete the splash manually.

    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameStyle(QFrame::NoFrame);
    setBackgroundBrush(kBackground);
    setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);

    // --- Scene + video item ---
    m_scene->setBackgroundBrush(kBackground);
    m_scene->addItem(m_videoItem);
    m_videoItem->setSize(QSizeF(kVideoW, kVideoH));
    m_videoItem->setAspectRatioMode(Qt::KeepAspectRatio);
    m_scene->setSceneRect(0, 0, kVideoW, kVideoH);

    // Version label, drawn on top of the video at the same position the
    // baked label used to occupy in v1.3. Default text comes from the
    // CHRONOPULSE_SPLASH_VERSION compile-time macro and can be overridden
    // via setVersion() before start().
    QFont versionFont;
    versionFont.setPixelSize(kVersionFontPx);
    m_versionItem->setFont(versionFont);
    m_versionItem->setDefaultTextColor(kVersionColor);
    m_versionItem->setPlainText(QStringLiteral("v") + QLatin1String(CHRONOPULSE_SPLASH_VERSION));
    m_versionItem->setPos(kVersionX, kVersionY);
    m_versionItem->setZValue(1.0);   // stay above the video
    m_scene->addItem(m_versionItem);

    setScene(m_scene);

    // --- Window sizing ---
    // Desktop: fixed 1280x750. Mobile: full screen.
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    // Show full-screen later in start(); QGraphicsView will scale the video
    // to fit while preserving aspect ratio (letterboxed with kBackground).
#else
    setFixedSize(kDesktopWidth, kDesktopHeight);
#endif

    // --- Media player wiring ---
    m_player->setVideoOutput(m_videoItem);

    // Mute the splash by default. To play audio, replace the next line with
    m_audio->setVolume(1.0);// (range: 0.0 - 1.0).
    m_audio->setMuted(false);
    m_player->setAudioOutput(m_audio);

    const QString resolvedPath = resolvePath(videoPath);
    m_player->setSource(QUrl::fromLocalFile(resolvedPath));

    // Play once, then freeze on the last frame until finish() is called.
    // Emit playbackFinished() so callers can wait for end-of-video with a
    // QEventLoop instead of guessing how long to wait. Setting m_finished
    // first lets a fast main-window init skip the wait entirely.
    //
    // The emission is queued (QTimer::singleShot with 0 ms) so it is
    // delivered on the next event-loop iteration. This guarantees the
    // signal arrives AFTER main.cpp has had a chance to connect to it —
    // direct emission inside the slot can race ahead and the listener
    // would miss it entirely, causing main.cpp to block forever.
    // (To loop indefinitely instead, replace pause() with setPosition(0); play();)
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus s) {
                if (s == QMediaPlayer::EndOfMedia && !m_finished) {
                    m_finished = true;
                    m_player->pause();
                    QTimer::singleShot(0, this, [this] { emit playbackFinished(); });
                }
            });

    // Emit playbackStarted() only after an actual decoded video frame has
    // reached the QGraphicsVideoItem. QMediaPlayer::PlayingState only means
    // that playback was requested/started internally; on some Windows
    // systems the first visible frame can arrive noticeably later.
    //
    // Queue the notification for the next event-loop turn and request a
    // viewport update first. This gives Qt an opportunity to paint the frame
    // before the caller begins synchronous main-window construction.
    connect(m_videoItem->videoSink(), &QVideoSink::videoFrameChanged, this,
            [this](const QVideoFrame &frame) {
                if (m_firstFrameReceived || !frame.isValid()) {
                    return;
                }

                m_firstFrameReceived = true;
                viewport()->update();

                if (!m_startNotified) {
                    m_startNotified = true;
                    QTimer::singleShot(0, this, [this] { emit playbackStarted(); });
                }
            });

    // Treat playback errors as if the video had finished. Without this,
    // a codec failure or missing decoder leaves a caller's QEventLoop
    // blocked forever — and because the splash is frameless and always
    // on top, the user can't dismiss it. This is critical for robustness
    // on platforms like Linux without an installed H.264 decoder.
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error e, const QString &msg) {
                qWarning() << "VideoSplashScreen playback error:" << e << msg;
                if (!m_startNotified) {
                    m_startNotified = true;
                    QTimer::singleShot(0, this, [this] { emit playbackStarted(); });
                }
                if (!m_finished) {
                    m_finished = true;
                    QTimer::singleShot(0, this, [this] { emit playbackFinished(); });
                }
            });

    // Center the window on the primary screen (desktop only — ignored when
    // we later showFullScreen() on mobile).
    if (auto *screen = QGuiApplication::primaryScreen()) {
        const QRect r = screen->availableGeometry();
        move(r.center() - rect().center());
    }
}

QString VideoSplashScreen::resolvePath(const QString &path) {
    if (!path.startsWith(QLatin1String(":/")) && !path.startsWith(QLatin1String("qrc:"))) {
        return path;
    }
    QString resourcePath = path;
    if (resourcePath.startsWith(QLatin1String("qrc:"))) {
        resourcePath.remove(0, 4);
    }
    QFile src(resourcePath);
    if (!src.open(QIODevice::ReadOnly)) {
        qWarning() << "VideoSplashScreen: failed to open resource" << resourcePath;
        return path;
    }
    const QString suffix = QFileInfo(resourcePath).suffix();
    const QString tmplName = QDir::tempPath() + QLatin1String("/chronopulse_splash_XXXXXX") +
                             (suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix);
    m_extractedFile = std::make_unique<QTemporaryFile>(tmplName);
    if (!m_extractedFile->open()) {
        qWarning() << "VideoSplashScreen: failed to create temp file:"
                   << m_extractedFile->errorString();
        return path;
    }
    m_extractedFile->write(src.readAll());
    m_extractedFile->flush();
    return m_extractedFile->fileName();
}

void VideoSplashScreen::start() {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    showFullScreen();
#else
    show();
#endif
    raise();
    fitVideoToView();
    m_player->play();
}

void VideoSplashScreen::finish(QWidget *mainWindow) {
    m_player->stop();

    // Remove the always-on-top splash before mapping the main window. Showing
    // the main window first creates a native focus race: when the splash then
    // closes, the window manager may restore the previously active application
    // above ChronoPulse. Main.cpp performs the foreground activation request
    // after this method returns.
    hide();
    close();

    if (mainWindow) {
        mainWindow->show();
    }
}

void VideoSplashScreen::resizeEvent(QResizeEvent *event) {
    QGraphicsView::resizeEvent(event);
    fitVideoToView();
}

void VideoSplashScreen::fitVideoToView() {
    // Scale the view so the scene (1280x750) fits inside while preserving
    // aspect ratio. On a 1280x750 window this is a no-op; on phone screens
    // it letterboxes with the dark navy background.
    fitInView(m_scene->sceneRect(), Qt::KeepAspectRatio);
}

void VideoSplashScreen::setVersion(const QString &version) {
    // Accepts either "1.3" or "v1.3" — normalise to the "v" prefix.
    QString text = version;
    if (!text.startsWith(QLatin1Char('v'))) {
        text.prepend(QLatin1Char('v'));
    }
    m_versionItem->setPlainText(text);
}

void VideoSplashScreen::keyPressEvent(QKeyEvent *event) {
    // Safety hatch: Esc or Q dismisses the splash even if playback hangs.
    // Without this, a hung media backend on a frameless always-on-top
    // window would force the user to kill the process from a tty.
    // We synthesize a "finished" state so any caller waiting on the
    // playbackFinished() signal unblocks too.
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Q) {
        if (!m_startNotified) {
            m_startNotified = true;
            emit playbackStarted();
        }
        if (!m_finished) {
            m_finished = true;
            emit playbackFinished();
        }
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}
