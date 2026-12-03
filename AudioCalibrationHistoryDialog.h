#ifndef AUDIOCALIBRATIONHISTORYDIALOG_H
#define AUDIOCALIBRATIONHISTORYDIALOG_H

#include "AudioCalibrationRecord.h"

#include <QDialog>
#include <QVector>

#include <memory>

namespace Ui { class AudioCalibrationHistoryDialog; }

/**
 * Calibration-history browser with explicit activation, deletion, and export.
 *
 * The dialog owns no persistence policy. It renders immutable records and
 * emits user intent; AudioCalibrationController performs every store change.
 */
class AudioCalibrationHistoryDialog : public QDialog
{
    Q_OBJECT

public:
    explicit AudioCalibrationHistoryDialog(QWidget *parent = nullptr);
    ~AudioCalibrationHistoryDialog() override;

    void setRecords(const QVector<AudioCalibrationRecord>& records,
                    int nominalSampleRate);
    void setModificationEnabled(bool enabled);

signals:
    void activateRequested(const QString& calibrationId);
    void deleteRequested(const QString& calibrationId);

private:
    QString selectedCalibrationId() const;
    const AudioCalibrationRecord *selectedRecord() const;
    const AudioCalibrationRecord *activeRecord() const;
    void rebuildTable();
    void updateActions();
    void showSelectedDetails();
    void exportSelectedRecord();
    static QString formatElapsed(qint64 seconds);

    std::unique_ptr<Ui::AudioCalibrationHistoryDialog> mUi;
    QVector<AudioCalibrationRecord> mRecords;
    int mNominalSampleRate = 0;
    bool mModificationEnabled = true;
};

#endif // AUDIOCALIBRATIONHISTORYDIALOG_H
