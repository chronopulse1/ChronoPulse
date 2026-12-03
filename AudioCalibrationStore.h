#ifndef AUDIOCALIBRATIONSTORE_H
#define AUDIOCALIBRATIONSTORE_H

#include "AudioCalibrationRecord.h"
#include "AudioClockCalibrationTypes.h"

#include <QAudioDevice>
#include <QString>
#include <QStringList>
#include <QVector>

class WatchDatabase;

/**
 * Persistence boundary for append-only calibration history and preferences.
 *
 * Completed records are immutable JSON documents. A small per-device/rate
 * index stores record IDs, the active record, and whether calibration is
 * enabled. Version-1 single-record settings are migrated lazily and retained
 * until the version-2 index has been committed successfully.
 */
class AudioCalibrationStore
{
public:
    explicit AudioCalibrationStore(WatchDatabase *database = nullptr);

    void setDatabase(WatchDatabase *database);
    bool isAvailable() const;

    QString preference(const QString& key,
                       const QString& defaultValue,
                       QString *errorMessage = nullptr) const;
    bool setPreference(const QString& key,
                       const QString& value,
                       QString *errorMessage = nullptr);

    AudioCalibrationRecord load(const QAudioDevice& device,
                                int nominalSampleRate,
                                QString *errorMessage = nullptr);
    QVector<AudioCalibrationRecord> history(
        const QAudioDevice& device,
        int nominalSampleRate,
        QString *errorMessage = nullptr);

    bool save(const QAudioDevice& device,
              const QString& displayName,
              int nominalSampleRate,
              const AudioClockCalibrationStatistics& statistics,
              const QStringList& configuredServers,
              QString *savedCalibrationId = nullptr,
              QString *errorMessage = nullptr);
    bool setActive(const QAudioDevice& device,
                   int nominalSampleRate,
                   const QString& calibrationId,
                   QString *errorMessage = nullptr);
    bool removeRecord(const QAudioDevice& device,
                      int nominalSampleRate,
                      const QString& calibrationId,
                      QString *errorMessage = nullptr);
    bool remove(const QAudioDevice& device,
                int nominalSampleRate,
                QString *errorMessage = nullptr);
    bool setEnabled(const QAudioDevice& device,
                    int nominalSampleRate,
                    bool enabled,
                    QString *errorMessage = nullptr);

    static QString storageKey(const QAudioDevice& device,
                              int nominalSampleRate);

private:
    struct HistoryIndex
    {
        bool valid = false;
        bool enabled = true;
        QString activeId;
        QStringList recordIds;
    };

    bool ensureMigrated(const QAudioDevice& device,
                        int nominalSampleRate,
                        QString *errorMessage);
    HistoryIndex loadIndex(const QAudioDevice& device,
                           int nominalSampleRate,
                           QString *errorMessage) const;
    bool saveIndex(const QAudioDevice& device,
                   int nominalSampleRate,
                   const HistoryIndex& index,
                   QString *errorMessage);
    AudioCalibrationRecord loadRecord(const QAudioDevice& device,
                                      int nominalSampleRate,
                                      const QString& calibrationId,
                                      QString *errorMessage) const;
    bool saveRecord(const QAudioDevice& device,
                    int nominalSampleRate,
                    const AudioCalibrationRecord& record,
                    QString *errorMessage);

    static QString historyIndexKey(const QAudioDevice& device,
                                   int nominalSampleRate);
    static QString historyRecordKey(const QAudioDevice& device,
                                    int nominalSampleRate,
                                    const QString& calibrationId);
    static QString legacyMigrationId(const QString& encoded);
    static QString encodeRecord(const AudioCalibrationRecord& record);
    static AudioCalibrationRecord decodeRecord(const QString& encoded,
                                               int expectedNominalRate,
                                               QString *errorMessage);

    WatchDatabase *mDatabase = nullptr;
};

#endif // AUDIOCALIBRATIONSTORE_H
