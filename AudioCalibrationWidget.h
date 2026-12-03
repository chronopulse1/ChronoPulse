#ifndef AUDIOCALIBRATIONWIDGET_H
#define AUDIOCALIBRATIONWIDGET_H

#include "AudioCalibrationRecord.h"
#include "AudioClockCalibrationTypes.h"

#include <QStringList>
#include <QWidget>

#include <memory>

namespace Ui { class AudioCalibrationWidget; }
class QTimer;

/**
 * Self-contained Calibration tab presentation.
 *
 * The complete control hierarchy, layout, spacing, size policies, and theme
 * object names are authored in AudioCalibrationWidget.ui. This class exposes
 * intent-only signals and accepts immutable records/statistics from the
 * controller; it does not open audio, contact the network, access the database,
 * or apply sample-rate corrections.
 */
class AudioCalibrationWidget : public QWidget
{
    Q_OBJECT

public:
    explicit AudioCalibrationWidget(QWidget *parent = nullptr);
    ~AudioCalibrationWidget() override;

    QStringList providerServers() const;
    int queryIntervalSeconds() const;
    int maximumRoundTripMilliseconds() const;

    void setPreferences(const QStringList& providerServers,
                        int queryIntervalSeconds,
                        int maximumRoundTripMilliseconds);
    void setSelection(const QString& deviceDisplayName,
                      int nominalSampleRate);
    void setHostIdle(bool idle);
    void setRunning(bool running);
    void setStopping(bool stopping);
    void setStatistics(const AudioClockCalibrationStatistics& statistics);
    void setStoredCalibration(const AudioCalibrationRecord& record);
    void setHistoryCount(int recordCount);
    void setStatus(const QString& text, bool failed = false);
    bool statusIsFailure() const;
    void clearSessionResults();

signals:
    void startRequested();
    void finishRequested();
    void cancelRequested();
    void resetRequested();
    void historyRequested();
    void useCalibrationChanged(bool enabled);
    void preferencesChanged(const QStringList& providerServers,
                            int queryIntervalSeconds,
                            int maximumRoundTripMilliseconds);

private:
    static QString formatElapsed(qint64 totalSeconds);
    void updateUi();
    void updateSelectionPresentation();
    void updateControlPresentation();
    void updateResultPresentation();
    void updateSessionPresentation();
    void updateSessionEstimatePresentation();
    void updateSessionComponentPresentation();
    void updateSessionUncertaintyPresentation();
    void updateGradeProgressPresentation();
    void updateStoredResultPresentation();
    void clearResultPresentation();
    void updateSavedCalibrationPresentation();
    void setPendingUncertaintyPresentation();
    void updateQualityLabel(AudioCalibrationGrade grade, int score);
    void repolish(QWidget *widget);

    // The generated Ui object owns every Designer control. Access controls
    // directly through mUi so ownership and widget identity have one source
    // of truth instead of a parallel set of non-owning aliases.
    std::unique_ptr<Ui::AudioCalibrationWidget> mUi;
    QTimer *mPreferenceSaveTimer = nullptr;

    AudioClockCalibrationStatistics mStatistics;
    AudioCalibrationRecord mStoredRecord;
    QString mDeviceDisplayName;
    int mNominalSampleRate = 0;
    bool mHostIdle = false;
    bool mRunning = false;
    bool mStopping = false;
    int mHistoryCount = 0;
};

#endif // AUDIOCALIBRATIONWIDGET_H
