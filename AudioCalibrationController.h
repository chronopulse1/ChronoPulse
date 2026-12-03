#ifndef AUDIOCALIBRATIONCONTROLLER_H
#define AUDIOCALIBRATIONCONTROLLER_H

#include "AudioCalibrationRecord.h"
#include "AudioClockCalibrationTypes.h"

#include <QAudioDevice>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <memory>

class AudioCalibrationHistoryDialog;
class AudioCalibrationStore;
class AudioCalibrationWidget;
class AudioClockCalibrationWorker;
class QThread;
class WatchDatabase;

/**
 * GUI-thread orchestration for sound-card clock calibration.
 *
 * The controller is the only component that coordinates the Calibration tab,
 * persistence store, and worker-thread lifecycle. MainWindow supplies only
 * the currently selected audio device/rate and whether the shared input path
 * is idle. The worker never touches widgets or the database.
 */
class AudioCalibrationController : public QObject
{
    Q_OBJECT

public:
    explicit AudioCalibrationController(AudioCalibrationWidget *widget,
                                        WatchDatabase *database,
                                        QObject *parent = nullptr);
    ~AudioCalibrationController() override;

    void loadPreferences();
    void setSelection(const QAudioDevice& device,
                      const QString& displayName,
                      int nominalSampleRate);
    void setHostIdle(bool idle);
    void cancelBecause(const QString& reason);
    // Requests the worker's normal cooperative stop and waits up to the
    // supplied deadline. A short bounded final grace period follows a timeout.
    // If an operating-system backend remains blocked, the session is isolated
    // from controller ownership so application shutdown cannot hang or destroy
    // live worker state. Returns true only when the original deadline was met.
    // No QThread::terminate() and no unbounded wait are used.
    bool shutdownAndWait(int timeoutMilliseconds = 5000);

    bool isRunning() const;
    const AudioCalibrationRecord& selectedCalibration() const;
    const AudioClockCalibrationStatistics& currentStatistics() const;

signals:
    void runningChanged(bool running);
    void selectedCalibrationChanged();
    void requestReloadAudioDevices();

private slots:
    void startCalibration();
    void finishAndApply();
    void cancelCalibration();
    void resetCalibration();
    void showCalibrationHistory();
    void activateHistoryRecord(const QString& calibrationId);
    void deleteHistoryRecord(const QString& calibrationId);
    void setCalibrationEnabled(bool enabled);
    void savePreferences(const QStringList& providerServers,
                         int queryIntervalSeconds,
                         int maximumRoundTripMilliseconds);
    void handleStatistics(const AudioClockCalibrationStatistics& statistics);
    void handleWorkerFailed(const QString& message);
    void handleThreadFinished();

private:
    void refreshStoredCalibration();
    bool historyModificationsAllowed() const;
    const AudioCalibrationRecord *historyRecord(
        const QString& calibrationId) const;
    void updateHistoryDialog();
    void presentCrossRunComparison(
        const AudioCalibrationRecord& previousRecord,
        const AudioCalibrationRecord& newRecord);
    void stopSession(bool applyResult);
    void setRunningState(bool running);
    void warn(const QString& title, const QString& message);

    QPointer<AudioCalibrationWidget> mWidget;
    std::unique_ptr<AudioCalibrationStore> mStore;
    QPointer<QThread> mThread;
    QPointer<AudioClockCalibrationWorker> mWorker;
    QAudioDevice mSelectedDevice;
    QString mSelectedDisplayName;
    int mSelectedRate = 0;
    QAudioDevice mSessionDevice;
    QString mSessionDisplayName;
    QStringList mSessionServers;
    int mSessionRate = 0;
    AudioCalibrationRecord mSelectedRecord;
    QVector<AudioCalibrationRecord> mHistory;
    QPointer<AudioCalibrationHistoryDialog> mHistoryDialog;
    AudioClockCalibrationStatistics mStatistics;
    bool mHostIdle = false;
    bool mRunning = false;
    bool mApplyPending = false;
    bool mSuppressDialogs = false;
    AudioCalibrationGrade mHighestAnnouncedGrade =
        AudioCalibrationGrade::Unavailable;
};

#endif // AUDIOCALIBRATIONCONTROLLER_H
