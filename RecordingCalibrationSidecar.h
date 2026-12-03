#ifndef RECORDINGCALIBRATIONSIDECAR_H
#define RECORDINGCALIBRATIONSIDECAR_H

#include "AudioClockCalibrationTypes.h"

#include <QByteArray>
#include <QString>
#include <QtGlobal>

/**
 * Immutable-at-record-start timing metadata associated with one Live WAV.
 *
 * ChronoPulse writes this structure beside the recording as
 * "<complete recording filename>.cal" (for example MyWatch.wav.cal).  The
 * measured rate is a timebase only; playback never resamples the audio.
 */
struct RecordingCalibrationData
{
    bool calibrationApplied = false;
    bool legacyWithoutStabilityAnalysis = false;
    QString calibrationId;
    QString calibrationApplicationVersion;
    int nominalSampleRateHz = 0;
    double measuredSampleRateHz = 0.0;
    double clockErrorPpm = 0.0;
    bool hasStatistical95Interval = false;
    double statistical95Ppm = 0.0;
    int statisticalDegreesOfFreedom = 0;

    // v11.2 evidence. The authoritative uncertainty is the maximum of the
    // statistical interval and Internet-path allowance. Temporal and provider
    // slope values are retained as non-authoritative diagnostics.
    bool hasNetworkAllowance = false;
    double networkAllowancePpm = 0.0;
    bool hasTemporalStability = false;
    double temporalStabilityPpm = 0.0;
    double temporalStabilityResolutionPpm = 0.0;
    bool hasProviderAgreement = false;
    double providerAgreementPpm = 0.0;
    double providerAgreementResolutionPpm = 0.0;
    int qualifiedIndependentProviders = 0;
    int observedIndependentProviders = 0;
    int endpointReplacementCount = 0;

    double uncertaintyPpm = 0.0;
    AudioCalibrationGrade qualityGrade = AudioCalibrationGrade::Unavailable;
    int qualityScore = -1;
    QString calibrationMethod;
    QString calibrationDateUtc;
    qint64 calibrationDurationSeconds = 0;
    QString audioDeviceDescription;
    QByteArray audioDeviceId;
    QString recordingStartedUtc;
    qint64 recordingSizeBytes = 0;
    int channels = 1;
    QString sampleFormat = QStringLiteral("Float32");
    QString noCalibrationReason;
};

enum class RecordingCalibrationLoadStatus
{
    NotChecked,
    Missing,
    ValidCalibrated,
    ValidNominal,
    Invalid
};

struct RecordingCalibrationLoadResult
{
    RecordingCalibrationLoadStatus status =
        RecordingCalibrationLoadStatus::NotChecked;
    RecordingCalibrationData data;
    QString sidecarPath;
    QString error;
};

/**
 * Versioned JSON reader/writer for recording-specific sound-card calibration.
 *
 * Sidecar version policy:
 * - `FormatVersion` is the major compatibility version. It changes only when
 *   a reader must understand incompatible field removals, renames, type
 *   changes, required-field additions, or changed field semantics.
 * - `SchemaRevision` records additive evolution within the same major version.
 *   A revision may add optional fields only; readers ignore unknown fields and
 *   treat absent optional fields as unavailable.
 * - Version-1 files written before `schema_revision` existed are revision 1.
 * - A reader accepts all positive revisions of a supported major version,
 *   because later revisions are required by policy to remain additive. It
 *   rejects unsupported major versions rather than guessing their meaning.
 *
 * The class has no UI or global state. It validates the association between
 * the WAV and sidecar before returning a measured rate to the playback path.
 */
class RecordingCalibrationSidecar
{
public:
    static constexpr int FormatVersion = 1;
    static constexpr int SchemaRevision = 4;
    static constexpr int EarliestSchemaRevision = 1;

    static QString sidecarPathForRecording(const QString& recordingPath);

    static bool write(const QString& recordingPath,
                      const RecordingCalibrationData& data,
                      QString *error = nullptr);

    static RecordingCalibrationLoadResult load(
        const QString& recordingPath,
        int expectedNominalSampleRateHz);
};

#endif // RECORDINGCALIBRATIONSIDECAR_H
