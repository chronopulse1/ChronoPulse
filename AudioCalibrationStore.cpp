#include "AudioCalibrationStore.h"

#include "AudioCalibrationPolicy.h"
#include "AudioCalibrationRecordValidation.h"
#include "AudioCalibrationPresentation.h"
#include "AudioCalibrationSerialization.h"
#include "SntpProviderConfiguration.h"
#include "WatchDatabase.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>

#ifndef CHRONOPULSE_APP_VERSION
#define CHRONOPULSE_APP_VERSION "11.2"
#endif

namespace
{
constexpr int kHistoryIndexFormatVersion = 2;
constexpr int kRecordFormatVersion = 2;
constexpr int kLegacyRecordFormatVersion = 1;

void setError(QString *target, const QString& message)
{
    if (target)
        *target = message;
}

bool finiteNonNegative(double value)
{
    return std::isfinite(value) && value >= 0.0;
}

QString cleanedId(const QString& value)
{
    QString result = value.trimmed();
    result.remove(QLatin1Char('{'));
    result.remove(QLatin1Char('}'));
    return result;
}

QJsonObject temporalSegmentToJson(
    const AudioCalibrationTemporalSegmentStatistics& segment)
{
    QJsonObject object;
    object.insert(QStringLiteral("label"), segment.label);
    object.insert(QStringLiteral("start_offset_seconds"),
                  segment.startOffsetSeconds);
    object.insert(QStringLiteral("end_offset_seconds"),
                  segment.endOffsetSeconds);
    object.insert(QStringLiteral("accepted_observations"),
                  segment.acceptedObservations);
    object.insert(QStringLiteral("effective_observations"),
                  segment.effectiveObservations);
    object.insert(QStringLiteral("measured_sample_rate"),
                  segment.measuredSampleRate);
    object.insert(QStringLiteral("error_ppm"), segment.errorPpm);
    object.insert(QStringLiteral("statistical_95_interval_ppm"),
                  segment.haveStatistical95Interval
                      ? QJsonValue(segment.statistical95Ppm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("qualified_for_stability"),
                  segment.qualifiedForStability);
    return object;
}

AudioCalibrationTemporalSegmentStatistics temporalSegmentFromJson(
    const QJsonObject& object)
{
    AudioCalibrationTemporalSegmentStatistics segment;
    segment.label = object.value(QStringLiteral("label")).toString();
    segment.startOffsetSeconds = object.value(
        QStringLiteral("start_offset_seconds")).toDouble();
    segment.endOffsetSeconds = object.value(
        QStringLiteral("end_offset_seconds")).toDouble();
    segment.acceptedObservations = object.value(
        QStringLiteral("accepted_observations")).toInt();
    segment.effectiveObservations = object.value(
        QStringLiteral("effective_observations")).toDouble();
    segment.measuredSampleRate = object.value(
        QStringLiteral("measured_sample_rate")).toDouble();
    segment.errorPpm = object.value(QStringLiteral("error_ppm")).toDouble();
    const QJsonValue interval = object.value(
        QStringLiteral("statistical_95_interval_ppm"));
    segment.statistical95Ppm = interval.toDouble();
    segment.haveStatistical95Interval = interval.isDouble()
        && finiteNonNegative(segment.statistical95Ppm);
    segment.qualifiedForStability = object.value(
        QStringLiteral("qualified_for_stability")).toBool(false);
    return segment;
}

QJsonObject referenceToJson(
    const AudioCalibrationReferenceStatistics& reference)
{
    QJsonObject object;
    object.insert(QStringLiteral("provider_identity"),
                  reference.providerIdentity);
    QJsonArray endpoints;
    for (const QString& endpoint : reference.endpointIdentities)
        endpoints.append(endpoint);
    object.insert(QStringLiteral("endpoint_identities"), endpoints);
    object.insert(QStringLiteral("endpoint_replacement_count"),
                  reference.endpointReplacementCount);
    object.insert(QStringLiteral("accepted_observations"),
                  reference.acceptedObservations);
    object.insert(QStringLiteral("effective_observations"),
                  reference.effectiveObservations);
    object.insert(QStringLiteral("observation_span_seconds"),
                  reference.observationSpanSeconds);
    object.insert(QStringLiteral("measured_sample_rate"),
                  reference.measuredSampleRate);
    object.insert(QStringLiteral("error_ppm"), reference.errorPpm);
    object.insert(QStringLiteral("statistical_95_interval_ppm"),
                  reference.haveStatistical95Interval
                      ? QJsonValue(reference.statistical95Ppm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("representative_low_delay_rtt_ms"),
                  reference.representativeLowDelayRoundTripMilliseconds);
    object.insert(QStringLiteral("network_allowance_ppm"),
                  reference.networkAllowancePpm);
    object.insert(QStringLiteral("slope_leverage_fraction"),
                  reference.slopeLeverageFraction);
    object.insert(QStringLiteral("covers_early_and_late"),
                  reference.coversEarlyAndLate);
    object.insert(QStringLiteral("qualified_for_network_allowance"),
                  reference.qualifiedForNetworkAllowance);
    object.insert(QStringLiteral("qualified_for_agreement"),
                  reference.qualifiedForAgreement);
    return object;
}

AudioCalibrationReferenceStatistics referenceFromJson(
    const QJsonObject& object)
{
    AudioCalibrationReferenceStatistics reference;
    reference.providerIdentity = object.value(
        QStringLiteral("provider_identity")).toString();
    // Early v11.2 development snapshots used provider_name. Accept it so an
    // interrupted beta upgrade cannot strand an otherwise valid record.
    if (reference.providerIdentity.isEmpty()) {
        reference.providerIdentity = object.value(
            QStringLiteral("provider_name")).toString();
    }
    for (const QJsonValue& endpoint : object.value(
             QStringLiteral("endpoint_identities")).toArray())
    {
        if (endpoint.isString())
            reference.endpointIdentities.append(endpoint.toString());
    }
    const int inferredEndpointReplacementCount = std::max(
        0,
        static_cast<int>(reference.endpointIdentities.size()) - 1);
    reference.endpointReplacementCount = object.value(
        QStringLiteral("endpoint_replacement_count")).toInt(
            inferredEndpointReplacementCount);
    reference.acceptedObservations = object.value(
        QStringLiteral("accepted_observations")).toInt();
    reference.effectiveObservations = object.value(
        QStringLiteral("effective_observations")).toDouble();
    reference.observationSpanSeconds = object.value(
        QStringLiteral("observation_span_seconds")).toDouble();
    reference.measuredSampleRate = object.value(
        QStringLiteral("measured_sample_rate")).toDouble();
    reference.errorPpm = object.value(
        QStringLiteral("error_ppm")).toDouble();
    const QJsonValue interval = object.value(
        QStringLiteral("statistical_95_interval_ppm"));
    reference.statistical95Ppm = interval.toDouble();
    reference.haveStatistical95Interval = interval.isDouble()
        && finiteNonNegative(reference.statistical95Ppm);
    reference.representativeLowDelayRoundTripMilliseconds = object.value(
        QStringLiteral("representative_low_delay_rtt_ms")).toDouble(
            object.value(QStringLiteral("best_round_trip_ms")).toDouble());
    reference.networkAllowancePpm = object.value(
        QStringLiteral("network_allowance_ppm")).toDouble();
    reference.slopeLeverageFraction = object.value(
        QStringLiteral("slope_leverage_fraction")).toDouble();
    reference.coversEarlyAndLate = object.value(
        QStringLiteral("covers_early_and_late")).toBool();
    reference.qualifiedForNetworkAllowance = object.value(
        QStringLiteral("qualified_for_network_allowance")).toBool(false);
    reference.qualifiedForAgreement = object.value(
        QStringLiteral("qualified_for_agreement")).toBool(false);
    return reference;
}


}

AudioCalibrationStore::AudioCalibrationStore(WatchDatabase *database)
    : mDatabase(database)
{
}

void AudioCalibrationStore::setDatabase(WatchDatabase *database)
{
    mDatabase = database;
}

bool AudioCalibrationStore::isAvailable() const
{
    return mDatabase && mDatabase->isOpen();
}

QString AudioCalibrationStore::preference(const QString& key,
                                          const QString& defaultValue,
                                          QString *errorMessage) const
{
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return defaultValue;
    }
    return mDatabase->applicationSetting(key, defaultValue, errorMessage);
}

bool AudioCalibrationStore::setPreference(const QString& key,
                                          const QString& value,
                                          QString *errorMessage)
{
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return false;
    }
    return mDatabase->setApplicationSetting(key, value, errorMessage);
}

QString AudioCalibrationStore::storageKey(const QAudioDevice& device,
                                          int nominalSampleRate)
{
    QByteArray identity = device.id();
    if (identity.isEmpty())
        identity = device.description().toUtf8();
    const QByteArray digest = QCryptographicHash::hash(
        identity, QCryptographicHash::Sha256).toHex().left(20);
    return QStringLiteral("audio_clock_calibration_%1_%2")
        .arg(QString::fromLatin1(digest))
        .arg(nominalSampleRate);
}

QString AudioCalibrationStore::historyIndexKey(
    const QAudioDevice& device, int nominalSampleRate)
{
    return storageKey(device, nominalSampleRate)
        + QStringLiteral("_history_index");
}

QString AudioCalibrationStore::historyRecordKey(
    const QAudioDevice& device,
    int nominalSampleRate,
    const QString& calibrationId)
{
    return storageKey(device, nominalSampleRate)
        + QStringLiteral("_record_") + cleanedId(calibrationId);
}

QString AudioCalibrationStore::legacyMigrationId(const QString& encoded)
{
    return QStringLiteral("legacy-%1").arg(QString::fromLatin1(
        QCryptographicHash::hash(encoded.toUtf8(), QCryptographicHash::Sha256)
            .toHex().left(24)));
}

AudioCalibrationStore::HistoryIndex AudioCalibrationStore::loadIndex(
    const QAudioDevice& device,
    int nominalSampleRate,
    QString *errorMessage) const
{
    HistoryIndex result;
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return result;
    }

    QString readError;
    const QString encoded = mDatabase->applicationSetting(
        historyIndexKey(device, nominalSampleRate), QString(), &readError);
    if (!readError.isEmpty()) {
        setError(errorMessage, readError);
        return result;
    }
    if (encoded.trimmed().isEmpty())
        return result;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(
        encoded.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setError(errorMessage,
                 QStringLiteral("The calibration-history index JSON is invalid."));
        return result;
    }

    const QJsonObject object = document.object();
    if (object.value(QStringLiteral("format_version")).toInt()
            != kHistoryIndexFormatVersion
        || object.value(QStringLiteral("nominal_sample_rate")).toInt()
            != nominalSampleRate)
    {
        setError(errorMessage,
                 QStringLiteral("The calibration-history index has an unsupported format."));
        return result;
    }

    QSet<QString> uniqueIds;
    for (const QJsonValue& value : object.value(
             QStringLiteral("record_ids")).toArray())
    {
        const QString id = cleanedId(value.toString());
        if (!id.isEmpty() && !uniqueIds.contains(id)) {
            uniqueIds.insert(id);
            result.recordIds.append(id);
        }
    }
    result.activeId = cleanedId(object.value(
        QStringLiteral("active_id")).toString());
    result.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    if (!result.activeId.isEmpty()
        && !result.recordIds.contains(result.activeId))
    {
        setError(errorMessage,
                 QStringLiteral("The calibration-history index names a missing active record."));
        return {};
    }
    result.valid = true;
    return result;
}

bool AudioCalibrationStore::saveIndex(
    const QAudioDevice& device,
    int nominalSampleRate,
    const HistoryIndex& index,
    QString *errorMessage)
{
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return false;
    }

    QJsonArray ids;
    QSet<QString> uniqueIds;
    for (const QString& rawId : index.recordIds) {
        const QString id = cleanedId(rawId);
        if (!id.isEmpty() && !uniqueIds.contains(id)) {
            uniqueIds.insert(id);
            ids.append(id);
        }
    }
    const QString activeId = cleanedId(index.activeId);
    if (!activeId.isEmpty() && !uniqueIds.contains(activeId)) {
        setError(errorMessage,
                 QStringLiteral("The active calibration is not present in the history index."));
        return false;
    }

    QJsonObject object;
    object.insert(QStringLiteral("format_version"),
                  kHistoryIndexFormatVersion);
    object.insert(QStringLiteral("nominal_sample_rate"), nominalSampleRate);
    object.insert(QStringLiteral("enabled"), index.enabled);
    object.insert(QStringLiteral("active_id"), activeId);
    object.insert(QStringLiteral("record_ids"), ids);
    return mDatabase->setApplicationSetting(
        historyIndexKey(device, nominalSampleRate),
        QString::fromUtf8(QJsonDocument(object).toJson(
            QJsonDocument::Compact)),
        errorMessage);
}

QString AudioCalibrationStore::encodeRecord(
    const AudioCalibrationRecord& record)
{
    QJsonObject object;
    object.insert(QStringLiteral("format_version"), kRecordFormatVersion);
    object.insert(QStringLiteral("calibration_id"), record.calibrationId);
    object.insert(QStringLiteral("device_description"),
                  record.deviceDescription);
    object.insert(QStringLiteral("nominal_sample_rate"),
                  record.nominalSampleRate);
    object.insert(QStringLiteral("measured_sample_rate"),
                  record.measuredSampleRate);
    object.insert(QStringLiteral("statistical_95_interval_ppm"),
                  record.hasStatistical95Interval
                      ? QJsonValue(record.statistical95Ppm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("statistical_95_degrees_of_freedom"),
                  record.statisticalDegreesOfFreedom);
    object.insert(QStringLiteral("network_uncertainty_floor_ppm"),
                  record.networkUncertaintyFloorPpm);
    object.insert(QStringLiteral("representative_best_endpoint_rtt_ms"),
                  record.representativeBestEndpointRoundTripMilliseconds);
    object.insert(QStringLiteral("qualified_network_endpoint_count"),
                  record.qualifiedNetworkEndpointCount);
    object.insert(QStringLiteral("temporal_stability_ppm"),
                  record.hasTemporalStability
                      ? QJsonValue(record.temporalStabilityPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("temporal_stability_resolution_ppm"),
                  record.temporalStabilityResolutionPpm);
    object.insert(QStringLiteral("first_half_error_ppm"),
                  record.firstHalfErrorPpm);
    object.insert(QStringLiteral("second_half_error_ppm"),
                  record.secondHalfErrorPpm);
    object.insert(QStringLiteral("qualified_temporal_block_count"),
                  record.qualifiedTemporalBlockCount);
    QJsonArray temporalSegments;
    for (const auto& segment : record.temporalSegments)
        temporalSegments.append(temporalSegmentToJson(segment));
    object.insert(QStringLiteral("temporal_segments"), temporalSegments);
    object.insert(QStringLiteral("endpoint_agreement_ppm"),
                  record.hasEndpointAgreement
                      ? QJsonValue(record.endpointAgreementPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("endpoint_agreement_resolution_ppm"),
                  record.endpointAgreementResolutionPpm);
    object.insert(QStringLiteral("qualified_independent_providers"),
                  record.qualifiedIndependentProviders);
    object.insert(QStringLiteral("observed_independent_providers"),
                  record.observedIndependentProviders);
    object.insert(QStringLiteral("endpoint_replacement_count"),
                  record.endpointReplacementCount);
    QJsonArray references;
    for (const auto& reference : record.referenceStatistics)
        references.append(referenceToJson(reference));
    object.insert(QStringLiteral("reference_statistics"), references);
    object.insert(QStringLiteral("uncertainty_ppm"), record.uncertaintyPpm);
    object.insert(QStringLiteral("effective_observations"),
                  record.effectiveObservations);
    object.insert(QStringLiteral("quality_grade"),
                  AudioCalibrationSerialization::gradeToken(
                      record.qualityGrade));
    object.insert(QStringLiteral("quality_score"),
                  AudioCalibrationSerialization::normalizeCompatibilityScore(
                      record.qualityGrade, record.qualityScore));
    object.insert(QStringLiteral("quality_level"),
                  AudioCalibrationPresentation::gradeName(
                      record.qualityGrade));
    object.insert(QStringLiteral("calibrated_utc"), record.calibratedUtc);
    object.insert(QStringLiteral("method"), record.method);
    QJsonArray configuredServers;
    for (const QString& server : record.configuredServers)
        configuredServers.append(server);
    object.insert(QStringLiteral("configured_servers"), configuredServers);
    object.insert(QStringLiteral("server"), record.server);
    object.insert(QStringLiteral("application_version"),
                  record.applicationVersion);
    object.insert(QStringLiteral("duration_seconds"),
                  static_cast<double>(record.durationSeconds));
    object.insert(QStringLiteral("observation_span_seconds"),
                  record.observationSpanSeconds);
    object.insert(QStringLiteral("accepted_observations"),
                  record.acceptedObservations);
    object.insert(QStringLiteral("rejected_observations"),
                  record.rejectedObservations);
    object.insert(QStringLiteral("audio_continuity_valid"),
                  record.audioContinuityValid);
    object.insert(QStringLiteral("audio_discontinuities"),
                  record.audioDiscontinuities);
    object.insert(QStringLiteral("median_round_trip_ms"),
                  record.medianRoundTripMilliseconds);
    object.insert(QStringLiteral("legacy_without_stability_analysis"),
                  record.legacyWithoutStabilityAnalysis);
    return QString::fromUtf8(QJsonDocument(object).toJson(
        QJsonDocument::Compact));
}

AudioCalibrationRecord AudioCalibrationStore::decodeRecord(
    const QString& encoded,
    int expectedNominalRate,
    QString *errorMessage)
{
    AudioCalibrationRecord record;
    if (encoded.trimmed().isEmpty())
        return record;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(
        encoded.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setError(errorMessage,
                 QStringLiteral("The stored calibration JSON is invalid."));
        return record;
    }

    const QJsonObject object = document.object();
    const int formatVersion = object.value(
        QStringLiteral("format_version")).toInt();
    if (formatVersion != kRecordFormatVersion
        && formatVersion != kLegacyRecordFormatVersion)
    {
        setError(errorMessage,
                 QStringLiteral("The stored calibration has an unsupported format version."));
        return record;
    }

    const int nominalRate = object.value(
        QStringLiteral("nominal_sample_rate")).toInt();
    const double measured = object.value(
        QStringLiteral("measured_sample_rate")).toDouble();
    const double uncertainty = object.value(
        QStringLiteral("uncertainty_ppm")).toDouble(
            std::numeric_limits<double>::quiet_NaN());
    const bool continuity = object.value(
        QStringLiteral("audio_continuity_valid")).toBool(false);
    if (expectedNominalRate <= 0 || nominalRate != expectedNominalRate) {
        setError(errorMessage,
                 QStringLiteral("The stored calibration does not match the selected device sample rate."));
        return record;
    }

    // Version-1 single-record storage kept the enabled flag inside the record.
    // Version-2 history stores it in the index, but retaining the decoded value
    // is necessary to preserve the user's choice during lazy migration.
    record.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    record.calibrationId = cleanedId(object.value(
        QStringLiteral("calibration_id")).toString());
    record.deviceDescription = object.value(
        QStringLiteral("device_description")).toString();
    record.nominalSampleRate = nominalRate;
    record.measuredSampleRate = measured;

    const QJsonValue statistical = object.value(
        QStringLiteral("statistical_95_interval_ppm"));
    record.statistical95Ppm = statistical.toDouble();
    record.statisticalDegreesOfFreedom = object.value(
        QStringLiteral("statistical_95_degrees_of_freedom")).toInt();
    record.hasStatistical95Interval = statistical.isDouble()
        && finiteNonNegative(record.statistical95Ppm)
        && record.statisticalDegreesOfFreedom > 0;
    if (!record.hasStatistical95Interval) {
        record.statistical95Ppm = 0.0;
        record.statisticalDegreesOfFreedom = 0;
    }

    record.networkUncertaintyFloorPpm = object.value(
        QStringLiteral("network_uncertainty_floor_ppm")).toDouble();
    record.representativeBestEndpointRoundTripMilliseconds = object.value(
        QStringLiteral("representative_best_endpoint_rtt_ms")).toDouble();
    record.qualifiedNetworkEndpointCount = object.value(
        QStringLiteral("qualified_network_endpoint_count")).toInt();

    const QJsonValue temporal = object.value(
        QStringLiteral("temporal_stability_ppm"));
    record.temporalStabilityPpm = temporal.toDouble();
    record.hasTemporalStability = temporal.isDouble()
        && finiteNonNegative(record.temporalStabilityPpm);
    record.temporalStabilityResolutionPpm = object.value(
        QStringLiteral("temporal_stability_resolution_ppm")).toDouble();
    record.firstHalfErrorPpm = object.value(
        QStringLiteral("first_half_error_ppm")).toDouble();
    record.secondHalfErrorPpm = object.value(
        QStringLiteral("second_half_error_ppm")).toDouble();
    record.qualifiedTemporalBlockCount = object.value(
        QStringLiteral("qualified_temporal_block_count")).toInt();
    for (const QJsonValue& value : object.value(
             QStringLiteral("temporal_segments")).toArray())
    {
        if (value.isObject())
            record.temporalSegments.append(
                temporalSegmentFromJson(value.toObject()));
    }

    const QJsonValue agreement = object.value(
        QStringLiteral("endpoint_agreement_ppm"));
    record.endpointAgreementPpm = agreement.toDouble();
    record.hasEndpointAgreement = agreement.isDouble()
        && finiteNonNegative(record.endpointAgreementPpm);
    record.endpointAgreementResolutionPpm = object.value(
        QStringLiteral("endpoint_agreement_resolution_ppm")).toDouble();
    record.qualifiedIndependentProviders = object.value(
        QStringLiteral("qualified_independent_providers")).toInt();
    record.observedIndependentProviders = object.value(
        QStringLiteral("observed_independent_providers")).toInt();
    record.endpointReplacementCount = object.value(
        QStringLiteral("endpoint_replacement_count")).toInt();
    for (const QJsonValue& value : object.value(
             QStringLiteral("reference_statistics")).toArray())
    {
        if (value.isObject())
            record.referenceStatistics.append(
                referenceFromJson(value.toObject()));
    }

    record.uncertaintyPpm = uncertainty;
    record.effectiveObservations = object.value(
        QStringLiteral("effective_observations")).toDouble(
            static_cast<double>(object.value(
                QStringLiteral("accepted_observations")).toInt()));
    record.qualityScore = object.value(
        QStringLiteral("quality_score")).toInt(-1);
    const QJsonValue explicitGrade = object.value(
        QStringLiteral("quality_grade"));
    if (explicitGrade.isString()
        && !AudioCalibrationSerialization::tryParseGradeToken(
            explicitGrade.toString(), &record.qualityGrade))
    {
        setError(errorMessage,
                 QStringLiteral("The stored calibration contains an invalid quality grade."));
        return {};
    }
    if (!explicitGrade.isString()
        && formatVersion == kRecordFormatVersion)
    {
        setError(errorMessage,
                 QStringLiteral("The stored v11.2 calibration is missing its explicit quality grade."));
        return {};
    }

    record.calibratedUtc = object.value(
        QStringLiteral("calibrated_utc")).toString();
    record.method = object.value(QStringLiteral("method")).toString(
        QStringLiteral("Internet SNTP"));
    record.server = object.value(QStringLiteral("server")).toString();
    for (const QJsonValue& value : object.value(
             QStringLiteral("configured_servers")).toArray())
    {
        if (value.isString())
            record.configuredServers.append(value.toString());
    }
    if (record.configuredServers.isEmpty()
        && !record.server.trimmed().isEmpty())
    {
        record.configuredServers.append(record.server);
    }
    if (!record.configuredServers.isEmpty()) {
        const SntpProviderConfiguration::ValidationResult configuration =
            SntpProviderConfiguration::validate(record.configuredServers);
        if (configuration.isValid()) {
            record.configuredServers = configuration.providers;
            record.server = configuration.providers.constFirst();
        }
    }
    record.applicationVersion = object.value(
        QStringLiteral("application_version")).toString();
    record.durationSeconds = static_cast<qint64>(object.value(
        QStringLiteral("duration_seconds")).toDouble());
    record.observationSpanSeconds = object.value(
        QStringLiteral("observation_span_seconds")).toDouble();
    record.acceptedObservations = object.value(
        QStringLiteral("accepted_observations")).toInt();
    record.rejectedObservations = object.value(
        QStringLiteral("rejected_observations")).toInt();
    record.audioContinuityValid = continuity;
    record.audioDiscontinuities = object.value(
        QStringLiteral("audio_discontinuities")).toInt();
    record.medianRoundTripMilliseconds = object.value(
        QStringLiteral("median_round_trip_ms")).toDouble();
    record.legacyWithoutStabilityAnalysis = formatVersion
            == kLegacyRecordFormatVersion
        || object.value(
            QStringLiteral("legacy_without_stability_analysis")).toBool(false);

    if (record.legacyWithoutStabilityAnalysis) {
        const AudioCalibrationGrade supportedLegacyGrade =
            AudioCalibrationRecordValidation::legacyGradeFromEvidence(
                record.uncertaintyPpm,
                record.observationSpanSeconds,
                record.effectiveObservations,
                record.audioContinuityValid);
        if (!explicitGrade.isString()
            || static_cast<int>(record.qualityGrade)
                > static_cast<int>(supportedLegacyGrade))
        {
            record.qualityGrade = supportedLegacyGrade;
        }
    }
    record.qualityScore =
        AudioCalibrationSerialization::normalizeCompatibilityScore(
            record.qualityGrade, record.qualityScore);

    const QString validationError =
        AudioCalibrationRecordValidation::validate(
            record, expectedNominalRate, false);
    if (!validationError.isEmpty()) {
        setError(errorMessage,
                 QStringLiteral("The stored calibration failed validation: %1.")
                     .arg(validationError));
        return {};
    }
    record.valid = true;
    return record;
}

bool AudioCalibrationStore::saveRecord(
    const QAudioDevice& device,
    int nominalSampleRate,
    const AudioCalibrationRecord& record,
    QString *errorMessage)
{
    const QString validationError =
        AudioCalibrationRecordValidation::validate(
            record, nominalSampleRate, true);
    if (!isAvailable() || !record.valid || !validationError.isEmpty()) {
        setError(errorMessage,
                 validationError.isEmpty()
                     ? QStringLiteral("The calibration history record is invalid.")
                     : QStringLiteral("The calibration history record is invalid: %1.")
                           .arg(validationError));
        return false;
    }
    return mDatabase->setApplicationSetting(
        historyRecordKey(device, nominalSampleRate, record.calibrationId),
        encodeRecord(record), errorMessage);
}

AudioCalibrationRecord AudioCalibrationStore::loadRecord(
    const QAudioDevice& device,
    int nominalSampleRate,
    const QString& calibrationId,
    QString *errorMessage) const
{
    if (!isAvailable())
        return {};
    QString readError;
    const QString encoded = mDatabase->applicationSetting(
        historyRecordKey(device, nominalSampleRate, calibrationId),
        QString(), &readError);
    if (!readError.isEmpty()) {
        setError(errorMessage, readError);
        return {};
    }
    if (encoded.trimmed().isEmpty()) {
        setError(errorMessage,
                 QStringLiteral("A calibration-history record is missing."));
        return {};
    }
    AudioCalibrationRecord record = decodeRecord(
        encoded, nominalSampleRate, errorMessage);
    if (!record.valid)
        return record;

    const QString expectedId = cleanedId(calibrationId);
    if (record.calibrationId.isEmpty()) {
        record.calibrationId = expectedId;
    } else if (record.calibrationId != expectedId) {
        setError(errorMessage,
                 QStringLiteral("A calibration-history record ID does not match its index key."));
        return {};
    }
    return record;
}

bool AudioCalibrationStore::ensureMigrated(
    const QAudioDevice& device,
    int nominalSampleRate,
    QString *errorMessage)
{
    if (device.isNull() || nominalSampleRate <= 0 || !isAvailable())
        return true;

    QString indexError;
    const HistoryIndex existing = loadIndex(
        device, nominalSampleRate, &indexError);
    if (!indexError.isEmpty()) {
        setError(errorMessage, indexError);
        return false;
    }
    if (existing.valid)
        return true;

    QString readError;
    const QString legacyEncoded = mDatabase->applicationSetting(
        storageKey(device, nominalSampleRate), QString(), &readError);
    if (!readError.isEmpty()) {
        setError(errorMessage, readError);
        return false;
    }
    if (legacyEncoded.trimmed().isEmpty())
        return true;

    QString decodeError;
    AudioCalibrationRecord legacy = decodeRecord(
        legacyEncoded, nominalSampleRate, &decodeError);
    if (!legacy.valid) {
        setError(errorMessage, decodeError.isEmpty()
            ? QStringLiteral("The legacy calibration could not be migrated.")
            : decodeError);
        return false;
    }

    legacy.calibrationId = legacyMigrationId(legacyEncoded);
    legacy.legacyWithoutStabilityAnalysis = true;
    if (legacy.applicationVersion.isEmpty())
        legacy.applicationVersion = QStringLiteral("Legacy");
    if (!saveRecord(device, nominalSampleRate, legacy, errorMessage))
        return false;

    HistoryIndex index;
    index.valid = true;
    index.enabled = legacy.enabled;
    index.activeId = legacy.calibrationId;
    index.recordIds.append(legacy.calibrationId);
    if (!saveIndex(device, nominalSampleRate, index, errorMessage)) {
        QString ignored;
        mDatabase->removeApplicationSetting(
            historyRecordKey(device, nominalSampleRate,
                             legacy.calibrationId),
            &ignored);
        return false;
    }

    // The new index is now authoritative. Failure to remove the legacy value is
    // harmless and must not roll back a completed migration.
    QString ignored;
    mDatabase->removeApplicationSetting(
        storageKey(device, nominalSampleRate), &ignored);
    return true;
}

AudioCalibrationRecord AudioCalibrationStore::load(
    const QAudioDevice& device,
    int nominalSampleRate,
    QString *errorMessage)
{
    if (device.isNull() || nominalSampleRate <= 0 || !isAvailable())
        return {};
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return {};

    QString indexError;
    const HistoryIndex index = loadIndex(
        device, nominalSampleRate, &indexError);
    if (!indexError.isEmpty()) {
        setError(errorMessage, indexError);
        return {};
    }
    if (!index.valid || index.activeId.isEmpty())
        return {};

    AudioCalibrationRecord record = loadRecord(
        device, nominalSampleRate, index.activeId, errorMessage);
    if (record.valid) {
        record.active = true;
        record.enabled = index.enabled;
    }
    return record;
}

QVector<AudioCalibrationRecord> AudioCalibrationStore::history(
    const QAudioDevice& device,
    int nominalSampleRate,
    QString *errorMessage)
{
    QVector<AudioCalibrationRecord> result;
    if (device.isNull() || nominalSampleRate <= 0 || !isAvailable())
        return result;
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return result;

    QString indexError;
    const HistoryIndex index = loadIndex(
        device, nominalSampleRate, &indexError);
    if (!indexError.isEmpty()) {
        setError(errorMessage, indexError);
        return result;
    }
    if (!index.valid)
        return result;

    QStringList invalidIds;
    // Newest records are appended to the index, so iterate backwards for the
    // history dialog while keeping the immutable persisted order stable.
    for (auto it = index.recordIds.crbegin();
         it != index.recordIds.crend(); ++it)
    {
        QString recordError;
        AudioCalibrationRecord record = loadRecord(
            device, nominalSampleRate, *it, &recordError);
        if (!record.valid) {
            invalidIds.append(*it);
            continue;
        }
        record.active = record.calibrationId == index.activeId;
        record.enabled = index.enabled;
        result.append(record);
    }
    if (!invalidIds.isEmpty()) {
        setError(errorMessage,
                 QStringLiteral("%1 calibration-history record(s) could not be read; valid records remain available.")
                     .arg(invalidIds.size()));
    }
    return result;
}

bool AudioCalibrationStore::save(
    const QAudioDevice& device,
    const QString& displayName,
    int nominalSampleRate,
    const AudioClockCalibrationStatistics& statistics,
    const QStringList& configuredServers,
    QString *savedCalibrationId,
    QString *errorMessage)
{
    if (savedCalibrationId)
        savedCalibrationId->clear();
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return false;
    }
    if (device.isNull() || nominalSampleRate <= 0
        || !statistics.haveEstimate
        || !statistics.haveUncertainty
        || !statistics.audioContinuityValid
        || statistics.gradeConfirmationInProgress
        || !AudioCalibrationPolicy::gradeAtLeast(
            statistics.qualityGrade, AudioCalibrationGrade::Operational))
    {
        setError(errorMessage,
                 QStringLiteral("The calibration result is incomplete, unconfirmed, or below Operational grade."));
        return false;
    }
    if (statistics.qualityGrade == AudioCalibrationGrade::Reference
        && statistics.qualifiedIndependentProviders
            < AudioCalibrationPolicy::kReferenceMinimumIndependentProviders)
    {
        setError(errorMessage,
                 QStringLiteral("Reference grade requires two qualified independent providers."));
        return false;
    }
    const SntpProviderConfiguration::ValidationResult providerConfiguration =
        SntpProviderConfiguration::validate(configuredServers);
    if (!providerConfiguration.isValid()) {
        setError(errorMessage, providerConfiguration.errorMessage);
        return false;
    }
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return false;

    AudioCalibrationRecord record;
    record.valid = true;
    record.active = true;
    record.enabled = true;
    record.calibrationId = QUuid::createUuid().toString(
        QUuid::WithoutBraces);
    record.deviceDescription = displayName;
    record.nominalSampleRate = nominalSampleRate;
    record.measuredSampleRate = statistics.measuredSampleRate;
    record.hasStatistical95Interval =
        statistics.haveStatistical95Interval;
    record.statistical95Ppm = statistics.statistical95Ppm;
    record.statisticalDegreesOfFreedom =
        statistics.statisticalDegreesOfFreedom;
    record.networkUncertaintyFloorPpm =
        statistics.networkUncertaintyFloorPpm;
    record.representativeBestEndpointRoundTripMilliseconds =
        statistics.representativeBestEndpointRoundTripMilliseconds;
    record.qualifiedNetworkEndpointCount =
        statistics.qualifiedNetworkEndpointCount;
    record.hasTemporalStability = statistics.haveTemporalStability;
    record.temporalStabilityPpm = statistics.temporalStabilityPpm;
    record.temporalStabilityResolutionPpm =
        statistics.temporalStabilityResolutionPpm;
    record.firstHalfErrorPpm = statistics.firstHalfErrorPpm;
    record.secondHalfErrorPpm = statistics.secondHalfErrorPpm;
    record.qualifiedTemporalBlockCount =
        statistics.qualifiedTemporalBlockCount;
    record.temporalSegments = statistics.temporalSegments;
    record.hasEndpointAgreement = statistics.haveEndpointAgreement;
    record.endpointAgreementPpm = statistics.endpointAgreementPpm;
    record.endpointAgreementResolutionPpm =
        statistics.endpointAgreementResolutionPpm;
    record.qualifiedIndependentProviders =
        statistics.qualifiedIndependentProviders;
    record.observedIndependentProviders =
        statistics.observedIndependentProviders;
    record.endpointReplacementCount =
        statistics.endpointReplacementCount;
    record.referenceStatistics = statistics.referenceStatistics;
    record.uncertaintyPpm = statistics.uncertaintyPpm;
    record.effectiveObservations = statistics.effectiveObservations;
    record.qualityGrade = statistics.qualityGrade;
    record.qualityScore = statistics.qualityScore;
    record.calibratedUtc = QDateTime::currentDateTimeUtc().toString(
        Qt::ISODateWithMs);
    record.method = QStringLiteral(
        "Internet SNTP regression with pinned independent providers");
    record.configuredServers = providerConfiguration.providers;
    record.server = providerConfiguration.providers.constFirst();
    record.applicationVersion = QString::fromLatin1(
        CHRONOPULSE_APP_VERSION);
    record.durationSeconds = statistics.elapsedSeconds;
    record.observationSpanSeconds = statistics.observationSpanSeconds;
    record.acceptedObservations = statistics.acceptedObservations;
    record.rejectedObservations = statistics.rejectedObservations;
    record.audioContinuityValid = statistics.audioContinuityValid;
    record.audioDiscontinuities = statistics.audioDiscontinuities;
    record.medianRoundTripMilliseconds =
        statistics.medianRoundTripMilliseconds;

    if (!saveRecord(device, nominalSampleRate, record, errorMessage))
        return false;

    QString indexError;
    HistoryIndex index = loadIndex(
        device, nominalSampleRate, &indexError);
    if (!indexError.isEmpty()) {
        QString ignored;
        mDatabase->removeApplicationSetting(
            historyRecordKey(device, nominalSampleRate,
                             record.calibrationId),
            &ignored);
        setError(errorMessage, indexError);
        return false;
    }
    if (!index.valid) {
        index.valid = true;
        index.enabled = true;
    }
    index.recordIds.removeAll(record.calibrationId);
    index.recordIds.append(record.calibrationId);
    index.activeId = record.calibrationId;
    index.enabled = true;
    if (!saveIndex(device, nominalSampleRate, index, errorMessage)) {
        QString ignored;
        mDatabase->removeApplicationSetting(
            historyRecordKey(device, nominalSampleRate,
                             record.calibrationId),
            &ignored);
        return false;
    }

    if (savedCalibrationId)
        *savedCalibrationId = record.calibrationId;
    return true;
}

bool AudioCalibrationStore::setActive(
    const QAudioDevice& device,
    int nominalSampleRate,
    const QString& calibrationId,
    QString *errorMessage)
{
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return false;
    HistoryIndex index = loadIndex(device, nominalSampleRate, errorMessage);
    const QString id = cleanedId(calibrationId);
    if (!index.valid || id.isEmpty() || !index.recordIds.contains(id)) {
        setError(errorMessage,
                 QStringLiteral("The selected calibration history record does not exist."));
        return false;
    }
    QString recordError;
    if (!loadRecord(device, nominalSampleRate, id, &recordError).valid) {
        setError(errorMessage, recordError.isEmpty()
            ? QStringLiteral("The selected calibration record is invalid.")
            : recordError);
        return false;
    }
    index.activeId = id;
    return saveIndex(device, nominalSampleRate, index, errorMessage);
}

bool AudioCalibrationStore::removeRecord(
    const QAudioDevice& device,
    int nominalSampleRate,
    const QString& calibrationId,
    QString *errorMessage)
{
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return false;
    HistoryIndex index = loadIndex(device, nominalSampleRate, errorMessage);
    const QString id = cleanedId(calibrationId);
    if (!index.valid || id.isEmpty() || !index.recordIds.contains(id)) {
        setError(errorMessage,
                 QStringLiteral("The selected calibration history record does not exist."));
        return false;
    }

    index.recordIds.removeAll(id);
    if (index.activeId == id) {
        index.activeId = index.recordIds.isEmpty()
            ? QString() : index.recordIds.constLast();
    }

    if (index.recordIds.isEmpty()) {
        if (!mDatabase->removeApplicationSetting(
                historyIndexKey(device, nominalSampleRate), errorMessage))
        {
            return false;
        }
    } else if (!saveIndex(device, nominalSampleRate, index, errorMessage)) {
        return false;
    }

    QString removeError;
    if (!mDatabase->removeApplicationSetting(
            historyRecordKey(device, nominalSampleRate, id), &removeError))
    {
        setError(errorMessage,
                 QStringLiteral("The history index was updated, but the obsolete record could not be removed: %1")
                     .arg(removeError));
        return false;
    }
    return true;
}

bool AudioCalibrationStore::remove(
    const QAudioDevice& device,
    int nominalSampleRate,
    QString *errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!isAvailable()) {
        setError(errorMessage,
                 QStringLiteral("The ChronoPulse database is not open."));
        return false;
    }

    // Reset is also the recovery path for malformed legacy data or a damaged
    // history index, so it must not depend on successful migration/parsing.
    // Read a valid index only to discover immutable record documents that can
    // be cleaned up after the authoritative keys are removed.
    QString indexError;
    const HistoryIndex index = loadIndex(
        device, nominalSampleRate, &indexError);

    // Remove the index first so no history record can remain active if cleanup
    // is interrupted. This also discards an unreadable index. If it was
    // unreadable, its record IDs cannot be enumerated; any orphaned immutable
    // documents are intentionally inert and cannot be selected or applied.
    if (!mDatabase->removeApplicationSetting(
            historyIndexKey(device, nominalSampleRate), errorMessage))
    {
        return false;
    }

    // Remove the pre-history setting as an authoritative key as well. Leaving
    // it behind could cause a valid legacy record to be migrated again after a
    // reset, so a failure here is reported to the caller.
    if (!mDatabase->removeApplicationSetting(
            storageKey(device, nominalSampleRate), errorMessage))
    {
        return false;
    }

    for (const QString& id : index.recordIds) {
        QString ignored;
        mDatabase->removeApplicationSetting(
            historyRecordKey(device, nominalSampleRate, id), &ignored);
    }
    return true;
}

bool AudioCalibrationStore::setEnabled(
    const QAudioDevice& device,
    int nominalSampleRate,
    bool enabled,
    QString *errorMessage)
{
    if (!ensureMigrated(device, nominalSampleRate, errorMessage))
        return false;
    HistoryIndex index = loadIndex(device, nominalSampleRate, errorMessage);
    if (!index.valid || index.recordIds.isEmpty()) {
        setError(errorMessage,
                 QStringLiteral("No stored calibration exists for this device and rate."));
        return false;
    }
    index.enabled = enabled;
    return saveIndex(device, nominalSampleRate, index, errorMessage);
}
