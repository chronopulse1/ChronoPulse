#include "AudioCalibrationController.h"

#include "AudioCalibrationComparison.h"
#include "AudioCalibrationHistoryDialog.h"
#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationPresentation.h"
#include "AudioCalibrationStore.h"
#include "AudioCalibrationWidget.h"
#include "AudioClockCalibrationWorker.h"
#include "SharedAudio.h"
#include "SntpProviderConfiguration.h"

#include <QApplication>
#include <QAudioFormat>
#include <QMessageBox>

#include <cmath>
#include <QMetaObject>
#include <QThread>
#include <QDateTime>
#include <QDebug>

AudioCalibrationController::AudioCalibrationController(
    AudioCalibrationWidget *widget,
    WatchDatabase *database,
    QObject *parent)
    : QObject(parent),
      mWidget(widget),
      mStore(std::make_unique<AudioCalibrationStore>(database))
{
    qRegisterMetaType<AudioClockCalibrationStatistics>(
        "AudioClockCalibrationStatistics");

    if (!mWidget)
        return;
    connect(mWidget, &AudioCalibrationWidget::startRequested,
            this, &AudioCalibrationController::startCalibration);
    connect(mWidget, &AudioCalibrationWidget::finishRequested,
            this, &AudioCalibrationController::finishAndApply);
    connect(mWidget, &AudioCalibrationWidget::cancelRequested,
            this, &AudioCalibrationController::cancelCalibration);
    connect(mWidget, &AudioCalibrationWidget::resetRequested,
            this, &AudioCalibrationController::resetCalibration);
    connect(mWidget, &AudioCalibrationWidget::historyRequested,
            this, &AudioCalibrationController::showCalibrationHistory);
    connect(mWidget, &AudioCalibrationWidget::useCalibrationChanged,
            this, &AudioCalibrationController::setCalibrationEnabled);
    connect(mWidget, &AudioCalibrationWidget::preferencesChanged,
            this, &AudioCalibrationController::savePreferences);
}

AudioCalibrationController::~AudioCalibrationController()
{
    shutdownAndWait();
}

void AudioCalibrationController::loadPreferences()
{
    if (!mWidget || !mStore)
        return;

    QString error;
    QStringList providers;
    const QString providerText = mStore->preference(
        QStringLiteral("audio_clock_ntp_servers"), QString(), &error);
    if (!error.isEmpty()) {
        qWarning() << "Unable to load audio-clock provider-list preference:"
                   << error;
    } else if (!providerText.trimmed().isEmpty()) {
        const SntpProviderConfiguration::ValidationResult configuration =
            SntpProviderConfiguration::validate(
                SntpProviderConfiguration::splitText(providerText));
        if (configuration.isValid()) {
            providers = configuration.providers;
        } else {
            qWarning() << "Ignoring invalid audio-clock provider-list preference:"
                       << configuration.errorMessage;
        }
    }
    // Migrate the former single preferred-server setting without changing the
    // effective v11.2 behavior: preserve that entry first, then append the
    // standard providers and remove aliases owned by the same organization.
    if (providers.isEmpty()) {
        error.clear();
        const QString legacyPreferred = mStore->preference(
            QStringLiteral("audio_clock_ntp_server"), QString(), &error);
        if (!error.isEmpty()) {
            qWarning() << "Unable to load legacy audio-clock server preference:"
                       << error;
        }
        QStringList migratedProviders;
        if (!legacyPreferred.trimmed().isEmpty())
            migratedProviders.append(legacyPreferred);
        migratedProviders.append(
            SntpProviderConfiguration::defaultProviders());
        const SntpProviderConfiguration::ValidationResult configuration =
            SntpProviderConfiguration::validate(migratedProviders);
        providers = configuration.isValid()
            ? configuration.providers
            : SntpProviderConfiguration::defaultProviders();
    }
    bool intervalOk = false;
    const int interval = mStore->preference(
        QStringLiteral("audio_clock_query_interval_seconds"),
        QStringLiteral("60")).toInt(&intervalOk);
    bool rttOk = false;
    const int maxRtt = mStore->preference(
        QStringLiteral("audio_clock_max_rtt_milliseconds"),
        QStringLiteral("250")).toInt(&rttOk);
    mWidget->setPreferences(providers,
                            intervalOk ? interval : 60,
                            rttOk ? maxRtt : 250);
}

void AudioCalibrationController::setSelection(
    const QAudioDevice& device,
    const QString& displayName,
    int nominalSampleRate)
{
    if (isRunning())
        return;
    mSelectedDevice = device;
    mSelectedDisplayName = displayName.trimmed();
    if (mSelectedDisplayName.isEmpty() && !device.isNull())
        mSelectedDisplayName = device.description();
    mSelectedRate = nominalSampleRate;

    // Session statistics belong to the device/rate snapshot that produced
    // them. Clear them before presenting another selection so a completed or
    // canceled run can never appear beneath a different input device.
    mStatistics = {};
    if (mWidget) {
        mWidget->clearSessionResults();
        mWidget->setSelection(mSelectedDisplayName, mSelectedRate);
        mWidget->setStatus(
            !device.isNull() && mSelectedRate > 0
                ? QStringLiteral("Ready to calibrate.")
                : QStringLiteral("Select an input device and sample rate."));
    }
    refreshStoredCalibration();
}

void AudioCalibrationController::setHostIdle(bool idle)
{
    mHostIdle = idle;
    if (mWidget)
        mWidget->setHostIdle(idle);
    updateHistoryDialog();
}

bool AudioCalibrationController::isRunning() const
{
    // Track the logical session state explicitly. QThread::isRunning() is
    // briefly false between Start being accepted and the native thread
    // entering its event loop, which otherwise leaves a small window where a
    // second start or a device change could slip through.
    return mRunning;
}

const AudioCalibrationRecord&
AudioCalibrationController::selectedCalibration() const
{
    return mSelectedRecord;
}

const AudioClockCalibrationStatistics&
AudioCalibrationController::currentStatistics() const
{
    return mStatistics;
}

void AudioCalibrationController::refreshStoredCalibration()
{
    mSelectedRecord = {};
    mHistory.clear();

    if (mStore && !mSelectedDevice.isNull() && mSelectedRate > 0) {
        QString error;
        mHistory = mStore->history(
            mSelectedDevice, mSelectedRate, &error);
        if (!error.isEmpty()) {
            qWarning() << "Unable to load sound-card calibration history:"
                       << error;
        }
        for (const AudioCalibrationRecord& record : mHistory) {
            if (record.active) {
                mSelectedRecord = record;
                break;
            }
        }
    }

    if (mWidget) {
        mWidget->setStoredCalibration(mSelectedRecord);
        mWidget->setHistoryCount(mHistory.size());
    }
    updateHistoryDialog();
    emit selectedCalibrationChanged();
}

bool AudioCalibrationController::historyModificationsAllowed() const
{
    return mHostIdle && !mRunning;
}

const AudioCalibrationRecord *AudioCalibrationController::historyRecord(
    const QString& calibrationId) const
{
    for (const AudioCalibrationRecord& record : mHistory) {
        if (record.calibrationId == calibrationId)
            return &record;
    }
    return nullptr;
}

void AudioCalibrationController::updateHistoryDialog()
{
    if (!mHistoryDialog)
        return;
    mHistoryDialog->setRecords(mHistory, mSelectedRate);
    mHistoryDialog->setModificationEnabled(historyModificationsAllowed());
}

void AudioCalibrationController::showCalibrationHistory()
{
    if (!mWidget || mHistory.isEmpty())
        return;

    if (!mHistoryDialog) {
        auto *dialog = new AudioCalibrationHistoryDialog(mWidget->window());
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &AudioCalibrationHistoryDialog::activateRequested,
                this, &AudioCalibrationController::activateHistoryRecord);
        connect(dialog, &AudioCalibrationHistoryDialog::deleteRequested,
                this, &AudioCalibrationController::deleteHistoryRecord);
        mHistoryDialog = dialog;
    }

    updateHistoryDialog();
    mHistoryDialog->show();
    mHistoryDialog->raise();
    mHistoryDialog->activateWindow();
}

void AudioCalibrationController::activateHistoryRecord(
    const QString& calibrationId)
{
    if (!mStore || !historyModificationsAllowed()) {
        updateHistoryDialog();
        return;
    }
    const AudioCalibrationRecord *record = historyRecord(calibrationId);
    if (!record || record->active)
        return;

    QString error;
    if (!mStore->setActive(mSelectedDevice,
                           mSelectedRate,
                           calibrationId,
                           &error))
    {
        warn(QStringLiteral("Sound-Card Calibration History"), error);
        refreshStoredCalibration();
        return;
    }

    refreshStoredCalibration();
    if (mWidget && mSelectedRecord.valid) {
        QDateTime date = QDateTime::fromString(
            mSelectedRecord.calibratedUtc, Qt::ISODateWithMs);
        if (!date.isValid()) {
            date = QDateTime::fromString(
                mSelectedRecord.calibratedUtc, Qt::ISODate);
        }
        const QString dateText = date.isValid()
            ? date.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"))
            : mSelectedRecord.calibratedUtc;
        mWidget->setStatus(QStringLiteral(
            "%1 calibration from %2 is now active.")
            .arg(AudioCalibrationPresentation::gradeName(
                     mSelectedRecord.qualityGrade),
                 dateText));
    }
}

void AudioCalibrationController::deleteHistoryRecord(
    const QString& calibrationId)
{
    if (!mStore || !historyModificationsAllowed()) {
        updateHistoryDialog();
        return;
    }
    if (!historyRecord(calibrationId))
        return;

    QString error;
    if (!mStore->removeRecord(mSelectedDevice,
                              mSelectedRate,
                              calibrationId,
                              &error))
    {
        warn(QStringLiteral("Sound-Card Calibration History"), error);
        refreshStoredCalibration();
        return;
    }

    refreshStoredCalibration();
    if (mWidget) {
        if (mHistory.isEmpty()) {
            mWidget->setStatus(QStringLiteral(
                "Calibration history is empty; Live timing now uses the nominal sample rate."));
        } else {
            mWidget->setStatus(QStringLiteral(
                "Calibration record deleted; %1 %2 remain.")
                .arg(mHistory.size())
                .arg(mHistory.size() == 1
                         ? QStringLiteral("record")
                         : QStringLiteral("records")));
        }
    }
}

void AudioCalibrationController::presentCrossRunComparison(
    const AudioCalibrationRecord& previousRecord,
    const AudioCalibrationRecord& newRecord)
{
    const AudioCalibrationComparison::Result comparison =
        AudioCalibrationComparison::compare(newRecord, previousRecord);
    if (!comparison.available)
        return;

    if (mWidget) {
        mWidget->setStatus(QStringLiteral(
            "%1 calibration stored. Change from the previously active result: "
            "%2 ppm (%3 s/day).")
            .arg(AudioCalibrationPresentation::gradeName(
                     newRecord.qualityGrade))
            .arg(comparison.differencePpm, 0, 'f', 3)
            .arg(comparison.differenceSecondsPerDay, 0, 'f', 3));
    }

    if (comparison.materiallyDifferent && !mSuppressDialogs) {
        QMessageBox::warning(
            mWidget,
            QStringLiteral("Calibration Changed More Than Expected"),
            QStringLiteral(
                "The new measured sample rate differs from the previously "
                "active calibration by %1 ppm (%2 s/day). This exceeds the "
                "comparison envelope of ±%3 ppm. Temperature, USB power "
                "state, hardware changes, or oscillator aging may be involved. "
                "The previous result remains available in Calibration History.")
                .arg(std::abs(comparison.differencePpm), 0, 'f', 3)
                .arg(std::abs(comparison.differenceSecondsPerDay), 0, 'f', 3)
                .arg(comparison.warningThresholdPpm, 0, 'f', 3));
    }
}

void AudioCalibrationController::savePreferences(
    const QStringList& providerServers, int queryIntervalSeconds,
    int maximumRoundTripMilliseconds)
{
    if (!mStore)
        return;
    const SntpProviderConfiguration::ValidationResult configuration =
        SntpProviderConfiguration::validate(providerServers);
    // Text editing emits debounced preference changes. Do not persist a
    // transient invalid state while the user is midway through an entry; Start
    // Calibration reports the validation error if the edit remains invalid.
    if (!configuration.isValid())
        return;
    QString error;
    if (!mStore->setPreference(
            QStringLiteral("audio_clock_ntp_servers"),
            SntpProviderConfiguration::toText(configuration.providers),
            &error))
    {
        qWarning() << "Unable to save audio-clock provider-list preference:"
                   << error;
    }
    // Retain the first provider in the former setting for downgrade and older
    // build compatibility. New code reads the complete list above.
    error.clear();
    if (!mStore->setPreference(QStringLiteral("audio_clock_ntp_server"),
                               configuration.providers.constFirst(), &error))
        qWarning() << "Unable to save legacy audio-clock server preference:"
                   << error;
    error.clear();
    if (!mStore->setPreference(
            QStringLiteral("audio_clock_query_interval_seconds"),
            QString::number(queryIntervalSeconds), &error))
        qWarning() << "Unable to save audio-clock interval preference:" << error;
    error.clear();
    if (!mStore->setPreference(
            QStringLiteral("audio_clock_max_rtt_milliseconds"),
            QString::number(maximumRoundTripMilliseconds), &error))
        qWarning() << "Unable to save audio-clock RTT preference:" << error;
}

void AudioCalibrationController::startCalibration()
{
    if (isRunning() || !mWidget)
        return;
    if (!mHostIdle) {
        QMessageBox::information(
            mWidget, QStringLiteral("Pause ChronoPulse"),
            QStringLiteral(
                "Stop the current measurement before starting sound-card clock calibration."));
        return;
    }
    const SntpProviderConfiguration::ValidationResult providerConfiguration =
        SntpProviderConfiguration::validate(mWidget->providerServers());
    if (mSelectedDevice.isNull() || mSelectedRate <= 0) {
        warn(QStringLiteral("Calibration Setup Incomplete"),
             QStringLiteral(
                 "Select a valid input device and sample rate."));
        return;
    }
    if (!providerConfiguration.isValid()) {
        warn(QStringLiteral("Time Provider Configuration"),
             providerConfiguration.errorMessage);
        return;
    }
    const QStringList providerServers = providerConfiguration.providers;
    QAudioFormat format;
    format.setSampleRate(mSelectedRate);
    format.setChannelCount(CHANNELS);
    format.setSampleFormat(SAMPLE_FORMAT);
    if (!mSelectedDevice.isFormatSupported(format)) {
        warn(QStringLiteral("Unsupported Audio Format"),
             QStringLiteral(
                 "The selected input device no longer supports %1 Hz mono floating-point capture.")
                 .arg(mSelectedRate));
        return;
    }

    const int queryIntervalSeconds = mWidget->queryIntervalSeconds();
    const int maximumRoundTripMilliseconds =
        mWidget->maximumRoundTripMilliseconds();
    savePreferences(providerServers,
                    queryIntervalSeconds,
                    maximumRoundTripMilliseconds);
    // Reflect the exact normalized and de-duplicated list that the transport
    // will use so the visible configuration never differs from the session.
    mWidget->setPreferences(providerServers,
                            queryIntervalSeconds,
                            maximumRoundTripMilliseconds);
    mStatistics = {};
    mStatistics.nominalSampleRate = mSelectedRate;
    mSessionDevice = mSelectedDevice;
    mSessionDisplayName = mSelectedDisplayName;
    mSessionServers = providerServers;
    mSessionRate = mSelectedRate;
    mApplyPending = false;
    mHighestAnnouncedGrade = AudioCalibrationGrade::Unavailable;
    mWidget->setStopping(false);
    mWidget->setStatistics(mStatistics);
    const int providerCount = static_cast<int>(providerServers.size());
    mWidget->setStatus(QStringLiteral(
        "Starting the calibration session with %1 configured time provider%2…")
        .arg(providerCount)
        .arg(providerCount == 1 ? QString() : QStringLiteral("s")));
    QThread *thread = new QThread(this);
    AudioClockCalibrationWorker *worker = new AudioClockCalibrationWorker;
    worker->moveToThread(thread);
    mThread = thread;
    mWorker = worker;

    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &AudioClockCalibrationWorker::finished,
            thread, &QThread::quit, Qt::DirectConnection);
    connect(worker, &AudioClockCalibrationWorker::statisticsUpdated,
            this, &AudioCalibrationController::handleStatistics,
            Qt::QueuedConnection);
    connect(worker, &AudioClockCalibrationWorker::statusChanged,
            this, [this](const QString& status) {
                if (mWidget)
                    mWidget->setStatus(status);
            }, Qt::QueuedConnection);
    connect(worker, &AudioClockCalibrationWorker::failed,
            this, &AudioCalibrationController::handleWorkerFailed,
            Qt::QueuedConnection);
    connect(thread, &QThread::finished,
            this, &AudioCalibrationController::handleThreadFinished);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);

    const QAudioDevice device = mSessionDevice;
    const QString displayName = mSessionDisplayName;
    const int rate = mSessionRate;
    const int interval = queryIntervalSeconds;
    const int maxRtt = maximumRoundTripMilliseconds;
    const double warmStartRate = (mSelectedRecord.valid
                                  && mSelectedRecord.nominalSampleRate == rate)
        ? mSelectedRecord.measuredSampleRate : 0.0;
    connect(thread, &QThread::started, worker,
            [worker, device, displayName, rate, providerServers, interval,
             maxRtt, warmStartRate]() {
                worker->start(device, displayName, rate, providerServers,
                              interval, maxRtt, warmStartRate);
            });

    setRunningState(true);
    thread->start(QThread::HighPriority);
}

void AudioCalibrationController::handleStatistics(
    const AudioClockCalibrationStatistics& statistics)
{
    mStatistics = statistics;
    if (mWidget)
        mWidget->setStatistics(statistics);

    if (!mWidget
        || AudioCalibrationPolicy::gradeAtLeast(
            mHighestAnnouncedGrade, statistics.qualityGrade)
        || !AudioCalibrationPolicy::gradeAtLeast(
            statistics.qualityGrade, AudioCalibrationGrade::Operational))
    {
        return;
    }

    mHighestAnnouncedGrade = statistics.qualityGrade;
    const QString gradeName =
        AudioCalibrationPresentation::gradeName(statistics.qualityGrade);
    const QString message = statistics.qualityGrade
            == AudioCalibrationGrade::Reference
        ? QStringLiteral(
              "Optional Reference grade achieved. Finish & Apply when ready.")
        : (statistics.qualityGrade == AudioCalibrationGrade::Precision
               ? QStringLiteral(
                     "Precision calibration achieved. Apply now or continue "
                     "toward optional Reference grade.")
               : QStringLiteral(
                     "Operational calibration achieved. Continuing toward "
                     "Precision is recommended."));
    mWidget->setStatus(message);
    QApplication::alert(mWidget->window(), 3000);
    qInfo() << "Audio calibration grade achieved:" << gradeName;
}

void AudioCalibrationController::finishAndApply()
{
    if (!mStatistics.haveEstimate
        || !mStatistics.haveUncertainty
        || !mStatistics.audioContinuityValid
        || !AudioCalibrationPolicy::gradeAtLeast(
            mStatistics.qualityGrade, AudioCalibrationGrade::Operational))
    {
        return;
    }

    if (mStatistics.qualityGrade == AudioCalibrationGrade::Operational) {
        const QMessageBox::StandardButton answer = QMessageBox::warning(
            mWidget,
            QStringLiteral("Apply Operational Calibration?"),
            QStringLiteral(
                "This result is Operational, with an authoritative timebase "
                "allowance of ±%1 ppm (up to ±%2 s/day of Rate Error). "
                "Precision (%3) is the recommended completion point. "
                "Apply this Operational result anyway?")
                .arg(mStatistics.uncertaintyPpm, 0, 'f', 3)
                .arg(mStatistics.uncertaintySecondsPerDay, 0, 'f', 4)
                .arg(AudioCalibrationPresentation::gradeRequirementSummary(
                    AudioCalibrationGrade::Precision)),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    stopSession(true);
}

void AudioCalibrationController::cancelCalibration()
{
    stopSession(false);
}

void AudioCalibrationController::cancelBecause(const QString& reason)
{
    if (!isRunning())
        return;
    mApplyPending = false;
    if (mWidget)
        mWidget->setStatus(reason);
    stopSession(false);
}

void AudioCalibrationController::stopSession(bool applyResult)
{
    if (!isRunning())
        return;
    mApplyPending = applyResult
        && mStatistics.haveEstimate
        && mStatistics.haveUncertainty
        && mStatistics.audioContinuityValid
        && AudioCalibrationPolicy::gradeAtLeast(
            mStatistics.qualityGrade, AudioCalibrationGrade::Operational);
    if (mWidget) {
        mWidget->setStopping(true);
        mWidget->setStatus(applyResult
            ? QStringLiteral("Finishing and saving calibration…")
            : QStringLiteral("Canceling calibration…"));
    }
    if (mWorker) {
        QMetaObject::invokeMethod(mWorker, "stop", Qt::QueuedConnection);
    } else if (mThread) {
        mThread->quit();
    }
}

void AudioCalibrationController::handleWorkerFailed(const QString& message)
{
    mApplyPending = false;
    if (!mSuppressDialogs)
        warn(QStringLiteral("Calibration Failed"), message);
    if (mWidget)
        mWidget->setStatus(message, true);
}

void AudioCalibrationController::handleThreadFinished()
{
    const bool applyRequested = mApplyPending;
    const AudioCalibrationGrade appliedGrade = mStatistics.qualityGrade;
    const AudioCalibrationRecord previousRecord = mSelectedRecord;
    bool saved = false;
    QString savedCalibrationId;

    if (applyRequested && mStore) {
        QString error;
        saved = mStore->save(
            mSessionDevice,
            mSessionDisplayName,
            mSessionRate,
            mStatistics,
            mSessionServers,
            &savedCalibrationId,
            &error);
        if (!saved && !mSuppressDialogs)
            warn(QStringLiteral("Calibration Save Failed"), error);
    }

    mApplyPending = false;
    mWorker = nullptr;
    mThread = nullptr;
    mSessionDevice = QAudioDevice();
    mSessionDisplayName.clear();
    mSessionServers.clear();
    mSessionRate = 0;
    setRunningState(false);

    // Once the session is over, the results grid represents the active stored
    // calibration rather than transient data from a canceled or failed run.
    mStatistics = {};
    if (mWidget)
        mWidget->clearSessionResults();
    emit requestReloadAudioDevices();
    refreshStoredCalibration();

    if (mWidget && !mWidget->statusIsFailure()) {
        if (saved && mSelectedRecord.valid) {
            mWidget->setStatus(QStringLiteral(
                "%1 calibration finished and stored as a new history record.")
                .arg(AudioCalibrationPresentation::gradeName(appliedGrade)));
        } else if (applyRequested) {
            mWidget->setStatus(
                QStringLiteral(
                    "Calibration finished, but the result was not stored."),
                true);
        } else {
            mWidget->setStatus(
                QStringLiteral("Calibration canceled; no result was stored."));
        }
    }

    // A comparison is more useful than the generic completion message. Apply
    // it last so the signed change remains visible after a successful save.
    if (saved && mSelectedRecord.valid
        && mSelectedRecord.calibrationId == savedCalibrationId)
    {
        presentCrossRunComparison(previousRecord, mSelectedRecord);
    }
}

void AudioCalibrationController::resetCalibration()
{
    if (mHistory.isEmpty() || !mWidget)
        return;
    if (!historyModificationsAllowed()) {
        updateHistoryDialog();
        return;
    }

    const QMessageBox::StandardButton answer = QMessageBox::question(
        mWidget,
        QStringLiteral("Delete Calibration History"),
        QStringLiteral(
            "Delete all %1 retained calibration record%2 for the selected "
            "input device and sample rate? This cannot be undone.")
            .arg(mHistory.size())
            .arg(mHistory.size() == 1 ? QString() : QStringLiteral("s")),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;

    QString error;
    if (!mStore || !mStore->remove(mSelectedDevice, mSelectedRate, &error)) {
        warn(QStringLiteral("Delete Calibration History"),
             QStringLiteral(
                 "The calibration history could not be removed.\n\n%1")
                 .arg(error));
        return;
    }

    mStatistics = {};
    mWidget->clearSessionResults();
    refreshStoredCalibration();
    mWidget->setStatus(QStringLiteral(
        "Calibration history removed; nominal sample rate is active."));
}

void AudioCalibrationController::setCalibrationEnabled(bool enabled)
{
    if (!mSelectedRecord.valid || !mStore)
        return;
    if (!historyModificationsAllowed()) {
        // The checkbox is normally disabled while a measurement owns the
        // timing path. Re-present the stored value as a final guard against a
        // queued or programmatic toggle changing the timebase mid-run.
        if (mWidget)
            mWidget->setStoredCalibration(mSelectedRecord);
        return;
    }

    QString error;
    if (!mStore->setEnabled(mSelectedDevice, mSelectedRate, enabled, &error)) {
        warn(QStringLiteral("Sound-Card Calibration"), error);
        refreshStoredCalibration();
        return;
    }
    refreshStoredCalibration();
}

void AudioCalibrationController::setRunningState(bool running)
{
    if (mRunning == running)
        return;
    mRunning = running;
    if (mWidget)
        mWidget->setRunning(running);
    updateHistoryDialog();
    emit runningChanged(running);
}

bool AudioCalibrationController::shutdownAndWait(int timeoutMilliseconds)
{
    mSuppressDialogs = true;
    mApplyPending = false;

    QThread *thread = mThread.data();
    if (!thread) {
        setRunningState(false);
        return true;
    }

    // Queue the worker's normal stop path so QAudioSource, timers, DNS, and
    // UDP state are released on the worker thread that owns them. The worker's
    // finished() signal then quits the QThread event loop.
    if (mWorker)
        QMetaObject::invokeMethod(mWorker, "stop", Qt::QueuedConnection);
    else
        thread->quit();

    const int gracefulTimeout = qMax(0, timeoutMilliseconds);
    const bool stoppedWithinDeadline = thread->wait(gracefulTimeout);
    if (!stoppedWithinDeadline) {
        // Give a slow platform backend one final, still-bounded cooperative
        // chance. requestInterruption() is advisory; quit() asks the event loop
        // to exit once any currently executing backend call returns.
        qWarning() << "Audio calibration worker exceeded the"
                   << gracefulTimeout
                   << "millisecond shutdown deadline; issuing final cooperative stop.";
        thread->requestInterruption();
        if (mWorker)
            QMetaObject::invokeMethod(mWorker, "stop", Qt::QueuedConnection);
        thread->quit();

        // Keep the total shutdown time bounded. A shorter final grace period
        // is enough to absorb a late callback without repeating the full user-
        // supplied deadline. The 250 ms minimum also makes timeout=0 useful in
        // tests and emergency teardown paths.
        const int finalGraceTimeout = qBound(250, gracefulTimeout / 2, 2000);
        if (!thread->wait(finalGraceTimeout) && !thread->isFinished()) {
            // A permanently blocked operating-system audio backend must not
            // freeze application shutdown. Disconnect every route back into
            // this controller and remove the QThread from QObject parent
            // ownership. The worker and all resources it owns remain alive
            // until the native thread eventually exits; the existing
            // QThread::finished -> deleteLater connections then reclaim them.
            // If the backend never returns, the isolated objects intentionally
            // survive until process exit rather than being destroyed while in
            // use. No force-termination API or unbounded wait is used.
            const qint64 totalWaitMilliseconds =
                static_cast<qint64>(gracefulTimeout) + finalGraceTimeout;
            qCritical() << "Audio calibration worker remained blocked after"
                        << totalWaitMilliseconds
                        << "milliseconds; isolating the session to keep shutdown bounded.";

            if (mWorker) {
                QObject::disconnect(mWorker, nullptr, this, nullptr);
                QObject::disconnect(this, nullptr, mWorker, nullptr);
            }
            QObject::disconnect(thread, nullptr, this, nullptr);
            if (thread->parent() == this)
                thread->setParent(nullptr);

            mWorker = nullptr;
            mThread = nullptr;
            mSessionDevice = QAudioDevice();
            mSessionDisplayName.clear();
            mSessionServers.clear();
            mSessionRate = 0;
            setRunningState(false);
            return false;
        }
    }

    // MainWindow calls this during teardown while the GUI event loop may no
    // longer deliver the queued handleThreadFinished() callback. Finalize the
    // controller state explicitly after the join and suppress late callbacks.
    if (mWorker)
        QObject::disconnect(mWorker, nullptr, this, nullptr);
    QObject::disconnect(thread, nullptr, this, nullptr);
    mWorker = nullptr;
    mThread = nullptr;
    mSessionDevice = QAudioDevice();
    mSessionDisplayName.clear();
    mSessionServers.clear();
    mSessionRate = 0;
    setRunningState(false);
    return stoppedWithinDeadline;
}

void AudioCalibrationController::warn(
    const QString& title, const QString& message)
{
    if (!mSuppressDialogs)
        QMessageBox::warning(mWidget, title, message);
}
