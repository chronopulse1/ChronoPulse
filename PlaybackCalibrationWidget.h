#ifndef PLAYBACKCALIBRATIONWIDGET_H
#define PLAYBACKCALIBRATIONWIDGET_H

#include <QWidget>

#include <memory>

#include "RecordingCalibrationSidecar.h"

class QLabel;

namespace Ui { class PlaybackCalibrationWidget; }

/**
 * Read-only presentation of the recording-specific calibration selected for
 * Playback. The complete presentation is authored in
 * PlaybackCalibrationWidget.ui. The widget never decides whether a calibration
 * is valid or applied; it renders the already-validated load result supplied
 * by MainWindow.
 */
class PlaybackCalibrationWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit PlaybackCalibrationWidget(QWidget *parent = nullptr);
    ~PlaybackCalibrationWidget() override;

    void setResult(const QString& recordingPath,
                   const RecordingCalibrationLoadResult& result,
                   int fallbackNominalSampleRateHz);

private:
    void setLabel(QLabel *label,
                  const QString& text,
                  const QString& toolTip = QString());

    std::unique_ptr<Ui::PlaybackCalibrationWidget> mUi;

    QLabel *mStatusLabel = nullptr;
    QLabel *mFileValueLabel = nullptr;
    QLabel *mSidecarValueLabel = nullptr;
    QLabel *mAppliedValueLabel = nullptr;
    QLabel *mNominalRateValueLabel = nullptr;
    QLabel *mEffectiveRateValueLabel = nullptr;
    QLabel *mErrorValueLabel = nullptr;
    QLabel *mDailyErrorValueLabel = nullptr;
    QLabel *mStatistical95ValueLabel = nullptr;
    QLabel *mNetworkAllowanceValueLabel = nullptr;
    QLabel *mTemporalStabilityValueLabel = nullptr;
    QLabel *mProviderAgreementValueLabel = nullptr;
    QLabel *mUncertaintyValueLabel = nullptr;
    QLabel *mQualityValueLabel = nullptr;
    QLabel *mMethodValueLabel = nullptr;
    QLabel *mDateValueLabel = nullptr;
    QLabel *mDurationValueLabel = nullptr;
    QLabel *mDeviceValueLabel = nullptr;
};

#endif // PLAYBACKCALIBRATIONWIDGET_H
