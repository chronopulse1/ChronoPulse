#ifndef AUDIOCLOCKCALIBRATIONWORKER_H
#define AUDIOCLOCKCALIBRATIONWORKER_H

#include "AudioCalibrationGradeTracker.h"
#include "AudioCallbackCapture.h"
#include "AudioClockCalibrationEstimator.h"
#include "AudioClockCalibrationTypes.h"
#include "AudioFrameTimeline.h"

#include <QAudio>
#include <QAudioDevice>
#include <QObject>
#include <QSpan>
#include <QString>
#include <QStringList>

#include <deque>

class QAudioSource;
class QTimer;
class SntpClient;

/*
 * AudioClockCalibrationWorker
 * ---------------------------
 * Owns calibration audio capture on a dedicated QThread. QAudioSource invokes
 * a minimal soft-real-time callback that only counts frames and publishes
 * timestamped capture points through a fixed lock-free SPSC queue. The worker
 * thread drains those points, maintains the monotonic frame timeline, checks
 * continuity, and coordinates three focused collaborators:
 *
 *   - SntpClient performs DNS, endpoint failover, UDP packet validation, and
 *     independent reference-time observations.
 *   - AudioFrameTimeline pairs those observations with callback frame
 *     positions using bracketed interpolation rather than extrapolation.
 *   - AudioClockCalibrationEstimator performs endpoint-aware robust regression,
 *     effective-sample statistics, uncertainty, and quality scoring.
 *
 * Keeping the soft-real-time callback free of allocation, locks, Qt signals,
 * network work, and statistical calculation prevents the application event
 * loop from overflowing Qt's former QIODevice capture ring buffer.
 */
class AudioClockCalibrationWorker : public QObject
{
    Q_OBJECT

public:
    explicit AudioClockCalibrationWorker(QObject *parent = nullptr);
    ~AudioClockCalibrationWorker() override;

public slots:
    void start(const QAudioDevice& inputDevice,
               const QString& inputDeviceDisplayName,
               int nominalSampleRate,
               const QStringList& ntpServers,
               int queryIntervalSeconds,
               int maximumRoundTripMilliseconds,
               double warmStartSampleRate = 0.0);
    void stop();

signals:
    void statisticsUpdated(const AudioClockCalibrationStatistics& statistics);
    void statusChanged(const QString& status);
    void failed(const QString& message);
    void finished();

private slots:
    void drainAudioCallbackPoints();
    void publishPeriodicStatus();
    void handleAudioStateChanged(QAudio::State state);
    void checkAudioContinuity();
    void handleSntpObservation(const SntpObservation& observation);
    void handleSntpRejection(const QString& reason,
                             double roundTripMilliseconds);
    void handleSntpRequestFailure(const QString& message);

private:
    static qint64 steadyNowNanoseconds();
    bool beginAudioSession(const QAudioDevice& inputDevice);
    void captureAudioCallback(QSpan<const float> interleavedSamples) noexcept;
    void appendProgressPoint(qint64 steadyNanoseconds, double totalFrames);
    void processPendingSntpObservations();
    void acceptBracketedSntpObservation(const SntpObservation& observation,
                                        double framePosition);
    QString endpointDisplayName(const SntpObservation& observation) const;
    AudioClockCalibrationStatistics calculateStatistics();
    void publishStatistics();
    void publishCachedStatistics();
    void rejectObservation(const QString& reason,
                           double roundTripMilliseconds = 0.0,
                           const QString& serverName = QString());
    void invalidateForAudioDiscontinuity(const QString& reason);
    void cleanup();
    void failAndFinish(const QString& message);
    void emitFinishedOnce();

    QAudioSource *mAudioSource = nullptr;
    SntpClient *mSntpClient = nullptr;
    QTimer *mAudioDrainTimer = nullptr;
    QTimer *mStatusTimer = nullptr;
    QTimer *mContinuityTimer = nullptr;

    QString mInputDeviceDisplayName;
    int mNominalSampleRate = 0;
    bool mRunning = false;
    bool mFinishedEmitted = false;
    bool mAudioContinuityValid = true;
    qint64 mStartedSteadyNanoseconds = 0;
    qint64 mLastRollingContinuityCheckNanoseconds = 0;
    quint64 mTotalFrames = 0;
    int mRejectedObservations = 0;
    int mAudioDiscontinuities = 0;
    int mEndpointReplacementCount = 0;
    int mSevereRollingDeviationChecks = 0;
    bool mDeliveryJitterWarningActive = false;
    double mLastRoundTripMilliseconds = 0.0;

    // Bridges the soft-real-time producer and this worker thread without
    // allocation or locks in the audio callback.
    AudioCallbackCapture mAudioCallbackCapture;

    AudioFrameTimeline mFrameTimeline;
    std::deque<SntpObservation> mPendingSntpObservations;
    AudioClockCalibrationEstimator mEstimator;
    AudioCalibrationGradeTracker mGradeTracker;
    AudioClockCalibrationStatistics mLastStatistics;
    bool mHaveLastStatistics = false;
};

#endif // AUDIOCLOCKCALIBRATIONWORKER_H
