#include "PlaybackCalibrationWidget.h"
#include "AudioCalibrationPresentation.h"
#include "AudioCalibrationUnits.h"
#include "./ui_PlaybackCalibrationWidget.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLabel>
#include <QStyle>


PlaybackCalibrationWidget::PlaybackCalibrationWidget(QWidget *parent)
    : QWidget(parent),
      mUi(std::make_unique<Ui::PlaybackCalibrationWidget>())
{
    mUi->setupUi(this);
    setObjectName(QStringLiteral("PlaybackCalibrationPage"));

    // All geometry and spacing are defined in PlaybackCalibrationWidget.ui.
    mStatusLabel = mUi->PlaybackCalibrationStatusLabel;
    mFileValueLabel = mUi->PlaybackCalibrationFileValueLabel;
    mSidecarValueLabel = mUi->PlaybackCalibrationSidecarValueLabel;
    mAppliedValueLabel = mUi->PlaybackCalibrationAppliedValueLabel;
    mNominalRateValueLabel = mUi->PlaybackCalibrationNominalRateValueLabel;
    mEffectiveRateValueLabel = mUi->PlaybackCalibrationEffectiveRateValueLabel;
    mErrorValueLabel = mUi->PlaybackCalibrationErrorValueLabel;
    mDailyErrorValueLabel = mUi->PlaybackCalibrationDailyErrorValueLabel;
    mStatistical95ValueLabel = mUi->PlaybackCalibrationStatistical95ValueLabel;
    mNetworkAllowanceValueLabel =
        mUi->PlaybackCalibrationNetworkAllowanceValueLabel;
    mTemporalStabilityValueLabel =
        mUi->PlaybackCalibrationTemporalStabilityValueLabel;
    mProviderAgreementValueLabel =
        mUi->PlaybackCalibrationProviderAgreementValueLabel;
    mUncertaintyValueLabel = mUi->PlaybackCalibrationUncertaintyValueLabel;
    mQualityValueLabel = mUi->PlaybackCalibrationQualityValueLabel;
    mMethodValueLabel = mUi->PlaybackCalibrationMethodValueLabel;
    mDateValueLabel = mUi->PlaybackCalibrationDateValueLabel;
    mDurationValueLabel = mUi->PlaybackCalibrationDurationValueLabel;
    mDeviceValueLabel = mUi->PlaybackCalibrationDeviceValueLabel;
}

PlaybackCalibrationWidget::~PlaybackCalibrationWidget() = default;

void PlaybackCalibrationWidget::setLabel(
    QLabel *label, const QString& text, const QString& toolTip)
{
    if (!label)
        return;
    label->setText(text);
    label->setToolTip(toolTip);
}

void PlaybackCalibrationWidget::setResult(
    const QString& recordingPath,
    const RecordingCalibrationLoadResult& result,
    int fallbackNominalSampleRateHz)
{
    const QString recordingFile = recordingPath.isEmpty()
        ? QStringLiteral("—")
        : QFileInfo(recordingPath).fileName();
    const QString sidecarFile = result.sidecarPath.isEmpty()
        ? QStringLiteral("—")
        : QFileInfo(result.sidecarPath).fileName();
    setLabel(mFileValueLabel, recordingFile, recordingPath);
    setLabel(mSidecarValueLabel, sidecarFile, result.sidecarPath);

    QLabel *valueLabels[] = {
        mAppliedValueLabel,
        mNominalRateValueLabel,
        mEffectiveRateValueLabel,
        mErrorValueLabel,
        mDailyErrorValueLabel,
        mStatistical95ValueLabel,
        mNetworkAllowanceValueLabel,
        mTemporalStabilityValueLabel,
        mProviderAgreementValueLabel,
        mUncertaintyValueLabel,
        mQualityValueLabel,
        mMethodValueLabel,
        mDateValueLabel,
        mDurationValueLabel,
        mDeviceValueLabel
    };
    for (QLabel *label : valueLabels)
        setLabel(label, QStringLiteral("—"));
    if (mQualityValueLabel) {
        mQualityValueLabel->setProperty(
            "qualityBand", QStringLiteral("unavailable"));
        mQualityValueLabel->style()->unpolish(mQualityValueLabel);
        mQualityValueLabel->style()->polish(mQualityValueLabel);
    }

    if (result.status == RecordingCalibrationLoadStatus::NotChecked)
    {
        mStatusLabel->setText(
            QStringLiteral("No playback file has been selected."));
        return;
    }

    const int nominalRate = result.data.nominalSampleRateHz > 0
        ? result.data.nominalSampleRateHz
        : fallbackNominalSampleRateHz;
    const QString nominalRateText = QStringLiteral("%1 Hz")
        .arg(nominalRate);
    const QString nominalEffectiveText = QStringLiteral("%1.000000 Hz")
        .arg(nominalRate);

    if (result.status == RecordingCalibrationLoadStatus::Missing)
    {
        mStatusLabel->setText(result.error);
        setLabel(mAppliedValueLabel,
                 QStringLiteral("Nominal WAV rate; no sidecar found"));
        setLabel(mNominalRateValueLabel, nominalRateText);
        setLabel(mEffectiveRateValueLabel, nominalEffectiveText);
        return;
    }
    if (result.status == RecordingCalibrationLoadStatus::Invalid)
    {
        mStatusLabel->setText(
            result.error
            + QStringLiteral(" Playback is using the WAV nominal sample rate."));
        setLabel(mAppliedValueLabel,
                 QStringLiteral("Nominal WAV rate; sidecar rejected"));
        setLabel(mNominalRateValueLabel, nominalRateText);
        setLabel(mEffectiveRateValueLabel, nominalEffectiveText);
        return;
    }

    const RecordingCalibrationData& data = result.data;
    setLabel(mNominalRateValueLabel,
             QStringLiteral("%1 Hz").arg(data.nominalSampleRateHz));
    setLabel(mEffectiveRateValueLabel,
             QStringLiteral("%1 Hz").arg(data.measuredSampleRateHz, 0, 'f', 6));
    setLabel(mErrorValueLabel,
             QStringLiteral("%1 ppm").arg(data.clockErrorPpm, 0, 'f', 3));
    setLabel(
        mDailyErrorValueLabel,
        QStringLiteral("%1 s/day")
            .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                     data.clockErrorPpm),
                 0, 'f', 4));
    setLabel(mStatistical95ValueLabel,
             data.calibrationApplied && data.hasStatistical95Interval
                 ? QStringLiteral("±%1 ppm (±%2 s/day; Student's t, df=%3)")
                       .arg(data.statistical95Ppm, 0, 'f', 3)
                       .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                                data.statistical95Ppm),
                            0, 'f', 4)
                       .arg(data.statisticalDegreesOfFreedom)
                 : (data.calibrationApplied
                        ? QStringLiteral("Not stored for this calibration")
                        : QStringLiteral("Not applicable")));
    setLabel(mNetworkAllowanceValueLabel,
             data.calibrationApplied && data.hasNetworkAllowance
                 ? QStringLiteral("±%1 ppm")
                       .arg(data.networkAllowancePpm, 0, 'f', 3)
                 : (data.calibrationApplied
                        ? QStringLiteral("Not stored in this legacy sidecar")
                        : QStringLiteral("Not applicable")));
    setLabel(mTemporalStabilityValueLabel,
             data.calibrationApplied && data.hasTemporalStability
                 ? QStringLiteral("Diagnostic only: ±%1 ppm (segment resolution ±%2 ppm)")
                       .arg(data.temporalStabilityPpm, 0, 'f', 3)
                       .arg(data.temporalStabilityResolutionPpm, 0, 'f', 3)
                 : (data.calibrationApplied
                        ? QStringLiteral("Not evaluated for this legacy calibration")
                        : QStringLiteral("Not applicable")));
    const QString providerDiagnostic =
        data.providerAgreementPpm <= 0.0
        ? QStringLiteral(
              "Diagnostic only: no provider-slope disagreement resolved at "
              "±%1 ppm resolution (%2 of %3 providers qualified)")
              .arg(data.providerAgreementResolutionPpm, 0, 'f', 3)
              .arg(data.qualifiedIndependentProviders)
              .arg(data.observedIndependentProviders)
        : QStringLiteral(
              "Diagnostic only: resolved provider-slope spread ±%1 ppm "
              "(resolution ±%2 ppm; %3 of %4 providers qualified)")
              .arg(data.providerAgreementPpm, 0, 'f', 3)
              .arg(data.providerAgreementResolutionPpm, 0, 'f', 3)
              .arg(data.qualifiedIndependentProviders)
              .arg(data.observedIndependentProviders);
    setLabel(mProviderAgreementValueLabel,
             data.calibrationApplied && data.hasProviderAgreement
                 ? providerDiagnostic
                 : (data.calibrationApplied
                        ? (data.legacyWithoutStabilityAnalysis
                               ? QStringLiteral(
                                     "Not stored in this legacy sidecar")
                               : QStringLiteral(
                                     "Not available; %1 provider%2 observed")
                                     .arg(data.observedIndependentProviders)
                                     .arg(data.observedIndependentProviders == 1
                                              ? QString()
                                              : QStringLiteral("s")))
                        : QStringLiteral("Not applicable")));
    setLabel(mUncertaintyValueLabel,
             data.calibrationApplied
                 ? QStringLiteral("±%1 s/day (±%2 ppm)")
                       .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                                data.uncertaintyPpm),
                            0, 'f', 4)
                       .arg(data.uncertaintyPpm, 0, 'f', 3)
                 : QStringLiteral("Not applicable"));
    const AudioCalibrationGrade qualityGrade = data.qualityGrade;
    setLabel(mQualityValueLabel,
             data.calibrationApplied
                 ? AudioCalibrationPresentation::qualityLabel(
                       qualityGrade, data.qualityScore)
                 : QStringLiteral("Not available"));
    mQualityValueLabel->setProperty(
        "qualityBand",
        AudioCalibrationPresentation::gradeProperty(qualityGrade));
    mQualityValueLabel->style()->unpolish(mQualityValueLabel);
    mQualityValueLabel->style()->polish(mQualityValueLabel);
    mQualityValueLabel->update();
    QString methodToolTip;
    if (data.calibrationApplied) {
        const QString calibrationId = data.calibrationId.trimmed().isEmpty()
            ? QStringLiteral("not stored") : data.calibrationId;
        const QString applicationVersion =
            data.calibrationApplicationVersion.trimmed().isEmpty()
                ? QStringLiteral("legacy producer")
                : QStringLiteral("ChronoPulse %1")
                      .arg(data.calibrationApplicationVersion);
        methodToolTip = QStringLiteral(
            "Calibration ID: %1\nCreated by: %2")
            .arg(calibrationId, applicationVersion);
    }
    setLabel(mMethodValueLabel,
             data.calibrationApplied
                 ? (data.calibrationMethod.isEmpty()
                        ? QStringLiteral("Recorded calibration")
                        : data.calibrationMethod)
                 : QStringLiteral("No calibration used for this recording"),
             methodToolTip);

    const QDateTime calibrationDate = QDateTime::fromString(
        data.calibrationDateUtc, Qt::ISODate);
    setLabel(mDateValueLabel,
             data.calibrationApplied
                 ? (calibrationDate.isValid()
                        ? calibrationDate.toLocalTime().toString(
                              QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                        : data.calibrationDateUtc)
                 : QStringLiteral("Not applicable"));

    const qint64 totalSeconds = qMax<qint64>(
        0, data.calibrationDurationSeconds);
    const QString duration = QStringLiteral("%1:%2:%3")
        .arg(totalSeconds / 3600, 2, 10, QLatin1Char('0'))
        .arg((totalSeconds % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'));
    setLabel(mDurationValueLabel,
             data.calibrationApplied ? duration
                                     : QStringLiteral("Not applicable"));
    setLabel(mDeviceValueLabel,
             data.audioDeviceDescription.isEmpty()
                 ? QStringLiteral("Not recorded")
                 : data.audioDeviceDescription);

    if (result.status == RecordingCalibrationLoadStatus::ValidCalibrated)
    {
        mStatusLabel->setText(data.legacyWithoutStabilityAnalysis
            ? QStringLiteral(
                  "Valid legacy recording calibration loaded and applied. "
                  "Optional temporal and provider diagnostics were not stored "
                  "by that ChronoPulse version.")
            : QStringLiteral(
                  "Valid recording calibration loaded and automatically applied to playback timing."));
        setLabel(mAppliedValueLabel,
                 QStringLiteral("Recording calibration applied"));
    }
    else
    {
        mStatusLabel->setText(QStringLiteral(
            "Valid sidecar loaded. This Live recording was made without an active calibration, so playback uses the nominal WAV rate."));
        setLabel(mAppliedValueLabel,
                 QStringLiteral("Recording was captured at nominal rate"));
    }
}
