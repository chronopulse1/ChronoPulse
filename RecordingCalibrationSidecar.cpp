#include "RecordingCalibrationSidecar.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationSerialization.h"
#include "AudioCalibrationUnits.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>

#include <cmath>

namespace
{
constexpr auto kFormatName = "ChronoPulseRecordingCalibration";
constexpr double kMaximumRateDeviationFraction = 0.005; // ±5000 ppm guardrail.

bool finiteAndNonNegative(double value)
{
    return std::isfinite(value) && value >= 0.0;
}

bool componentWithinOverall(double componentPpm, double overallPpm)
{
    return finiteAndNonNegative(componentPpm)
        && finiteAndNonNegative(overallPpm)
        && componentPpm <= overallPpm + 1.0e-12;
}

QString validateAppliedCalibration(const RecordingCalibrationData& data)
{
    if (!finiteAndNonNegative(data.uncertaintyPpm)
        || !AudioCalibrationPolicy::gradeAtLeast(
            data.qualityGrade, AudioCalibrationGrade::Operational))
    {
        return QStringLiteral(
            "the applied calibration has no usable grade or overall allowance");
    }

    // Revisions 1-3 predate v11.2 temporal-stability and independent-provider
    // evidence. Preserve their historical score-derived grade rather than
    // retroactively applying today's stricter thresholds. Optional components
    // are still checked when an older producer supplied them.
    if (data.legacyWithoutStabilityAnalysis) {
        if (data.hasStatistical95Interval
            && (!componentWithinOverall(data.statistical95Ppm,
                                        data.uncertaintyPpm)
                || data.statisticalDegreesOfFreedom <= 0))
        {
            return QStringLiteral(
                "the legacy statistical interval is inconsistent with the overall allowance");
        }
        if (data.hasNetworkAllowance
            && !componentWithinOverall(data.networkAllowancePpm,
                                       data.uncertaintyPpm))
        {
            return QStringLiteral(
                "the legacy Internet path allowance is inconsistent with the overall allowance");
        }
        if (data.calibrationDurationSeconds < 0
            || data.qualifiedIndependentProviders < 0
            || data.observedIndependentProviders < 0
            || data.qualifiedIndependentProviders
                > data.observedIndependentProviders
            || data.endpointReplacementCount < 0)
        {
            return QStringLiteral(
                "the legacy provider diagnostic counts are invalid");
        }
        return QString();
    }

    const AudioCalibrationPolicy::Requirements requirements =
        AudioCalibrationPolicy::requirementsForGrade(data.qualityGrade);
    if (!AudioCalibrationPolicy::uncertaintyMeets(
            data.uncertaintyPpm, requirements))
    {
        return QStringLiteral(
            "the overall allowance is inconsistent with the recorded grade");
    }

    if ((!data.legacyWithoutStabilityAnalysis
         && !data.hasStatistical95Interval)
        || (data.hasStatistical95Interval
            && (!componentWithinOverall(data.statistical95Ppm,
                                        data.uncertaintyPpm)
                || data.statisticalDegreesOfFreedom <= 0)))
    {
        return QStringLiteral(
            "the statistical interval is inconsistent with the overall allowance");
    }

    if ((!data.legacyWithoutStabilityAnalysis && !data.hasNetworkAllowance)
        || (data.hasNetworkAllowance
            && !componentWithinOverall(data.networkAllowancePpm,
                                       data.uncertaintyPpm)))
    {
        return QStringLiteral(
            "the Internet path allowance is inconsistent with the overall allowance");
    }

    if (data.calibrationDurationSeconds < 0
        || data.qualifiedIndependentProviders < 0
        || data.observedIndependentProviders < 0
        || data.qualifiedIndependentProviders
            > data.observedIndependentProviders
        || data.endpointReplacementCount < 0)
    {
        return QStringLiteral(
            "the provider diagnostic counts are invalid");
    }

    if (data.calibrationId.trimmed().isEmpty()
        || data.calibrationApplicationVersion.trimmed().isEmpty()
        || data.calibrationMethod.trimmed().isEmpty()
        || data.calibrationDateUtc.trimmed().isEmpty())
    {
        return QStringLiteral(
            "the calibration traceability metadata is incomplete");
    }

    if (static_cast<double>(data.calibrationDurationSeconds)
            + AudioCalibrationPolicy::kMinimumSpanToleranceSeconds
        < requirements.minimumObservationSpanSeconds)
    {
        return QStringLiteral(
            "the calibration duration is inconsistent with the recorded grade");
    }

    if (data.hasTemporalStability) {
        if (!finiteAndNonNegative(data.temporalStabilityPpm)
            || !finiteAndNonNegative(data.temporalStabilityResolutionPpm)
            || data.temporalStabilityResolutionPpm
                > data.temporalStabilityPpm + 1.0e-12)
        {
            return QStringLiteral(
                "the temporal diagnostic is invalid");
        }
    }

    if (data.hasProviderAgreement) {
        if (!finiteAndNonNegative(data.providerAgreementPpm)
            || !finiteAndNonNegative(
                data.providerAgreementResolutionPpm)
            || data.qualifiedIndependentProviders < 2)
        {
            return QStringLiteral(
                "the independent-provider diagnostic is invalid");
        }
    }

    if (data.qualityGrade == AudioCalibrationGrade::Reference
        && data.qualifiedIndependentProviders
            < AudioCalibrationPolicy::kReferenceMinimumIndependentProviders)
    {
        return QStringLiteral(
            "Reference grade lacks two qualified independent providers");
    }

    return QString();
}

QString invalidMessage(const QString& detail)
{
    return QStringLiteral("Invalid calibration sidecar: %1").arg(detail);
}
}

QString RecordingCalibrationSidecar::sidecarPathForRecording(
    const QString& recordingPath)
{
    return recordingPath + QStringLiteral(".cal");
}

bool RecordingCalibrationSidecar::write(
    const QString& recordingPath,
    const RecordingCalibrationData& data,
    QString *error)
{
    if (error)
        error->clear();

    const QFileInfo recordingInfo(recordingPath);
    if (recordingPath.trimmed().isEmpty()
        || data.nominalSampleRateHz <= 0
        || data.channels <= 0)
    {
        if (error)
            *error = QStringLiteral("Recording calibration metadata is incomplete.");
        return false;
    }

    const double measuredRate = data.calibrationApplied
        ? data.measuredSampleRateHz
        : static_cast<double>(data.nominalSampleRateHz);
    const double nominalRate = static_cast<double>(data.nominalSampleRateHz);
    if (!std::isfinite(measuredRate) || measuredRate <= 0.0
        || (data.calibrationApplied
            && (measuredRate
                    <= nominalRate * (1.0 - kMaximumRateDeviationFraction)
                || measuredRate
                    >= nominalRate * (1.0 + kMaximumRateDeviationFraction))))
    {
        if (error)
            *error = QStringLiteral("The effective sample rate is invalid.");
        return false;
    }
    if (data.calibrationApplied) {
        const QString validationError = validateAppliedCalibration(data);
        if (!validationError.isEmpty()) {
            if (error)
                *error = QStringLiteral("Invalid applied calibration: %1.")
                    .arg(validationError);
            return false;
        }
    }

    // The explicit grade is authoritative. Normalize the compatibility score
    // before serialization so older score-only readers show the same maturity
    // band even if a caller supplied a stale diagnostic score.
    const AudioCalibrationGrade qualityGrade = data.calibrationApplied
        ? data.qualityGrade : AudioCalibrationGrade::Unavailable;
    const int qualityScore = data.calibrationApplied
        ? AudioCalibrationSerialization::normalizeCompatibilityScore(
              qualityGrade, data.qualityScore)
        : -1;
    const double clockErrorPpm = data.calibrationApplied
        ? AudioCalibrationUnits::sampleRateErrorPpm(
              measuredRate, static_cast<double>(data.nominalSampleRateHz))
        : 0.0;

    QJsonObject object;
    object.insert(QStringLiteral("format"), QLatin1String(kFormatName));
    object.insert(QStringLiteral("version"), FormatVersion);
    object.insert(QStringLiteral("schema_revision"), SchemaRevision);
    object.insert(QStringLiteral("recording_file"), recordingInfo.fileName());
    object.insert(QStringLiteral("recording_size_bytes"),
                  static_cast<double>(qMax<qint64>(0, data.recordingSizeBytes)));
    object.insert(QStringLiteral("recording_started_utc"),
                  data.recordingStartedUtc);
    object.insert(QStringLiteral("nominal_sample_rate_hz"),
                  data.nominalSampleRateHz);
    object.insert(QStringLiteral("measured_sample_rate_hz"), measuredRate);
    object.insert(QStringLiteral("clock_error_ppm"), clockErrorPpm);
    object.insert(QStringLiteral("equivalent_clock_bias_seconds_per_day"),
                  data.calibrationApplied
                      ? AudioCalibrationUnits::ppmToSecondsPerDay(
                            clockErrorPpm)
                      : 0.0);
    object.insert(QStringLiteral("statistical_95_interval_ppm"),
                  data.calibrationApplied && data.hasStatistical95Interval
                      ? QJsonValue(data.statistical95Ppm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("statistical_95_degrees_of_freedom"),
                  data.calibrationApplied && data.hasStatistical95Interval
                      ? data.statisticalDegreesOfFreedom : 0);
    object.insert(QStringLiteral("estimated_uncertainty_ppm"),
                  data.calibrationApplied ? data.uncertaintyPpm : 0.0);
    object.insert(QStringLiteral("network_allowance_ppm"),
                  data.calibrationApplied && data.hasNetworkAllowance
                      ? QJsonValue(data.networkAllowancePpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("temporal_stability_ppm"),
                  data.calibrationApplied && data.hasTemporalStability
                      ? QJsonValue(data.temporalStabilityPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("temporal_stability_resolution_ppm"),
                  data.calibrationApplied && data.hasTemporalStability
                      ? QJsonValue(data.temporalStabilityResolutionPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("provider_agreement_ppm"),
                  data.calibrationApplied && data.hasProviderAgreement
                      ? QJsonValue(data.providerAgreementPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("provider_agreement_resolution_ppm"),
                  data.calibrationApplied && data.hasProviderAgreement
                      ? QJsonValue(data.providerAgreementResolutionPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("qualified_independent_providers"),
                  data.calibrationApplied
                      ? data.qualifiedIndependentProviders : 0);
    object.insert(QStringLiteral("observed_independent_providers"),
                  data.calibrationApplied
                      ? data.observedIndependentProviders : 0);
    object.insert(QStringLiteral("endpoint_replacement_count"),
                  data.calibrationApplied
                      ? data.endpointReplacementCount : 0);
    object.insert(QStringLiteral("legacy_without_stability_analysis"),
                  data.calibrationApplied
                      && data.legacyWithoutStabilityAnalysis);
    object.insert(QStringLiteral("calibration_id"),
                  data.calibrationApplied ? data.calibrationId : QString());
    object.insert(QStringLiteral("calibration_application_version"),
                  data.calibrationApplied
                      ? data.calibrationApplicationVersion : QString());
    object.insert(QStringLiteral("calibration_quality_grade"),
                  data.calibrationApplied
                      ? AudioCalibrationSerialization::gradeToken(
                            qualityGrade)
                      : AudioCalibrationSerialization::gradeToken(
                            AudioCalibrationGrade::Unavailable));
    object.insert(QStringLiteral("calibration_quality_score"),
                  qualityScore);
    object.insert(QStringLiteral("calibration_applied"),
                  data.calibrationApplied);
    object.insert(QStringLiteral("calibration_method"),
                  data.calibrationMethod);
    object.insert(QStringLiteral("calibration_date_utc"),
                  data.calibrationDateUtc);
    object.insert(QStringLiteral("calibration_duration_seconds"),
                  static_cast<double>(qMax<qint64>(
                      0, data.calibrationDurationSeconds)));
    object.insert(QStringLiteral("audio_device_description"),
                  data.audioDeviceDescription);
    object.insert(QStringLiteral("audio_device_id_base64"),
                  QString::fromLatin1(data.audioDeviceId.toBase64()));
    object.insert(QStringLiteral("channels"), data.channels);
    object.insert(QStringLiteral("sample_format"), data.sampleFormat);
    object.insert(QStringLiteral("no_calibration_reason"),
                  data.noCalibrationReason);

    QSaveFile sidecar(sidecarPathForRecording(recordingPath));
    if (!sidecar.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        if (error)
            *error = sidecar.errorString();
        return false;
    }

    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Indented);
    if (sidecar.write(json) != json.size())
    {
        if (error)
            *error = sidecar.errorString().isEmpty()
                ? QStringLiteral("The complete calibration sidecar could not be written.")
                : sidecar.errorString();
        sidecar.cancelWriting();
        return false;
    }

    if (!sidecar.commit())
    {
        if (error)
            *error = sidecar.errorString();
        return false;
    }

    return true;
}

RecordingCalibrationLoadResult RecordingCalibrationSidecar::load(
    const QString& recordingPath,
    int expectedNominalSampleRateHz)
{
    RecordingCalibrationLoadResult result;
    result.sidecarPath = sidecarPathForRecording(recordingPath);
    // Preserve the WAV-header rate even when the sidecar is missing or rejected
    // so the playback-only UI can accurately report the last selected file
    // after the user changes modes or Live sample-rate settings.
    result.data.nominalSampleRateHz = expectedNominalSampleRateHz;
    result.data.measuredSampleRateHz =
        static_cast<double>(expectedNominalSampleRateHz);

    QFile sidecar(result.sidecarPath);
    if (!sidecar.exists())
    {
        result.status = RecordingCalibrationLoadStatus::Missing;
        result.error = QStringLiteral(
            "No matching .cal file was found. Playback will use the WAV nominal sample rate.");
        return result;
    }

    if (!sidecar.open(QIODevice::ReadOnly))
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(sidecar.errorString());
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(
        sidecar.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(parseError.errorString());
        return result;
    }

    const QJsonObject object = document.object();
    const int formatVersion = object.value(
        QStringLiteral("version")).toInt(-1);
    // Files written before schema_revision was introduced are revision 1.
    // Revisions within a supported major version are additive by policy, so
    // unknown fields are ignored and missing optional fields remain unavailable.
    const int schemaRevision = object.contains(QStringLiteral("schema_revision"))
        ? object.value(QStringLiteral("schema_revision")).toInt(-1)
        : EarliestSchemaRevision;
    if (object.value(QStringLiteral("format")).toString()
            != QLatin1String(kFormatName)
        || formatVersion != FormatVersion
        || schemaRevision < EarliestSchemaRevision)
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "unsupported format version or invalid schema revision"));
        return result;
    }

    const QFileInfo recordingInfo(recordingPath);
    if (object.value(QStringLiteral("recording_file")).toString()
        != recordingInfo.fileName())
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "the sidecar names a different recording"));
        return result;
    }

    RecordingCalibrationData data;
    data.recordingSizeBytes = static_cast<qint64>(
        object.value(QStringLiteral("recording_size_bytes")).toDouble(0.0));
    data.recordingStartedUtc = object.value(
        QStringLiteral("recording_started_utc")).toString();
    data.nominalSampleRateHz = object.value(
        QStringLiteral("nominal_sample_rate_hz")).toInt();
    data.measuredSampleRateHz = object.value(
        QStringLiteral("measured_sample_rate_hz")).toDouble();
    data.clockErrorPpm = object.value(
        QStringLiteral("clock_error_ppm")).toDouble();
    const QJsonValue statistical95Value = object.value(
        QStringLiteral("statistical_95_interval_ppm"));
    data.statistical95Ppm = statistical95Value.toDouble();
    data.statisticalDegreesOfFreedom = object.value(
        QStringLiteral("statistical_95_degrees_of_freedom")).toInt();
    data.hasStatistical95Interval = statistical95Value.isDouble()
        && finiteAndNonNegative(data.statistical95Ppm)
        && data.statisticalDegreesOfFreedom > 0;
    data.uncertaintyPpm = object.value(
        QStringLiteral("estimated_uncertainty_ppm")).toDouble();
    const QJsonValue networkValue = object.value(
        QStringLiteral("network_allowance_ppm"));
    data.networkAllowancePpm = networkValue.toDouble();
    data.hasNetworkAllowance = networkValue.isDouble();
    const QJsonValue temporalValue = object.value(
        QStringLiteral("temporal_stability_ppm"));
    const QJsonValue temporalResolutionValue = object.value(
        QStringLiteral("temporal_stability_resolution_ppm"));
    data.temporalStabilityPpm = temporalValue.toDouble();
    data.temporalStabilityResolutionPpm =
        temporalResolutionValue.toDouble();
    data.hasTemporalStability = temporalValue.isDouble()
        && temporalResolutionValue.isDouble();
    const QJsonValue providerValue = object.value(
        QStringLiteral("provider_agreement_ppm"));
    const QJsonValue providerResolutionValue = object.value(
        QStringLiteral("provider_agreement_resolution_ppm"));
    data.providerAgreementPpm = providerValue.toDouble();
    data.providerAgreementResolutionPpm =
        providerResolutionValue.toDouble();
    data.hasProviderAgreement = providerValue.isDouble()
        && providerResolutionValue.isDouble();
    data.qualifiedIndependentProviders = object.value(
        QStringLiteral("qualified_independent_providers")).toInt();
    data.observedIndependentProviders = object.value(
        QStringLiteral("observed_independent_providers")).toInt();
    data.endpointReplacementCount = object.value(
        QStringLiteral("endpoint_replacement_count")).toInt();
    data.legacyWithoutStabilityAnalysis = object.value(
        QStringLiteral("legacy_without_stability_analysis"))
            .toBool(schemaRevision < 4);
    data.calibrationId = object.value(
        QStringLiteral("calibration_id")).toString();
    data.calibrationApplicationVersion = object.value(
        QStringLiteral("calibration_application_version")).toString();
    data.qualityScore = object.value(
        QStringLiteral("calibration_quality_score")).toInt(-1);
    const QJsonValue qualityGradeValue = object.value(
        QStringLiteral("calibration_quality_grade"));
    const bool hasExplicitQualityGrade = qualityGradeValue.isString();
    if (hasExplicitQualityGrade
        && !AudioCalibrationSerialization::tryParseGradeToken(
            qualityGradeValue.toString(), &data.qualityGrade))
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "the calibration quality grade is invalid"));
        return result;
    }
    if (!hasExplicitQualityGrade) {
        data.qualityGrade =
            AudioCalibrationSerialization::gradeForCompatibilityScore(
                data.qualityScore);
    }
    data.calibrationApplied = object.value(
        QStringLiteral("calibration_applied")).toBool(false);
    data.calibrationMethod = object.value(
        QStringLiteral("calibration_method")).toString();
    data.calibrationDateUtc = object.value(
        QStringLiteral("calibration_date_utc")).toString();
    data.calibrationDurationSeconds = static_cast<qint64>(
        object.value(QStringLiteral("calibration_duration_seconds"))
            .toDouble(0.0));
    data.audioDeviceDescription = object.value(
        QStringLiteral("audio_device_description")).toString();
    data.audioDeviceId = QByteArray::fromBase64(
        object.value(QStringLiteral("audio_device_id_base64"))
            .toString().toLatin1());
    data.channels = object.value(QStringLiteral("channels")).toInt();
    data.sampleFormat = object.value(
        QStringLiteral("sample_format")).toString();
    data.noCalibrationReason = object.value(
        QStringLiteral("no_calibration_reason")).toString();

    if (expectedNominalSampleRateHz <= 0
        || data.nominalSampleRateHz != expectedNominalSampleRateHz)
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "the nominal sample rate does not match the WAV header"));
        return result;
    }
    if (data.channels != 1
        || data.sampleFormat.compare(QStringLiteral("Float32"),
                                     Qt::CaseInsensitive) != 0)
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "the channel count or sample format does not match the recording"));
        return result;
    }

    const qint64 actualSize = recordingInfo.exists() ? recordingInfo.size() : 0;
    if (data.recordingSizeBytes > 0
        && actualSize > 0
        && data.recordingSizeBytes != actualSize)
    {
        result.status = RecordingCalibrationLoadStatus::Invalid;
        result.error = invalidMessage(QStringLiteral(
            "the recorded file size does not match the sidecar"));
        return result;
    }

    if (data.calibrationApplied)
    {
        const double nominal = static_cast<double>(data.nominalSampleRateHz);
        const double minimumRate = nominal * (1.0 - kMaximumRateDeviationFraction);
        const double maximumRate = nominal * (1.0 + kMaximumRateDeviationFraction);
        const QString evidenceError = validateAppliedCalibration(data);
        if (!std::isfinite(data.measuredSampleRateHz)
            || data.measuredSampleRateHz <= minimumRate
            || data.measuredSampleRateHz >= maximumRate
            || !std::isfinite(data.clockErrorPpm)
            || data.qualityScore < -1
            || data.qualityScore > 100
            || !evidenceError.isEmpty())
        {
            result.status = RecordingCalibrationLoadStatus::Invalid;
            result.error = invalidMessage(QStringLiteral(
                "the measured rate or calibration evidence is invalid%1")
                .arg(evidenceError.isEmpty()
                         ? QString()
                         : QStringLiteral(": %1").arg(evidenceError)));
            return result;
        }

        // Recalculate the displayed error from the authoritative measured rate.
        // This prevents a stale or edited redundant JSON field from changing
        // the timing correction applied during playback.
        data.clockErrorPpm = AudioCalibrationUnits::sampleRateErrorPpm(
            data.measuredSampleRateHz, nominal);
        // Schema revision 3 and later store an explicit grade. It is
        // authoritative; the score is normalized only for compatibility with
        // older score-only UI. Revision 4 additionally carries the component
        // evidence and calibration identity used by v11.2.
        data.qualityScore =
            AudioCalibrationSerialization::normalizeCompatibilityScore(
                data.qualityGrade, data.qualityScore);
        result.status = RecordingCalibrationLoadStatus::ValidCalibrated;
    }
    else
    {
        data.measuredSampleRateHz =
            static_cast<double>(data.nominalSampleRateHz);
        data.clockErrorPpm = 0.0;
        data.hasStatistical95Interval = false;
        data.statistical95Ppm = 0.0;
        data.statisticalDegreesOfFreedom = 0;
        data.uncertaintyPpm = 0.0;
        data.networkAllowancePpm = 0.0;
        data.hasNetworkAllowance = false;
        data.hasTemporalStability = false;
        data.temporalStabilityPpm = 0.0;
        data.temporalStabilityResolutionPpm = 0.0;
        data.hasProviderAgreement = false;
        data.providerAgreementPpm = 0.0;
        data.providerAgreementResolutionPpm = 0.0;
        data.qualifiedIndependentProviders = 0;
        data.observedIndependentProviders = 0;
        data.endpointReplacementCount = 0;
        data.legacyWithoutStabilityAnalysis = false;
        data.calibrationId.clear();
        data.calibrationApplicationVersion.clear();
        data.qualityGrade = AudioCalibrationGrade::Unavailable;
        data.qualityScore = -1;
        result.status = RecordingCalibrationLoadStatus::ValidNominal;
    }

    result.data = data;
    return result;
}
