#include "MainWindow.h"

#include <QApplication>
#include <QEventLoop>
#include <QTimer>
#include "VideoSplashScreen.h"
#include <QIcon>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>

#include <cstdlib>
#include <memory>
#ifdef Q_OS_WIN
#include <windows.h>
#include <processthreadsapi.h>
#endif

#define VIDEO_SPLASH 0
#define STILL_SPLASH 1

#define SPLASH_MODE VIDEO_SPLASH
//#define SPLASH_MODE STILL_SPLASH

// Helper: block on a signal, but never longer than `timeoutMs`.
template <typename Sender, typename Signal>
static void waitForSignal(Sender *sender, Signal signal, int timeoutMs) {
    QEventLoop loop;
    QObject::connect(sender, signal, &loop, &QEventLoop::quit);
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
}

namespace {

enum class SingleInstanceStatus
{
    Acquired,
    AlreadyRunning,
    Error
};

// Acquire a process-wide lock for this user's ChronoPulse data directory.
// The caller must keep instanceLock alive until QApplication::exec() returns.
static SingleInstanceStatus acquireSingleInstanceLock(
    std::unique_ptr<QLockFile> &instanceLock)
{
    const QString dataDirectory =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);

    if (dataDirectory.isEmpty() || !QDir().mkpath(dataDirectory)) {
        QMessageBox::critical(
            nullptr,
            QObject::tr("ChronoPulse"),
            QObject::tr(
                "ChronoPulse could not create its application-data directory."));
        return SingleInstanceStatus::Error;
    }

    instanceLock = std::make_unique<QLockFile>(
        QDir(dataDirectory).filePath(
            QStringLiteral("ChronoPulse.instance.lock")));

    // This lock is intentionally held for the complete application lifetime.
    instanceLock->setStaleLockTime(0);

    if (instanceLock->tryLock(0)) {
        return SingleInstanceStatus::Acquired;
    }

    if (instanceLock->error() == QLockFile::LockFailedError) {
        QMessageBox::information(
            nullptr,
            QObject::tr("ChronoPulse"),
            QObject::tr(
                "ChronoPulse is already running.\n\n"
                "Only one instance can be open at a time."));
        instanceLock.reset();
        return SingleInstanceStatus::AlreadyRunning;
    }

    const QString lockFileName = instanceLock->fileName();
    instanceLock.reset();

    QMessageBox::critical(
        nullptr,
        QObject::tr("ChronoPulse"),
        QObject::tr(
            "ChronoPulse could not create its single-instance lock.\n\n"
            "Lock file:\n%1")
            .arg(lockFileName));

    return SingleInstanceStatus::Error;
}

// Transfer foreground ownership after a splash window has been dismissed.
// The immediate request handles an already-mapped main window.  The queued
// request handles platforms where the native window is not activatable until
// the event loop has completed its first mapping pass.
static void requestForegroundActivation(QWidget *window)
{
    if (!window) {
        return;
    }

    window->raise();
    window->activateWindow();

    QTimer::singleShot(0, window, [window] {
        window->raise();
        window->activateWindow();
    });
}

} // namespace

int main(int argc, char *argv[])
{
  int result;

#ifdef Q_OS_WIN
 PROCESS_POWER_THROTTLING_STATE PowerThrottling = {0};
 PowerThrottling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
 PowerThrottling.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
 PowerThrottling.StateMask = 0; //This will turn off - PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
 SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &PowerThrottling, sizeof(PowerThrottling));
 timeBeginPeriod(1);
 #if 0
 if (SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS)) {
     qInfo()<<"WINDOWS OS - Process successfully set to realtime";
 }
#endif
#endif

 QApplication a(argc, argv);

 a.setApplicationName(QStringLiteral("ChronoPulse"));
 a.setOrganizationName(QStringLiteral("ChronoPulse"));
#ifdef CHRONOPULSE_APP_VERSION
 a.setApplicationVersion(QStringLiteral(CHRONOPULSE_APP_VERSION));
#endif
 a.setWindowIcon(QIcon(QStringLiteral(":/icons/ChronoPulse.png")));
 a.setStyle(QStyleFactory::create("Fusion"));

 std::unique_ptr<QLockFile> singleInstanceLock;
 const SingleInstanceStatus singleInstanceStatus =
     acquireSingleInstanceLock(singleInstanceLock);

 if (singleInstanceStatus != SingleInstanceStatus::Acquired) {
#ifdef Q_OS_WIN
     timeEndPeriod(1);
#endif
     return singleInstanceStatus == SingleInstanceStatus::AlreadyRunning
                ? EXIT_SUCCESS
                : EXIT_FAILURE;
 }

#if SPLASH_MODE == STILL_SPLASH // Start Still image splash
 QPixmap Pixmap(":/image/Splash.png");
 if (Pixmap.isNull())
  {
     qInfo() << "Failed to load splash image!";
  }
 QPixmap scaledPixmap = Pixmap.scaled(1280, 750, Qt::KeepAspectRatio, Qt::SmoothTransformation);

 QSplashScreen splash(scaledPixmap,Qt::WindowStaysOnTopHint);
 splash.show();

 QRect screenGeometry = QGuiApplication::primaryScreen()->availableGeometry();
 int x = (screenGeometry.width() - splash.width()) / 2;
 int y = (screenGeometry.height() - splash.height()) / 2;
 splash.move(x, y);
 QElapsedTimer t;
 t.start();
 while (t.elapsed() < 200) {
     a.processEvents(QEventLoop::AllEvents, 50);
 }
 MainWindow w;
 t.start();
 while (t.elapsed() < 5000) {
     a.processEvents(QEventLoop::AllEvents, 50);
 }
#elif SPLASH_MODE == VIDEO_SPLASH // Start Video splash
 // ------------------------------------------------------------------
 // Step 1: Start the splash playing.
 // ------------------------------------------------------------------
 VideoSplashScreen splash(QStringLiteral(":/video/Splash.mp4"));
 splash.start();

 // Step 2: Wait for the first valid decoded video frame (capped at
 // 3 seconds in case the media backend never produces one). Check the
 // current state first so a frame that arrived before this connection
 // was installed cannot be missed. isPlaying() also prevents a needless
 // timeout if playback already failed or was dismissed.
 if (!splash.hasFirstFrame() && splash.isPlaying()) {
     waitForSignal(&splash, &VideoSplashScreen::playbackStarted, 3000);
 }

 // Give the viewport one final event-loop opportunity to paint the frame
 // before MainWindow construction begins blocking the GUI thread.
 QApplication::processEvents(QEventLoop::AllEvents, 50);

 // ------------------------------------------------------------------
 // Step 3: Construct and initialize the main window WHILE the splash
 // continues to play. The video keeps animating because every
 // processEvents() call gives the event loop (and the media player)
 // a chance to run.
 //
 // Sprinkle app.processEvents() between init steps. The more places
 // you can put it, the smoother the splash playback will be.
 // ------------------------------------------------------------------
MainWindow w;

 //   app.processEvents();
 //
 //   loadConfig();
 //   app.processEvents();
 //
 //   connectToDatabase();
 //   app.processEvents();
 //
 //   ... etc.

 // Step 4: Wait for the video to finish, but only if it hasn't already.
 // Hard-capped at 15 s in case playback stalls partway through.
 // Do NOT use QThread::sleep() / Sleep() — those freeze the GUI thread
 // and the splash will go black.
 if (splash.isPlaying()) {
     waitForSignal(&splash, &VideoSplashScreen::playbackFinished, 15000);
 }
 #endif

#if SPLASH_MODE == VIDEO_SPLASH
 // Record the desired state without mapping the main window behind the
 // always-on-top video splash. VideoSplashScreen::finish() dismisses the
 // splash first and then shows the window in this maximized state.
 w.setWindowState(w.windowState() | Qt::WindowMaximized);
#else
 // QSplashScreen::finish() waits for its target to become visible.
 w.showMaximized();
#endif
 splash.finish(&w);
 requestForegroundActivation(&w);
 // Heavy init runs after the event loop is live, window already visible.
 QTimer::singleShot(0, &w, &MainWindow::DeferredInit);
 result = a.exec();

#ifdef Q_OS_WIN
 timeEndPeriod(1);
#endif

 return result;
}
