#include "AudioCalibrationWidget.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationPresentation.h"
#include "AudioCalibrationUnits.h"
#include "SntpProviderConfiguration.h"
#include "./ui_AudioCalibrationWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>

#include <array>
#include <cmath>

AudioCalibrationWidget::AudioCalibrationWidget(QWidget *parent)
    : QWidget(parent),
      mUi(std::make_unique<Ui::AudioCalibrationWidget>())
{
    mUi->setupUi(this);
    mUi->AudioCalibrationProvidersPlainTextEdit->setPlainText(
        SntpProviderConfiguration::toText(
            SntpProviderConfiguration::defaultProviders()));
    setObjectName(QStringLiteral("AudioClockCalibrationPage"));
    mUi->AudioClockCalibrationExplanationLabel->setText(
        AudioCalibrationPresentation::calibrationOverviewText());

    constexpr std::array<int, 5> intervals = {15, 30, 60, 120, 300};
    const int itemCount = qMin(mUi->AudioCalibrationIntervalComboBox->count(),
                               static_cast<int>(intervals.size()));
    for (int index = 0; index < itemCount; ++index) {
        mUi->AudioCalibrationIntervalComboBox->setItemData(
            index, intervals[static_cast<std::size_t>(index)]);
    }

    connect(mUi->WatchAnalysisPrimaryButton, &QPushButton::clicked,
            this, &AudioCalibrationWidget::startRequested);
    connect(mUi->AudioCalibrationFinishButton, &QPushButton::clicked,
            this, &AudioCalibrationWidget::finishRequested);
    connect(mUi->AudioCalibrationCancelButton, &QPushButton::clicked,
            this, &AudioCalibrationWidget::cancelRequested);
    connect(mUi->AudioCalibrationResetButton, &QPushButton::clicked,
            this, &AudioCalibrationWidget::resetRequested);
    connect(mUi->AudioCalibrationHistoryButton, &QPushButton::clicked,
            this, &AudioCalibrationWidget::historyRequested);
    connect(mUi->AudioCalibrationUseCheckBox, &QCheckBox::toggled,
            this, &AudioCalibrationWidget::useCalibrationChanged);

    mPreferenceSaveTimer = new QTimer(this);
    mPreferenceSaveTimer->setSingleShot(true);
    mPreferenceSaveTimer->setInterval(400);
    connect(mPreferenceSaveTimer, &QTimer::timeout, this, [this]() {
        emit preferencesChanged(providerServers(), queryIntervalSeconds(),
                                maximumRoundTripMilliseconds());
    });
    const auto schedulePreferenceSave = [this]() {
        mPreferenceSaveTimer->start();
    };
    connect(mUi->AudioCalibrationProvidersPlainTextEdit,
            &QPlainTextEdit::textChanged, this, [this, schedulePreferenceSave]() {
                updateControlPresentation();
                schedulePreferenceSave();
            });
    connect(mUi->AudioCalibrationIntervalComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this, [schedulePreferenceSave](int) { schedulePreferenceSave(); });
    connect(mUi->AudioCalibrationMaxRttSpinBox,
            qOverload<int>(&QSpinBox::valueChanged),
            this, [schedulePreferenceSave](int) { schedulePreferenceSave(); });
    connect(mUi->AudioCalibrationRestoreDefaultProvidersButton,
            &QPushButton::clicked, this, [this]() {
                mUi->AudioCalibrationProvidersPlainTextEdit->setPlainText(
                    SntpProviderConfiguration::toText(
                        SntpProviderConfiguration::defaultProviders()));
            });

    updateUi();
}

AudioCalibrationWidget::~AudioCalibrationWidget() = default;

QStringList AudioCalibrationWidget::providerServers() const
{
    return SntpProviderConfiguration::splitText(
        mUi->AudioCalibrationProvidersPlainTextEdit->toPlainText());
}

int AudioCalibrationWidget::queryIntervalSeconds() const
{
    return mUi->AudioCalibrationIntervalComboBox->currentData().toInt();
}

int AudioCalibrationWidget::maximumRoundTripMilliseconds() const
{
    return mUi->AudioCalibrationMaxRttSpinBox->value();
}

void AudioCalibrationWidget::setPreferences(
    const QStringList& providerServers, int queryIntervalSeconds,
    int maximumRoundTripMilliseconds)
{
    const QSignalBlocker providerBlocker(
        mUi->AudioCalibrationProvidersPlainTextEdit);
    const QSignalBlocker intervalBlocker(
        mUi->AudioCalibrationIntervalComboBox);
    const QSignalBlocker rttBlocker(mUi->AudioCalibrationMaxRttSpinBox);
    const SntpProviderConfiguration::ValidationResult configuration =
        SntpProviderConfiguration::validate(providerServers);
    const QStringList displayProviders = configuration.isValid()
        ? configuration.providers
        : SntpProviderConfiguration::defaultProviders();
    mUi->AudioCalibrationProvidersPlainTextEdit->setPlainText(
        SntpProviderConfiguration::toText(displayProviders));
    const int index = mUi->AudioCalibrationIntervalComboBox->findData(
        queryIntervalSeconds);
    if (index >= 0)
        mUi->AudioCalibrationIntervalComboBox->setCurrentIndex(index);
    mUi->AudioCalibrationMaxRttSpinBox->setValue(
        maximumRoundTripMilliseconds);
    updateControlPresentation();
}

void AudioCalibrationWidget::setSelection(
    const QString& deviceDisplayName, int nominalSampleRate)
{
    mDeviceDisplayName = deviceDisplayName;
    mNominalSampleRate = nominalSampleRate;
    updateUi();
}

void AudioCalibrationWidget::setHostIdle(bool idle)
{
    mHostIdle = idle;
    updateUi();
}

void AudioCalibrationWidget::setRunning(bool running)
{
    mRunning = running;
    if (!running)
        mStopping = false;
    updateUi();
}

void AudioCalibrationWidget::setStopping(bool stopping)
{
    mStopping = stopping;
    updateUi();
}

void AudioCalibrationWidget::setStatistics(
    const AudioClockCalibrationStatistics& statistics)
{
    mStatistics = statistics;
    updateUi();
}

void AudioCalibrationWidget::setStoredCalibration(
    const AudioCalibrationRecord& record)
{
    mStoredRecord = record;
    updateUi();
}

void AudioCalibrationWidget::setHistoryCount(int recordCount)
{
    mHistoryCount = qMax(0, recordCount);
    updateUi();
}

void AudioCalibrationWidget::setStatus(const QString& text, bool failed)
{
    mUi->AudioCalibrationStatusLabel->setProperty(
        "calibrationFailed", failed);
    mUi->AudioCalibrationStatusLabel->setText(text);
    repolish(mUi->AudioCalibrationStatusLabel);
}

bool AudioCalibrationWidget::statusIsFailure() const
{
    return mUi->AudioCalibrationStatusLabel->property(
        "calibrationFailed").toBool();
}

void AudioCalibrationWidget::clearSessionResults()
{
    mStatistics = AudioClockCalibrationStatistics{};
    updateUi();
}

QString AudioCalibrationWidget::formatElapsed(qint64 totalSeconds)
{
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 seconds = totalSeconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'));
}

void AudioCalibrationWidget::repolish(QWidget *widget)
{
    if (!widget)
        return;
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

void AudioCalibrationWidget::updateQualityLabel(
    AudioCalibrationGrade grade, int score)
{
    mUi->AudioCalibrationQualityValueLabel->setText(
        AudioCalibrationPresentation::qualityLabel(grade, score));
    mUi->AudioCalibrationQualityValueLabel->setToolTip(
        AudioCalibrationPresentation::gradeRequirementsToolTip());
    mUi->AudioCalibrationQualityValueLabel->setProperty(
        "qualityBand", AudioCalibrationPresentation::gradeProperty(grade));
    repolish(mUi->AudioCalibrationQualityValueLabel);
}

void AudioCalibrationWidget::updateUi()
{
    updateSelectionPresentation();
    updateControlPresentation();
    updateResultPresentation();
    updateSavedCalibrationPresentation();
}

void AudioCalibrationWidget::updateSelectionPresentation()
{
    mUi->AudioCalibrationDeviceValueLabel->setText(
        mDeviceDisplayName.isEmpty()
            ? QStringLiteral("No input device selected")
            : mDeviceDisplayName);
    mUi->AudioCalibrationNominalRateValueLabel->setText(
        mNominalSampleRate > 0
            ? QStringLiteral("%1 Hz").arg(mNominalSampleRate)
            : QStringLiteral("No supported rate selected"));
}

void AudioCalibrationWidget::updateControlPresentation()
{
    mUi->WatchAnalysisPrimaryButton->setText(
        mRunning ? QStringLiteral("Calibration Running…")
                 : QStringLiteral("Start Calibration"));
    mUi->WatchAnalysisPrimaryButton->setToolTip(
        mRunning
            ? QStringLiteral(
                  "Sound-card clock calibration is running. Precision is the "
                  "normal completion point; continuing toward Reference is optional.")
            : QStringLiteral("Start sound-card clock calibration."));
    mUi->WatchAnalysisPrimaryButton->setProperty(
        "calibrationRunning", mRunning);
    mUi->AudioCalibrationStatusLabel->setProperty(
        "calibrationRunning", mRunning);
    repolish(mUi->WatchAnalysisPrimaryButton);
    repolish(mUi->AudioCalibrationStatusLabel);

    switch (mStatistics.qualityGrade) {
    case AudioCalibrationGrade::Reference:
        mUi->AudioCalibrationFinishButton->setText(
            QStringLiteral("Finish & Apply Reference"));
        break;
    case AudioCalibrationGrade::Precision:
        mUi->AudioCalibrationFinishButton->setText(
            QStringLiteral("Finish & Apply Precision"));
        break;
    case AudioCalibrationGrade::Operational:
        mUi->AudioCalibrationFinishButton->setText(
            QStringLiteral("Finish & Apply Operational"));
        break;
    case AudioCalibrationGrade::Collecting:
    case AudioCalibrationGrade::Unavailable:
    default:
        mUi->AudioCalibrationFinishButton->setText(
            QStringLiteral("Finish & Apply"));
        break;
    }

    if (mStatistics.qualityGrade == AudioCalibrationGrade::Precision) {
        mUi->AudioCalibrationFinishButton->setToolTip(QStringLiteral(
            "Apply the recommended Precision result now. Leaving the run "
            "active may reach optional Reference grade."));
    } else if (mStatistics.qualityGrade
               == AudioCalibrationGrade::Reference)
    {
        mUi->AudioCalibrationFinishButton->setToolTip(
            QStringLiteral("Apply the optional Reference-grade result."));
    } else {
        mUi->AudioCalibrationFinishButton->setToolTip(QStringLiteral(
            "Operational results can be applied with confirmation. "
            "Collecting results cannot be applied."));
    }

    const SntpProviderConfiguration::ValidationResult providerConfiguration =
        SntpProviderConfiguration::validate(providerServers());
    if (providerConfiguration.isValid()) {
        const int providerCount = static_cast<int>(
            providerConfiguration.providers.size());
        mUi->AudioCalibrationProvidersExplanationLabel->setText(
            QStringLiteral(
                "%1 distinct provider%2 configured. %3 is preferred; all "
                "listed providers may be used.")
                .arg(providerCount)
                .arg(providerCount == 1 ? QString() : QStringLiteral("s"))
                .arg(providerConfiguration.providers.constFirst()));
    } else {
        mUi->AudioCalibrationProvidersExplanationLabel->setText(
            providerConfiguration.errorMessage);
    }
    const bool selectionReady = !mDeviceDisplayName.isEmpty()
        && mNominalSampleRate > 0
        && providerConfiguration.isValid();
    mUi->WatchAnalysisPrimaryButton->setEnabled(
        !mRunning && mHostIdle && selectionReady);
    mUi->AudioCalibrationFinishButton->setEnabled(
        mRunning && !mStopping && mStatistics.haveEstimate
        && mStatistics.haveUncertainty
        && mStatistics.audioContinuityValid
        && AudioCalibrationPolicy::gradeAtLeast(
            mStatistics.qualityGrade, AudioCalibrationGrade::Operational));
    mUi->AudioCalibrationCancelButton->setEnabled(
        mRunning && !mStopping);
    mUi->AudioCalibrationProvidersPlainTextEdit->setEnabled(!mRunning);
    mUi->AudioCalibrationRestoreDefaultProvidersButton->setEnabled(!mRunning);
    mUi->AudioCalibrationIntervalComboBox->setEnabled(!mRunning);
    mUi->AudioCalibrationMaxRttSpinBox->setEnabled(!mRunning);

    // Enabling, disabling, or deleting a calibration changes the Live
    // sample-to-time conversion. Keep those controls locked while a normal
    // measurement owns that timebase.
    mUi->AudioCalibrationResetButton->setEnabled(
        !mRunning && mHostIdle && mHistoryCount > 0);
    // History remains readable while Live measurement or calibration owns the
    // timebase. The controller makes the dialog read-only in that state, so
    // users can inspect diagnostics without risking a conversion change.
    mUi->AudioCalibrationHistoryButton->setEnabled(mHistoryCount > 0);
    mUi->AudioCalibrationHistoryButton->setToolTip(
        mHistoryCount <= 0
            ? QStringLiteral("No calibration history is available for this device and rate.")
            : (!mRunning && mHostIdle
                   ? QStringLiteral("View, activate, export, or delete retained calibration records.")
                   : QStringLiteral("View or export calibration history. Stop the active measurement before activating or deleting a record.")));
    mUi->AudioCalibrationHistoryButton->setText(
        mHistoryCount == 1
            ? QStringLiteral("Calibration History… (1 record)")
            : QStringLiteral("Calibration History… (%1 records)")
                  .arg(mHistoryCount));
    mUi->AudioCalibrationUseCheckBox->setEnabled(
        !mRunning && mHostIdle && mStoredRecord.valid);
    const QSignalBlocker blocker(mUi->AudioCalibrationUseCheckBox);
    mUi->AudioCalibrationUseCheckBox->setChecked(
        mStoredRecord.valid && mStoredRecord.enabled);
}

void AudioCalibrationWidget::updateResultPresentation()
{
    if (mRunning || mStatistics.acceptedObservations > 0) {
        updateSessionPresentation();
    } else if (mStoredRecord.valid) {
        updateStoredResultPresentation();
    } else {
        clearResultPresentation();
    }
}

void AudioCalibrationWidget::updateSessionPresentation()
{
    mUi->AudioCalibrationElapsedValueLabel->setText(
        QStringLiteral("%1 total; %2 analyzed")
            .arg(formatElapsed(mStatistics.elapsedSeconds),
                 formatElapsed(static_cast<qint64>(
                     std::floor(mStatistics.observationSpanSeconds)))));
    mUi->AudioCalibrationObservationsValueLabel->setText(
        QStringLiteral("%1 accepted / %2 rejected")
            .arg(mStatistics.acceptedObservations)
            .arg(mStatistics.rejectedObservations));
    mUi->AudioCalibrationObservationsValueLabel->setToolTip(
        QStringLiteral(
            "All %1 accepted observations contribute to the authoritative "
            "regression. Delay and robust weighting produce %2 effective "
            "observations for confidence and grade assessment.")
            .arg(mStatistics.acceptedObservations)
            .arg(mStatistics.effectiveObservations, 0, 'f', 1));
    mUi->AudioCalibrationContinuityValueLabel->setText(
        mStatistics.audioContinuityValid
            ? QStringLiteral("Continuous; no interruption detected")
            : QStringLiteral("Invalidated by %1 interruption(s)")
                  .arg(mStatistics.audioDiscontinuities));
    mUi->AudioCalibrationRttValueLabel->setText(
        mStatistics.acceptedObservations > 0
            ? QStringLiteral("%1 ms last; %2 ms median")
                  .arg(mStatistics.lastRoundTripMilliseconds, 0, 'f', 1)
                  .arg(mStatistics.medianRoundTripMilliseconds, 0, 'f', 1)
            : QStringLiteral("Waiting for first accepted observation"));

    updateSessionComponentPresentation();
    if (!mStatistics.haveEstimate) {
        mUi->AudioCalibrationMeasuredRateValueLabel->setText(
            QStringLiteral("Waiting for at least two accepted observations"));
        mUi->AudioCalibrationErrorValueLabel->setText(QStringLiteral("—"));
        mUi->AudioCalibrationDailyErrorValueLabel->setText(
            QStringLiteral("—"));
        mUi->AudioCalibrationStatistical95ValueLabel->setText(
            QStringLiteral("Calculating…"));
        setPendingUncertaintyPresentation();
        return;
    }

    updateSessionEstimatePresentation();
    if (mStatistics.haveUncertainty)
        updateSessionUncertaintyPresentation();
    else
        setPendingUncertaintyPresentation();
}

void AudioCalibrationWidget::updateSessionEstimatePresentation()
{
    mUi->AudioCalibrationMeasuredRateValueLabel->setText(
        mStatistics.usingWarmStart
            ? QStringLiteral("%1 Hz (previous calibration; verifying…)")
                  .arg(mStatistics.measuredSampleRate, 0, 'f', 6)
            : QStringLiteral("%1 Hz")
                  .arg(mStatistics.measuredSampleRate, 0, 'f', 6));
    mUi->AudioCalibrationErrorValueLabel->setText(
        mStatistics.usingWarmStart
            ? QStringLiteral("%1 ppm (provisional)")
                  .arg(mStatistics.errorPpm, 0, 'f', 3)
            : QStringLiteral("%1 ppm")
                  .arg(mStatistics.errorPpm, 0, 'f', 3));
    mUi->AudioCalibrationDailyErrorValueLabel->setText(
        QStringLiteral("%1 s/day")
            .arg(mStatistics.secondsPerDay, 0, 'f', 4));
    mUi->AudioCalibrationStatistical95ValueLabel->setText(
        mStatistics.haveStatistical95Interval
            ? QStringLiteral("±%1 ppm (±%2 s/day; Student's t, df=%3)")
                  .arg(mStatistics.statistical95Ppm, 0, 'f', 3)
                  .arg(mStatistics.statistical95SecondsPerDay, 0, 'f', 4)
                  .arg(mStatistics.statisticalDegreesOfFreedom)
            : QStringLiteral(
                  "Calculating… at least three observations required"));
}

void AudioCalibrationWidget::updateSessionComponentPresentation()
{
    if (mStatistics.qualifiedNetworkEndpointCount > 0) {
        mUi->AudioCalibrationNetworkAllowanceValueLabel->setText(
            QStringLiteral("±%1 ppm (%2 qualified endpoint%3; %4 ms low-delay RTT)")
                .arg(mStatistics.networkUncertaintyFloorPpm, 0, 'f', 3)
                .arg(mStatistics.qualifiedNetworkEndpointCount)
                .arg(mStatistics.qualifiedNetworkEndpointCount == 1
                         ? QString() : QStringLiteral("s"))
                .arg(mStatistics
                         .representativeBestEndpointRoundTripMilliseconds,
                     0, 'f', 1));
    } else {
        mUi->AudioCalibrationNetworkAllowanceValueLabel->setText(
            QStringLiteral("Collecting qualified endpoint paths…"));
    }

    if (mStatistics.haveTemporalStability) {
        mUi->AudioCalibrationTemporalStabilityValueLabel->setText(
            QStringLiteral(
                "Diagnostic only: ±%1 ppm (resolution ±%2; halves %3 / %4 ppm; %5 blocks)")
                .arg(mStatistics.temporalStabilityPpm, 0, 'f', 3)
                .arg(mStatistics.temporalStabilityResolutionPpm, 0, 'f', 3)
                .arg(mStatistics.firstHalfErrorPpm, 0, 'f', 3)
                .arg(mStatistics.secondHalfErrorPpm, 0, 'f', 3)
                .arg(mStatistics.qualifiedTemporalBlockCount));
    } else {
        mUi->AudioCalibrationTemporalStabilityValueLabel->setText(
            QStringLiteral("Diagnostic only: collecting time segments…"));
    }

    if (mStatistics.haveEndpointAgreement) {
        const QString providerDiagnostic =
            mStatistics.endpointAgreementPpm <= 0.0
            ? QStringLiteral(
                  "Diagnostic only: no provider-slope disagreement resolved "
                  "at ±%1 ppm resolution (%2 of %3 providers qualified)")
                  .arg(mStatistics.endpointAgreementResolutionPpm, 0, 'f', 3)
                  .arg(mStatistics.qualifiedIndependentProviders)
                  .arg(mStatistics.observedIndependentProviders)
            : QStringLiteral(
                  "Diagnostic only: resolved provider-slope spread ±%1 ppm "
                  "(resolution ±%2; %3 of %4 providers qualified)")
                  .arg(mStatistics.endpointAgreementPpm, 0, 'f', 3)
                  .arg(mStatistics.endpointAgreementResolutionPpm, 0, 'f', 3)
                  .arg(mStatistics.qualifiedIndependentProviders)
                  .arg(mStatistics.observedIndependentProviders);
        mUi->AudioCalibrationProviderAgreementValueLabel->setText(
            providerDiagnostic);
    } else {
        mUi->AudioCalibrationProviderAgreementValueLabel->setText(
            QStringLiteral("Diagnostic only: %1 of %2 independent providers qualified; %3 endpoint replacement%4")
                .arg(mStatistics.qualifiedIndependentProviders)
                .arg(mStatistics.observedIndependentProviders)
                .arg(mStatistics.endpointReplacementCount)
                .arg(mStatistics.endpointReplacementCount == 1
                         ? QString() : QStringLiteral("s")));
    }
}

void AudioCalibrationWidget::updateSessionUncertaintyPresentation()
{
    mUi->AudioCalibrationUncertaintyValueLabel->setText(
        QStringLiteral("±%1 s/day (±%2 ppm)")
            .arg(mStatistics.uncertaintySecondsPerDay, 0, 'f', 4)
            .arg(mStatistics.uncertaintyPpm, 0, 'f', 3));
    mUi->AudioCalibrationUncertaintyValueLabel->setToolTip(
        QStringLiteral(
            "Authoritative maximum of the whole-run statistical interval "
            "(±%1 ppm) and Internet path allowance (±%2 ppm). Temporal and "
            "provider-slope values are retained as diagnostics only.")
            .arg(mStatistics.statistical95Ppm, 0, 'f', 3)
            .arg(mStatistics.networkUncertaintyFloorPpm, 0, 'f', 3));

    updateQualityLabel(mStatistics.qualityGrade, mStatistics.qualityScore);
    if (mStatistics.gradeConfirmationInProgress) {
        mUi->AudioCalibrationQualityValueLabel->setText(
            QStringLiteral("%1\n%2 criteria satisfied; %3 more accepted observation%4 required")
                .arg(AudioCalibrationPresentation::qualityLabel(
                         mStatistics.qualityGrade,
                         mStatistics.qualityScore),
                     AudioCalibrationPresentation::gradeName(
                         mStatistics.confirmationCandidateGrade))
                .arg(mStatistics.gradeConfirmationRemainingObservations)
                .arg(mStatistics.gradeConfirmationRemainingObservations == 1
                         ? QString() : QStringLiteral("s")));
    }

    mUi->AudioCalibrationRateAllowanceValueLabel->setText(
        QStringLiteral("±%1 s/day maximum effect")
            .arg(mStatistics.uncertaintySecondsPerDay, 0, 'f', 4));
    updateGradeProgressPresentation();
}

void AudioCalibrationWidget::updateGradeProgressPresentation()
{
    if (mStatistics.qualityGrade == AudioCalibrationGrade::Reference) {
        mUi->AudioCalibrationLimitingFactorValueLabel->setText(
            QStringLiteral("None; optional Reference grade achieved"));
        mUi->AudioCalibrationNextGradeValueLabel->setText(
            AudioCalibrationPresentation::highestOptionalGradeSummary());
        return;
    }

    if (mStatistics.gradeConfirmationInProgress) {
        const QString candidate = AudioCalibrationPresentation::gradeName(
            mStatistics.confirmationCandidateGrade);
        mUi->AudioCalibrationLimitingFactorValueLabel->setText(
            QStringLiteral("Three-observation confirmation for %1")
                .arg(candidate));
        mUi->AudioCalibrationNextGradeValueLabel->setText(
            QStringLiteral(
                "%1 criteria are satisfied; %2 of %3 consecutive accepted "
                "observations confirmed (%4 remaining). Any loss of support "
                "resets the confirmation count.")
                .arg(candidate)
                .arg(mStatistics.gradeConfirmationCompletedObservations)
                .arg(mStatistics.gradeConfirmationRequiredObservations)
                .arg(mStatistics.gradeConfirmationRemainingObservations));
        return;
    }

    const AudioCalibrationGrade next = mStatistics.nextQualityGrade;
    if (next == AudioCalibrationGrade::Unavailable) {
        mUi->AudioCalibrationLimitingFactorValueLabel->setText(
            QStringLiteral("No higher grade available"));
        mUi->AudioCalibrationNextGradeValueLabel->setText(
            AudioCalibrationPresentation::highestOptionalGradeSummary());
        return;
    }

    mUi->AudioCalibrationLimitingFactorValueLabel->setText(
        QStringLiteral("%1 for %2")
            .arg(AudioCalibrationPresentation::limitingFactorName(
                     mStatistics.limitingFactor),
                 AudioCalibrationPresentation::gradeName(next)));
    QString nextText = QStringLiteral("%1 target: %2")
        .arg(AudioCalibrationPresentation::gradeName(next),
             AudioCalibrationPresentation::gradeRequirementSummary(next));
    if (mStatistics.haveNextGradeProjection) {
        const qint64 projected = qMax(
            mStatistics.elapsedSeconds,
            mStatistics.projectedNextGradeElapsedSeconds);
        const qint64 remaining = qMax<qint64>(
            0, projected - mStatistics.elapsedSeconds);
        nextText += QStringLiteral(
            "; projected near %1 elapsed (%2 remaining)")
            .arg(formatElapsed(projected), formatElapsed(remaining));
    } else {
        nextText += QStringLiteral("; ETA unavailable while %1 is limiting")
            .arg(AudioCalibrationPresentation::limitingFactorName(
                mStatistics.limitingFactor));
    }
    mUi->AudioCalibrationNextGradeValueLabel->setText(nextText);
}

void AudioCalibrationWidget::setPendingUncertaintyPresentation()
{
    mUi->AudioCalibrationUncertaintyValueLabel->setText(
        QStringLiteral("Collecting statistical and qualified-path evidence…"));
    mUi->AudioCalibrationUncertaintyValueLabel->setToolTip(QString());
    updateQualityLabel(AudioCalibrationGrade::Unavailable, -1);
    mUi->AudioCalibrationRateAllowanceValueLabel->setText(
        QStringLiteral("Waiting for a complete operational allowance"));
    mUi->AudioCalibrationLimitingFactorValueLabel->setText(
        QStringLiteral("Collecting required evidence"));
    mUi->AudioCalibrationNextGradeValueLabel->setText(
        QStringLiteral(
            "The next grade appears when statistical and "
            "qualified-path evidence are available."));
}

void AudioCalibrationWidget::updateStoredResultPresentation()
{
    const double ppm = AudioCalibrationUnits::sampleRateErrorPpm(
        mStoredRecord.measuredSampleRate,
        static_cast<double>(mStoredRecord.nominalSampleRate));
    mUi->AudioCalibrationElapsedValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationObservationsValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationObservationsValueLabel->setToolTip(QString());
    mUi->AudioCalibrationContinuityValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationRttValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationMeasuredRateValueLabel->setText(
        QStringLiteral("%1 Hz")
            .arg(mStoredRecord.measuredSampleRate, 0, 'f', 6));
    mUi->AudioCalibrationErrorValueLabel->setText(
        QStringLiteral("%1 ppm").arg(ppm, 0, 'f', 3));
    mUi->AudioCalibrationDailyErrorValueLabel->setText(
        QStringLiteral("%1 s/day")
            .arg(AudioCalibrationUnits::ppmToSecondsPerDay(ppm), 0, 'f', 4));
    mUi->AudioCalibrationStatistical95ValueLabel->setText(
        mStoredRecord.hasStatistical95Interval
            ? QStringLiteral("±%1 ppm (±%2 s/day; Student's t, df=%3)")
                  .arg(mStoredRecord.statistical95Ppm, 0, 'f', 3)
                  .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                           mStoredRecord.statistical95Ppm),
                       0, 'f', 4)
                  .arg(mStoredRecord.statisticalDegreesOfFreedom)
            : QStringLiteral("Not stored for this calibration"));

    mUi->AudioCalibrationNetworkAllowanceValueLabel->setText(
        mStoredRecord.legacyWithoutStabilityAnalysis
            ? QStringLiteral(
                  "±%1 ppm (legacy Internet-path model; endpoint qualification was not recorded)")
                  .arg(mStoredRecord.networkUncertaintyFloorPpm, 0, 'f', 3)
            : QStringLiteral(
                  "±%1 ppm (%2 qualified endpoint%3; %4 ms low-delay RTT)")
                  .arg(mStoredRecord.networkUncertaintyFloorPpm, 0, 'f', 3)
                  .arg(mStoredRecord.qualifiedNetworkEndpointCount)
                  .arg(mStoredRecord.qualifiedNetworkEndpointCount == 1
                           ? QString() : QStringLiteral("s"))
                  .arg(mStoredRecord
                           .representativeBestEndpointRoundTripMilliseconds,
                       0, 'f', 1));
    mUi->AudioCalibrationTemporalStabilityValueLabel->setText(
        mStoredRecord.hasTemporalStability
            ? QStringLiteral(
                  "Diagnostic only: ±%1 ppm (resolution ±%2; halves %3 / %4 ppm; %5 blocks)")
                  .arg(mStoredRecord.temporalStabilityPpm, 0, 'f', 3)
                  .arg(mStoredRecord.temporalStabilityResolutionPpm, 0, 'f', 3)
                  .arg(mStoredRecord.firstHalfErrorPpm, 0, 'f', 3)
                  .arg(mStoredRecord.secondHalfErrorPpm, 0, 'f', 3)
                  .arg(mStoredRecord.qualifiedTemporalBlockCount)
            : QStringLiteral("Not evaluated for this legacy calibration"));
    mUi->AudioCalibrationProviderAgreementValueLabel->setText(
        mStoredRecord.hasEndpointAgreement
            ? QStringLiteral(
                  "Diagnostic only: no resolved disagreement beyond ±%1 ppm "
                "(resolution ±%2; %3 of %4 providers qualified)")
                  .arg(mStoredRecord.endpointAgreementPpm, 0, 'f', 3)
                  .arg(mStoredRecord.endpointAgreementResolutionPpm, 0, 'f', 3)
                  .arg(mStoredRecord.qualifiedIndependentProviders)
                  .arg(mStoredRecord.observedIndependentProviders)
            : QStringLiteral("Not available; %1 provider%2 observed")
                  .arg(mStoredRecord.observedIndependentProviders)
                  .arg(mStoredRecord.observedIndependentProviders == 1
                           ? QString() : QStringLiteral("s")));

    mUi->AudioCalibrationUncertaintyValueLabel->setText(
        QStringLiteral("±%1 s/day (±%2 ppm)")
            .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                     mStoredRecord.uncertaintyPpm),
                 0, 'f', 4)
            .arg(mStoredRecord.uncertaintyPpm, 0, 'f', 3));
    mUi->AudioCalibrationUncertaintyValueLabel->setToolTip(
        QStringLiteral(
            "Stored authoritative allowance: the maximum of the statistical "
            "interval and Internet-path allowance. Optional diagnostics are "
            "shown above and retained in Calibration History."));

    updateQualityLabel(mStoredRecord.qualityGrade,
                       mStoredRecord.qualityScore);
    if (mStoredRecord.legacyWithoutStabilityAnalysis) {
        mUi->AudioCalibrationQualityValueLabel->setText(
            mUi->AudioCalibrationQualityValueLabel->text()
            + QStringLiteral(" — legacy evidence"));
    }
    mUi->AudioCalibrationRateAllowanceValueLabel->setText(
        QStringLiteral("±%1 s/day maximum effect")
            .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                     mStoredRecord.uncertaintyPpm),
                 0, 'f', 4));
    mUi->AudioCalibrationLimitingFactorValueLabel->setText(
        mStoredRecord.legacyWithoutStabilityAnalysis
            ? QStringLiteral(
                  "Legacy record; optional temporal and provider diagnostics were not stored")
            : QStringLiteral("Completed stored calibration"));

    if (mStoredRecord.legacyWithoutStabilityAnalysis) {
        mUi->AudioCalibrationNextGradeValueLabel->setText(QStringLiteral(
            "Start a new v11.2 calibration to collect current-format evidence and provider diagnostics"));
    } else {
        const AudioCalibrationGrade next =
            AudioCalibrationPolicy::nextGradeAfter(mStoredRecord.qualityGrade);
        mUi->AudioCalibrationNextGradeValueLabel->setText(
            next == AudioCalibrationGrade::Unavailable
                ? AudioCalibrationPresentation::highestOptionalGradeSummary()
                : QStringLiteral(
                      "%1 target: %2; start a new calibration to pursue it")
                      .arg(AudioCalibrationPresentation::gradeName(next),
                           AudioCalibrationPresentation::gradeRequirementSummary(
                               next)));
    }
}

void AudioCalibrationWidget::clearResultPresentation()
{
    mUi->AudioCalibrationElapsedValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationObservationsValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationObservationsValueLabel->setToolTip(QString());
    mUi->AudioCalibrationContinuityValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationRttValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationMeasuredRateValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationErrorValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationDailyErrorValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationStatistical95ValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationNetworkAllowanceValueLabel->setText(
        QStringLiteral("—"));
    mUi->AudioCalibrationTemporalStabilityValueLabel->setText(
        QStringLiteral("—"));
    mUi->AudioCalibrationProviderAgreementValueLabel->setText(
        QStringLiteral("—"));
    mUi->AudioCalibrationUncertaintyValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationUncertaintyValueLabel->setToolTip(QString());
    updateQualityLabel(AudioCalibrationGrade::Unavailable, -1);
    mUi->AudioCalibrationRateAllowanceValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationLimitingFactorValueLabel->setText(QStringLiteral("—"));
    mUi->AudioCalibrationNextGradeValueLabel->setText(QStringLiteral("—"));
}

void AudioCalibrationWidget::updateSavedCalibrationPresentation()
{
    if (!mStoredRecord.valid) {
        mUi->AudioCalibrationSavedValueLabel->setText(
            mHistoryCount > 0
                ? QStringLiteral(
                      "%1 retained calibration record%2; none is currently active.")
                      .arg(mHistoryCount)
                      .arg(mHistoryCount == 1
                               ? QString() : QStringLiteral("s"))
                : QStringLiteral(
                      "No stored calibration for this input device and sample rate."));
        return;
    }

    const QDateTime date = QDateTime::fromString(
        mStoredRecord.calibratedUtc, Qt::ISODate);
    const QString dateText = date.isValid()
        ? date.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"))
        : mStoredRecord.calibratedUtc;
    QString gradeText = AudioCalibrationPresentation::qualityLabel(
        mStoredRecord.qualityGrade, mStoredRecord.qualityScore);
    if (mStoredRecord.legacyWithoutStabilityAnalysis)
        gradeText += QStringLiteral(" (legacy evidence)");
    mUi->AudioCalibrationSavedValueLabel->setText(QStringLiteral(
        "%1 Hz using %2; calibrated %3 over %4. Grade: %5. Current state: %6. "
        "%7 history record%8 retained.")
        .arg(mStoredRecord.measuredSampleRate, 0, 'f', 6)
        .arg(mStoredRecord.method)
        .arg(dateText)
        .arg(formatElapsed(mStoredRecord.durationSeconds))
        .arg(gradeText)
        .arg(mStoredRecord.enabled
                 ? QStringLiteral("enabled")
                 : QStringLiteral("disabled"))
        .arg(mHistoryCount)
        .arg(mHistoryCount == 1 ? QString() : QStringLiteral("s")));
}
