#include "WatchDatabase.h"
#include "ProvisionalTraceSchema.h"
#include "WatchAnalysis/TraceSegments.h"
#include "PowerReserve/PowerReserveStorage.h"
#include "WatchToleranceProfile.h"
#include "Isochronism/IsochronismCurveAggregator.h"
#include "TourbillonPolar/TourbillonPolarConfigPolicy.h"
#include "TourbillonPolar/TourbillonPolarPositions.h"
#include "WatchAnalysis/TraceDecimator.h"
#include "WatchAnalysis/TraceSmoother.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTimeZone>
#include <QVariant>
#include <QUuid>
#include <QtGlobal>

#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <utility>

namespace
{
constexpr int kOldestMigratableSchemaVersion = 44;
constexpr int kSchema45 = 45;
constexpr int kSchema46 = 46;
constexpr int kSchema47 = 47;
constexpr int kSchema48 = 48;
constexpr int kSchema49 = 49;
constexpr int kSchema50 = 50;
constexpr int kSchemaVersion = 51;

bool isSupportedSchemaVersion(int version)
{
    return version == kSchemaVersion
        || version == kSchema50
        || version == kSchema49
        || version == kSchema48
        || version == kSchema47
        || version == kSchema46
        || version == kSchema45
        || version == kOldestMigratableSchemaVersion;
}

QStringList isoSchemaStatements()
{
    return {
        QStringLiteral(
            "CREATE TABLE iso_tests ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " watch_id INTEGER NOT NULL,"
            " target_elapsed_seconds INTEGER NOT NULL CHECK(target_elapsed_seconds > 0),"
            " position_mode INTEGER NOT NULL DEFAULT 6 CHECK(position_mode = 6),"
            " state INTEGER NOT NULL DEFAULT 0 CHECK(state BETWEEN 0 AND 4),"
            " started_utc TEXT NOT NULL,"
            " phase1_completed_utc TEXT NOT NULL DEFAULT '',"
            " phase2_started_utc TEXT NOT NULL DEFAULT '',"
            " completed_utc TEXT NOT NULL DEFAULT '',"
            " updated_utc TEXT NOT NULL,"
            " application_version TEXT NOT NULL DEFAULT '',"
            " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE TABLE iso_position_results ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " iso_test_id INTEGER NOT NULL,"
            " phase INTEGER NOT NULL CHECK(phase IN (0,1)),"
            " position TEXT NOT NULL CHECK(position IN ('DU','DD','CL','CD','CR','CU')),"
            " captured_utc TEXT NOT NULL,"
            " duration_ms INTEGER NOT NULL CHECK(duration_ms >= 0),"
            " sample_count INTEGER NOT NULL CHECK(sample_count > 0),"
            " average_rate_s_per_day REAL NOT NULL,"
            " average_beat_error_ms REAL NOT NULL CHECK(average_beat_error_ms >= 0),"
            " average_amplitude_deg REAL NOT NULL CHECK(average_amplitude_deg >= 0),"
            " FOREIGN KEY(iso_test_id) REFERENCES iso_tests(id) ON DELETE CASCADE,"
            " UNIQUE(iso_test_id, phase, position)"
            ")"),
        QStringLiteral(
            "CREATE TABLE iso_curve_samples ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " iso_test_id INTEGER NOT NULL,"
            " phase INTEGER NOT NULL CHECK(phase IN (0,1)),"
            " position TEXT NOT NULL CHECK(position IN ('DU','DD','CL','CD','CR','CU')),"
            " recorded_utc TEXT NOT NULL,"
            " rate_s_per_day REAL NOT NULL,"
            " beat_error_ms REAL NOT NULL CHECK(beat_error_ms >= 0),"
            " amplitude_deg REAL NOT NULL CHECK(amplitude_deg >= 0),"
            " FOREIGN KEY(iso_test_id) REFERENCES iso_tests(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE INDEX idx_iso_tests_watch_time "
            "ON iso_tests(watch_id, started_utc)"),
        QStringLiteral(
            "CREATE UNIQUE INDEX idx_iso_tests_one_active_per_watch "
            "ON iso_tests(watch_id) WHERE state IN (0,1,2)"),
        QStringLiteral(
            "CREATE INDEX idx_iso_results_test_phase "
            "ON iso_position_results(iso_test_id, phase, position)"),
        QStringLiteral(
            "CREATE INDEX idx_iso_curve_test_position "
            "ON iso_curve_samples(iso_test_id, position, phase, amplitude_deg)")
    };
}

const QStringList& tourbillonTimebaseColumns()
{
    static const QStringList columns = {
        QStringLiteral("timebase_provenance_available"),
        QStringLiteral("nominal_sample_rate_hz"),
        QStringLiteral("effective_sample_rate_hz"),
        QStringLiteral("timebase_correction_applied"),
        QStringLiteral("calibration_id"),
        QStringLiteral("clock_error_ppm"),
        QStringLiteral("uncertainty_ppm"),
        QStringLiteral("calibration_method"),
        QStringLiteral("calibration_date_utc")
    };
    return columns;
}

const QVector<QPair<QString, QString>>& positionContextColumns()
{
    static const QVector<QPair<QString, QString>> columns = {
        {QStringLiteral("run_metadata_json"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("quality_sample_count"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_rate_sigma_sum"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_rate_sigma_max"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_amplitude_sigma_sum"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_amplitude_sigma_max"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_residual_rms_sum"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_residual_rms_max"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_noise_max"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_rejected_max"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_window_min"), QStringLiteral("REAL NOT NULL DEFAULT 0")},
        {QStringLiteral("quality_window_max"), QStringLiteral("REAL NOT NULL DEFAULT 0")}
    };
    return columns;
}

QString contextMetadataJson(const WatchPositionTestContext& context)
{
    if (!context.metadataAvailable)
        return QString();

    QJsonObject object;
    object.insert(QStringLiteral("format"), 2);
    object.insert(QStringLiteral("applicationVersion"), context.applicationVersion);
    object.insert(QStringLiteral("positionMode"), context.positionMode);
    object.insert(QStringLiteral("inputMode"), context.inputMode);
    object.insert(QStringLiteral("inputDevice"), context.inputDevice);
    object.insert(QStringLiteral("bphMode"), context.bphMode);
    object.insert(QStringLiteral("resolvedBph"), context.resolvedBph);
    object.insert(QStringLiteral("liftAngleDegrees"), context.liftAngleDegrees);
    object.insert(QStringLiteral("integrationSetting"), context.integrationSetting);
    object.insert(QStringLiteral("sampleRateHz"), context.sampleRateHz);
    object.insert(QStringLiteral("highPassCutoffHz"), context.highPassCutoffHz);
    object.insert(QStringLiteral("electricalNoiseFilterEnabled"),
                  context.electricalNoiseFilterEnabled);
    object.insert(QStringLiteral("cEventTimingMode"), context.cEventTimingMode);
    object.insert(QStringLiteral("agcAvailable"), context.agcAvailable);
    object.insert(QStringLiteral("agcEnabled"), context.agcEnabled);
    object.insert(QStringLiteral("enhancementsAvailable"), context.enhancementsAvailable);
    object.insert(QStringLiteral("enhancementsEnabled"), context.enhancementsEnabled);
    object.insert(QStringLiteral("stabilizationMilliseconds"),
                  static_cast<double>(context.stabilizationMilliseconds));
    object.insert(QStringLiteral("plannedMeasurementMilliseconds"),
                  static_cast<double>(context.plannedMeasurementMilliseconds));
    if (context.isoTestId > 0
        && Isochronism::isValidPhase(
            static_cast<Isochronism::Phase>(context.isoPhase)))
    {
        object.insert(QStringLiteral("isoTestId"),
                      static_cast<double>(context.isoTestId));
        object.insert(QStringLiteral("isoPhase"), context.isoPhase);
        object.insert(QStringLiteral("isoInvalidationReason"), context.isoInvalidationReason);
        object.insert(QStringLiteral("isoAcceptedSampleGapCount"), static_cast<double>(context.isoAcceptedSampleGapCount));
        object.insert(QStringLiteral("isoAcceptedSampleGapSpanMilliseconds"), static_cast<double>(context.isoAcceptedSampleGapSpanMilliseconds));
        object.insert(QStringLiteral("isoMaximumAcceptedSampleGapMilliseconds"), static_cast<double>(context.isoMaximumAcceptedSampleGapMilliseconds));
    }
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

void applyContextMetadata(const QString& json, WatchPositionTestContext* context)
{
    if (!context || json.trimmed().isEmpty())
        return;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonObject object = document.object();
    const int format = object.value(QStringLiteral("format")).toInt();
    if (format != 1 && format != 2)
        return;

    context->metadataAvailable = true;
    context->applicationVersion = object.value(QStringLiteral("applicationVersion")).toString();
    context->positionMode = object.value(QStringLiteral("positionMode")).toInt();
    context->inputMode = object.value(QStringLiteral("inputMode")).toString();
    context->inputDevice = object.value(QStringLiteral("inputDevice")).toString();
    context->bphMode = object.value(QStringLiteral("bphMode")).toString();
    context->resolvedBph = object.value(QStringLiteral("resolvedBph")).toInt();
    context->liftAngleDegrees = object.value(QStringLiteral("liftAngleDegrees")).toInt();
    context->integrationSetting = object.value(QStringLiteral("integrationSetting")).toString();
    context->sampleRateHz = object.value(QStringLiteral("sampleRateHz")).toInt();
    context->highPassCutoffHz = object.value(QStringLiteral("highPassCutoffHz")).toDouble();
    context->electricalNoiseFilterEnabled =
        object.value(QStringLiteral("electricalNoiseFilterEnabled")).toBool();
    context->cEventTimingMode = object.value(QStringLiteral("cEventTimingMode")).toString();
    context->agcAvailable = object.value(QStringLiteral("agcAvailable")).toBool();
    context->agcEnabled = object.value(QStringLiteral("agcEnabled")).toBool();
    context->enhancementsAvailable =
        object.value(QStringLiteral("enhancementsAvailable")).toBool();
    context->enhancementsEnabled =
        object.value(QStringLiteral("enhancementsEnabled")).toBool();
    context->stabilizationMilliseconds = static_cast<qint64>(
        object.value(QStringLiteral("stabilizationMilliseconds")).toDouble());
    context->plannedMeasurementMilliseconds = static_cast<qint64>(
        object.value(QStringLiteral("plannedMeasurementMilliseconds")).toDouble());
    if (format >= 2)
    {
        const qint64 isoTestId = static_cast<qint64>(
            object.value(QStringLiteral("isoTestId")).toDouble(-1.0));
        const int isoPhase = object.value(QStringLiteral("isoPhase")).toInt(-1);
        if (isoTestId > 0
            && Isochronism::isValidPhase(
                static_cast<Isochronism::Phase>(isoPhase)))
        {
            context->isoTestId = isoTestId;
            context->isoPhase = isoPhase;
            context->isoInvalidationReason =
                object.value(QStringLiteral("isoInvalidationReason")).toString();
            context->isoAcceptedSampleGapCount = static_cast<qint64>(
                object.value(QStringLiteral("isoAcceptedSampleGapCount")).toDouble());
            context->isoAcceptedSampleGapSpanMilliseconds = static_cast<qint64>(
                object.value(QStringLiteral("isoAcceptedSampleGapSpanMilliseconds")).toDouble());
            context->isoMaximumAcceptedSampleGapMilliseconds = static_cast<qint64>(
                object.value(QStringLiteral("isoMaximumAcceptedSampleGapMilliseconds")).toDouble());
        }
    }
}

/**
 * Streams database rows through an optional centered physical-time smoother.
 *
 * The query must expose recorded UTC, elapsed milliseconds, Rate, Beat Error,
 * and Amplitude in columns 0..4 and already be ordered chronologically. Keeping
 * this adapter in one place ensures Dial Trace and Total Trace use identical
 * raw-first processing without duplicating cursor/window state machines.
 */
class MeasurementSampleQueryStream
{
public:
    using UtcDecoder = std::function<QDateTime(const QVariant&)>;

    MeasurementSampleQueryStream(
        QSqlQuery* query,
        qint64 smoothingWindowMilliseconds,
        UtcDecoder utcDecoder)
        : query_(query)
        , utcDecoder_(std::move(utcDecoder))
        , smoother_(smoothingWindowMilliseconds)
        , smoothingEnabled_(smoothingWindowMilliseconds > 0)
        , smootherFinished_(!smoothingEnabled_)
    {
    }

    bool next(WatchMeasurementSample* destination)
    {
        if (!destination || !query_)
            return false;

        while (ready_.empty())
        {
            if (!queryFinished_ && query_->next())
            {
                const WatchMeasurementSample raw = readCurrent();
                if (smoothingEnabled_)
                {
                    WatchAnalysis::TraceReduction::TimedTracePoint point;
                    point.recordedAtUtcMilliseconds =
                        raw.recordedAtUtc.toMSecsSinceEpoch();
                    point.elapsedMilliseconds = raw.elapsedMilliseconds;
                    point.provisional = raw.provisional;
                    point.values = {raw.rateSecondsPerDay,
                                    raw.beatErrorMilliseconds,
                                    raw.amplitudeDegrees};
                    append(smoother_.add(point));
                }
                else
                {
                    ready_.push_back(raw);
                }
                continue;
            }

            queryFinished_ = true;
            if (!smootherFinished_)
            {
                append(smoother_.finish());
                smootherFinished_ = true;
                continue;
            }
            return false;
        }

        *destination = ready_.front();
        ready_.pop_front();
        return true;
    }

private:
    WatchMeasurementSample readCurrent() const
    {
        WatchMeasurementSample sample;
        sample.recordedAtUtc = utcDecoder_(query_->value(0));
        sample.elapsedMilliseconds = query_->value(1).toLongLong();
        sample.rateSecondsPerDay = query_->value(2).toDouble();
        sample.beatErrorMilliseconds = query_->value(3).toDouble();
        sample.amplitudeDegrees = query_->value(4).toDouble();
        sample.provisional = query_->record().count() > 5 && query_->value(5).toBool();
        return sample;
    }

    void append(const std::vector<
                    WatchAnalysis::TraceReduction::TimedTracePoint>& points)
    {
        for (const auto& point : points)
        {
            WatchMeasurementSample sample;
            sample.recordedAtUtc = QDateTime::fromMSecsSinceEpoch(
                point.recordedAtUtcMilliseconds, QTimeZone::UTC);
            sample.elapsedMilliseconds = point.elapsedMilliseconds;
            sample.provisional = point.provisional;
            sample.rateSecondsPerDay = point.values[0];
            sample.beatErrorMilliseconds = point.values[1];
            sample.amplitudeDegrees = point.values[2];
            ready_.push_back(sample);
        }
    }

    QSqlQuery* query_ = nullptr;
    UtcDecoder utcDecoder_;
    WatchAnalysis::TraceReduction::CenteredTraceSmoother smoother_;
    bool smoothingEnabled_ = false;
    bool queryFinished_ = false;
    bool smootherFinished_ = false;
    std::deque<WatchMeasurementSample> ready_;
};

QString customToleranceTableStatement()
{
    return QStringLiteral(
        "CREATE TABLE watch_custom_tolerances ("
        " watch_id INTEGER PRIMARY KEY,"
        " minimum_rate_s_per_day REAL NOT NULL,"
        " maximum_rate_s_per_day REAL NOT NULL,"
        " maximum_beat_error_ms REAL NOT NULL CHECK(maximum_beat_error_ms >= 0),"
        " minimum_horizontal_amplitude_deg REAL NOT NULL"
        "   CHECK(minimum_horizontal_amplitude_deg >= 0),"
        " maximum_horizontal_amplitude_deg REAL NOT NULL"
        "   CHECK(maximum_horizontal_amplitude_deg <= 360),"
        " minimum_vertical_amplitude_deg REAL NOT NULL"
        "   CHECK(minimum_vertical_amplitude_deg >= 0),"
        " maximum_vertical_amplitude_deg REAL NOT NULL"
        "   CHECK(maximum_vertical_amplitude_deg <= 360),"
        " updated_utc TEXT NOT NULL,"
        " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE,"
        " CHECK(minimum_rate_s_per_day < maximum_rate_s_per_day),"
        " CHECK(minimum_horizontal_amplitude_deg < maximum_horizontal_amplitude_deg),"
        " CHECK(minimum_vertical_amplitude_deg < maximum_vertical_amplitude_deg)"
        ")");
}

QString queryError(const QString& context, const QSqlQuery& query)
{
    return QStringLiteral("%1: %2").arg(context, query.lastError().text());
}

bool executeStatement(QSqlDatabase& database,
                      const QString& statement,
                      const QString& context,
                      QString* errorMessage)
{
    QSqlQuery query(database);
    if (query.exec(statement))
        return true;

    if (errorMessage)
        *errorMessage = queryError(context, query);
    return false;
}

QDateTime dateTimeFromDatabaseValue(const QVariant& value)
{
    const QString text = value.toString();
    if (text.isEmpty())
        return QDateTime();

    QDateTime result = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!result.isValid())
        result = QDateTime::fromString(text, Qt::ISODate);
    return result.toUTC();
}

bool isDuplicateIdentityError(const QSqlError& error)
{
    const QString text = error.text();
    return text.contains(QStringLiteral("UNIQUE constraint failed"), Qt::CaseInsensitive)
        && text.contains(QStringLiteral("watches.owner_id"), Qt::CaseInsensitive);
}

WatchRecord watchRecordFromQuery(const QSqlQuery& query)
{
    WatchRecord record;
    record.id = query.value(0).toLongLong();
    record.ownerId = query.value(1).toLongLong();
    record.ownerName = query.value(2).toString();
    record.recordDate = QDate::fromString(query.value(3).toString(), Qt::ISODate);
    record.brand = query.value(4).toString();
    record.series = query.value(5).toString();
    record.type = query.value(6).toString();
    record.caliber = query.value(7).toString();
    record.reference = query.value(8).toString();
    record.serialNumber = query.value(9).toString();
    record.notes = query.value(10).toString();
    record.createdUtc = dateTimeFromDatabaseValue(query.value(11));
    record.updatedUtc = dateTimeFromDatabaseValue(query.value(12));
    record.lastTestUtc = dateTimeFromDatabaseValue(query.value(13));

    if (!query.value(14).isNull())
    {
        WatchToleranceProfile profile;
        profile.watchType = WatchTolerances::customWatchType();
        profile.minimumRateSecondsPerDay = query.value(14).toDouble();
        profile.maximumRateSecondsPerDay = query.value(15).toDouble();
        profile.maximumBeatErrorMilliseconds = query.value(16).toDouble();
        profile.minimumHorizontalAmplitudeDegrees = query.value(17).toDouble();
        profile.maximumHorizontalAmplitudeDegrees = query.value(18).toDouble();
        profile.minimumVerticalAmplitudeDegrees = query.value(19).toDouble();
        profile.maximumVerticalAmplitudeDegrees = query.value(20).toDouble();
        profile.beatErrorMaximumIsExclusive = false;
        profile.valid = WatchTolerances::validateCustomProfile(profile, nullptr);
        record.customToleranceProfile = profile;
    }
    record.movementType = ChronoPulse::movementTypeFromStorageValue(query.value(21).toInt());
    return record;
}

WatchIsoTestSummary isoTestSummaryFromQuery(const QSqlQuery& query)
{
    WatchIsoTestSummary summary;
    summary.id = query.value(0).toLongLong();
    summary.watchId = query.value(1).toLongLong();
    summary.targetElapsedSeconds = query.value(2).toLongLong();
    summary.positionMode = query.value(3).toInt();
    summary.state = static_cast<Isochronism::TestState>(query.value(4).toInt());
    summary.startedUtc = dateTimeFromDatabaseValue(query.value(5));
    summary.phase1CompletedUtc = dateTimeFromDatabaseValue(query.value(6));
    summary.phase2StartedUtc = dateTimeFromDatabaseValue(query.value(7));
    summary.completedUtc = dateTimeFromDatabaseValue(query.value(8));
    summary.updatedUtc = dateTimeFromDatabaseValue(query.value(9));
    summary.applicationVersion = query.value(10).toString();
    summary.zeroHourPositionCount = query.value(11).toInt();
    summary.elapsedPositionCount = query.value(12).toInt();
    return summary;
}

bool validateConnectionIntegrity(const QSqlDatabase& database, QString* errorMessage)
{
    // Import is an infrequent, destructive operation, so use SQLite's full
    // integrity_check rather than quick_check.  The extra work is worthwhile
    // before a database is allowed to replace the user's active file.
    QSqlQuery integrityQuery(database);
    if (!integrityQuery.exec(QStringLiteral("PRAGMA integrity_check")))
    {
        if (errorMessage)
            *errorMessage = queryError(QStringLiteral("Unable to check SQLite database integrity"),
                                       integrityQuery);
        return false;
    }

    bool sawResult = false;
    while (integrityQuery.next())
    {
        sawResult = true;
        const QString result = integrityQuery.value(0).toString();
        if (result.compare(QStringLiteral("ok"), Qt::CaseInsensitive) != 0)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("SQLite integrity check failed: %1").arg(result);
            return false;
        }
    }
    if (!sawResult)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("SQLite integrity check returned no result.");
        return false;
    }

    // SQLite's integrity_check deliberately does not validate foreign-key
    // relationships, so reject orphaned watch/test/sample rows separately.
    QSqlQuery foreignKeyQuery(database);
    if (!foreignKeyQuery.exec(QStringLiteral("PRAGMA foreign_key_check")))
    {
        if (errorMessage)
            *errorMessage = queryError(QStringLiteral("Unable to check database relationships"),
                                       foreignKeyQuery);
        return false;
    }
    if (foreignKeyQuery.next())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The database contains invalid foreign-key relationships.");
        return false;
    }

    return true;
}

bool inspectChronoPulseSchema(const QSqlDatabase& database,
                              int* schemaVersion,
                              int* watchCount,
                              QString* errorMessage)
{
    QSqlQuery versionQuery(database);
    if (!versionQuery.exec(QStringLiteral("PRAGMA user_version")) || !versionQuery.next())
    {
        if (errorMessage)
            *errorMessage = queryError(QStringLiteral("Unable to read the database schema version"),
                                       versionQuery);
        return false;
    }

    const int version = versionQuery.value(0).toInt();
    if (!isSupportedSchemaVersion(version))
    {
        if (errorMessage)
        {
            if (version == 0)
            {
                *errorMessage = QStringLiteral(
                    "The selected SQLite file is not a recognized ChronoPulse database. "
                    "It does not contain a supported ChronoPulse schema version.");
            }
            else
            {
                *errorMessage = QStringLiteral(
                    "The selected database uses schema version %1. This ChronoPulse build "
                    "accepts version %2 and can migrate versions %3 through %4.")
                    .arg(version)
                    .arg(kSchemaVersion)
                    .arg(kOldestMigratableSchemaVersion)
                    .arg(kSchema50);
            }
        }
        return false;
    }

    QSet<QString> presentTables;
    QSqlQuery tableQuery(database);
    if (!tableQuery.exec(QStringLiteral(
            "SELECT name FROM sqlite_master WHERE type='table'")))
    {
        if (errorMessage)
            *errorMessage = queryError(QStringLiteral("Unable to inspect the database schema"),
                                       tableQuery);
        return false;
    }
    while (tableQuery.next())
        presentTables.insert(tableQuery.value(0).toString());

    QStringList requiredTables =
    {
        QStringLiteral("owners"),
        QStringLiteral("watches"),
        QStringLiteral("position_tests"),
        QStringLiteral("measurement_samples")
    };
    if (version >= kSchema45)
        requiredTables.append(QStringLiteral("watch_custom_tolerances"));
    if (version >= kSchema47)
    {
        requiredTables.append(QStringLiteral("tourbillon_runs"));
        requiredTables.append(QStringLiteral("tourbillon_samples"));
    }
    if (version >= kSchema49)
    {
        requiredTables.append(QStringLiteral("iso_tests"));
        requiredTables.append(QStringLiteral("iso_position_results"));
        requiredTables.append(QStringLiteral("iso_curve_samples"));
    }
    if (version >= 50)
    {
        requiredTables.append(QStringLiteral("power_reserve_runs"));
        requiredTables.append(QStringLiteral("power_reserve_points"));
        requiredTables.append(QStringLiteral("power_reserve_gaps"));
    }

    if (version >= 51)
    {
        requiredTables.append(QStringLiteral("measurement_provisional_samples"));
        requiredTables.append(QStringLiteral("power_reserve_display_gaps"));
    }

    for (const QString& tableName : requiredTables)
    {
        if (!presentTables.contains(tableName))
        {
            if (errorMessage)
            {
                *errorMessage = QStringLiteral(
                    "The selected schema-version-%1 database is incomplete; table '%2' is missing.")
                    .arg(version)
                    .arg(tableName);
            }
            return false;
        }
    }

    if (version >= kSchema46)
    {
        QSet<QString> columns;
        QSqlQuery columnQuery(database);
        if (!columnQuery.exec(QStringLiteral("PRAGMA table_info(position_tests)")))
        {
            if (errorMessage)
                *errorMessage = queryError(
                    QStringLiteral("Unable to inspect position-test metadata"),
                    columnQuery);
            return false;
        }
        while (columnQuery.next())
            columns.insert(columnQuery.value(1).toString());
        for (const auto& column : positionContextColumns())
        {
            if (!columns.contains(column.first))
            {
                if (errorMessage)
                {
                    *errorMessage = QStringLiteral(
                        "The schema-version-%1 database is incomplete; position_tests "
                        "column '%2' is missing.")
                        .arg(version)
                        .arg(column.first);
                }
                return false;
            }
        }
    }

    if (version >= kSchema47)
    {
        QSet<QString> watchColumns;
        QSqlQuery watchColumnQuery(database);
        if (!watchColumnQuery.exec(QStringLiteral("PRAGMA table_info(watches)")))
        {
            if (errorMessage)
                *errorMessage = queryError(QStringLiteral("Unable to inspect watch metadata"),
                                           watchColumnQuery);
            return false;
        }
        while (watchColumnQuery.next())
            watchColumns.insert(watchColumnQuery.value(1).toString());
        if (!watchColumns.contains(QStringLiteral("movement_type")))
        {
            if (errorMessage)
                *errorMessage = QStringLiteral(
                    "The schema-version-%1 database is incomplete; watches column "
                    "'movement_type' is missing.").arg(version);
            return false;
        }

        QSet<QString> tourbillonColumns;
        QSqlQuery tourbillonColumnQuery(database);
        if (!tourbillonColumnQuery.exec(QStringLiteral("PRAGMA table_info(tourbillon_runs)")))
        {
            if (errorMessage)
                *errorMessage = queryError(
                    QStringLiteral("Unable to inspect Tourbillon metadata"),
                    tourbillonColumnQuery);
            return false;
        }
        while (tourbillonColumnQuery.next())
            tourbillonColumns.insert(tourbillonColumnQuery.value(1).toString());
        if (!tourbillonColumns.contains(QStringLiteral("sample_rate_hz")))
        {
            if (errorMessage)
                *errorMessage = QStringLiteral(
                    "The schema-version-%1 database is incomplete; tourbillon_runs "
                    "column 'sample_rate_hz' is missing.").arg(version);
            return false;
        }

        if (version >= kSchema48)
        {
            for (const QString& column : tourbillonTimebaseColumns())
            {
                if (!tourbillonColumns.contains(column))
                {
                    if (errorMessage)
                        *errorMessage = QStringLiteral(
                            "The schema-version-%1 database is incomplete; tourbillon_runs "
                            "column '%2' is missing.").arg(version).arg(column);
                    return false;
                }
            }
        }
    }

    // Version 44 should not already contain the table introduced by the 44->45
    // migration.  Treat that combination as unknown rather than overwriting it.
    if (version == kOldestMigratableSchemaVersion
        && presentTables.contains(QStringLiteral("watch_custom_tolerances")))
    {
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "The schema-version-%1 database contains unexpected custom-tolerance storage. "
                "Import was stopped to avoid modifying an unknown schema.")
                .arg(version);
        }
        return false;
    }

    QSqlQuery countQuery(database);
    if (!countQuery.exec(QStringLiteral("SELECT COUNT(*) FROM watches")) || !countQuery.next())
    {
        if (errorMessage)
            *errorMessage = queryError(QStringLiteral("Unable to count watch records"), countQuery);
        return false;
    }

    if (version >= 51 && !WatchTraceStorage::validateSchema(database, errorMessage))
        return false;

    if (schemaVersion)
        *schemaVersion = version;
    if (watchCount)
        *watchCount = countQuery.value(0).toInt();
    return true;
}

bool validateTourbillonRunPayload(const WatchTourbillonRun& run,
                                  QString* errorMessage)
{
    const auto fail = [errorMessage](const QString& message)
    {
        if (errorMessage)
            *errorMessage = message;
        return false;
    };

    if (run.watchId <= 0)
        return fail(QStringLiteral("No active watch is available for the Tourbillon run."));
    if (!run.startedUtc.isValid() || !run.endedUtc.isValid()
        || run.endedUtc < run.startedUtc)
    {
        return fail(QStringLiteral("The Tourbillon run has an invalid measurement time range."));
    }
    if (!TourbillonPolar::isVerticalCardinalPosition(run.startPosition))
    {
        return fail(QStringLiteral(
            "Tourbillon Polar start position must be CU, CR, CD, or CL."));
    }
    if (!TourbillonPolar::isValidRotationDirectionStorageValue(run.rotationDirection))
        return fail(QStringLiteral("The Tourbillon rotation direction is invalid."));
    if (!TourbillonPolar::isSupportedRotationTime(run.rotationSeconds))
        return fail(QStringLiteral("The Tourbillon cage rotation time is unsupported."));
    if (!TourbillonPolar::isValidRotationCount(run.rotationSeconds, run.rotations))
    {
        return fail(QStringLiteral(
            "The Tourbillon rotation count exceeds the one-hour Polar measurement limit."));
    }
    if (!std::isfinite(run.binWidthDegrees) || run.binWidthDegrees < 1.0
        || run.binWidthDegrees > 45.0)
    {
        return fail(QStringLiteral("The Tourbillon angular bin width is invalid."));
    }
    const double binCount = 360.0 / run.binWidthDegrees;
    if (std::fabs(binCount - std::round(binCount)) > 1.0e-9)
        return fail(QStringLiteral("The Tourbillon angular bin width must divide 360 degrees exactly."));
    if (run.referenceBph <= 0 || run.referenceBeatIndex < 0)
        return fail(QStringLiteral("The Tourbillon run has no valid P000 beat reference."));
    if (!run.timebase.provenanceAvailable)
        return fail(QStringLiteral("New Tourbillon runs require explicit timebase provenance."));
    if (run.timebase.nominalSampleRateHz <= 0
        || !std::isfinite(run.timebase.effectiveSampleRateHz)
        || run.timebase.effectiveSampleRateHz <= 0.0)
    {
        return fail(QStringLiteral("The Tourbillon run has invalid timebase metadata."));
    }
    if (!std::isfinite(run.timebase.clockErrorPpm)
        || !std::isfinite(run.timebase.uncertaintyPpm)
        || run.timebase.uncertaintyPpm < 0.0)
    {
        return fail(QStringLiteral("The Tourbillon calibration provenance is invalid."));
    }
    if (!run.timebase.correctionApplied)
    {
        const bool claimsCalibration = !run.timebase.calibrationId.trimmed().isEmpty()
            || !run.timebase.calibrationMethod.trimmed().isEmpty()
            || !run.timebase.calibrationDateUtc.trimmed().isEmpty()
            || std::fabs(run.timebase.clockErrorPpm) > 1.0e-12
            || run.timebase.uncertaintyPpm > 0.0;
        const bool rateWasAltered = std::fabs(
            run.timebase.effectiveSampleRateHz
            - static_cast<double>(run.timebase.nominalSampleRateHz)) > 1.0e-9;
        if (claimsCalibration || rateWasAltered)
        {
            return fail(QStringLiteral(
                "Uncorrected Tourbillon runs cannot claim or apply calibration provenance."));
        }
    }
    if (run.samples.isEmpty())
        return fail(QStringLiteral("The Tourbillon run contains no measurements."));

    qint64 previousBeat = -1;
    for (const WatchTourbillonSample& sample : run.samples)
    {
        if (sample.completedBeatIndex < run.referenceBeatIndex
            || (previousBeat >= 0 && sample.completedBeatIndex <= previousBeat))
        {
            return fail(QStringLiteral(
                "Tourbillon samples must have strictly increasing beat indexes at or after P000."));
        }
        if (!std::isfinite(sample.angleDegrees)
            || sample.angleDegrees < 0.0 || sample.angleDegrees >= 360.0)
        {
            return fail(QStringLiteral("A Tourbillon sample has an invalid cage angle."));
        }
        if (sample.revolution < 1 || sample.revolution > run.rotations)
            return fail(QStringLiteral("A Tourbillon sample has an invalid revolution number."));
        if (!std::isfinite(sample.rateSecondsPerDay)
            || !std::isfinite(sample.beatErrorMilliseconds)
            || !std::isfinite(sample.amplitudeDegrees)
            || sample.beatErrorMilliseconds < 0.0
            || sample.amplitudeDegrees < 0.0)
        {
            return fail(QStringLiteral("A Tourbillon sample contains an invalid measurement value."));
        }
        previousBeat = sample.completedBeatIndex;
    }
    return true;
}
}

WatchDatabase::WatchDatabase()
    : mConnectionName(QStringLiteral("ChronoPulseWatchDatabase_%1")
                          .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))
{
}

WatchDatabase::~WatchDatabase()
{
    close();

    mDatabase = QSqlDatabase();
    QSqlDatabase::removeDatabase(mConnectionName);
}

bool WatchDatabase::open(const QString& databaseFilePath, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    const QFileInfo fileInfo(databaseFilePath);
    const QString absolutePath = fileInfo.absoluteFilePath();

    // Reusing the named Qt SQL connection is important for database import:
    // after the active file is safely closed and replaced, the same
    // WatchDatabase instance must be able to reopen the replacement file.
    if (mDatabase.isOpen())
    {
        if (QFileInfo(mDatabase.databaseName()).absoluteFilePath() == absolutePath)
            return true;
        close();
    }

    if (!QDir().mkpath(fileInfo.absolutePath()))
    {
        setError(errorMessage,
                 QStringLiteral("Unable to create database directory: %1")
                     .arg(fileInfo.absolutePath()));
        return false;
    }

    if (!mDatabase.isValid())
        mDatabase = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), mConnectionName);
    mDatabase.setDatabaseName(absolutePath);

    if (!mDatabase.open())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to open watch database: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery pragma(mDatabase);
    if (!pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON")))
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to enable SQLite foreign keys"), pragma));
        mDatabase.close();
        return false;
    }
    if (!pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000")))
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to set the SQLite busy timeout"), pragma));
        mDatabase.close();
        return false;
    }

    if (!createSchema(errorMessage)
        || !ensurePositionCaptureSchema(errorMessage)
        || !ensureApplicationSettingsSchema(errorMessage)
        || !recoverPowerReserveRuns(errorMessage))
    {
        mDatabase.close();
        return false;
    }

    mTraceReadAccess = std::make_shared<WatchTraceReadAccess>();
    mTraceReadAccess->token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    mDatabaseFilePath = absolutePath;
    return true;
}

void WatchDatabase::close()
{
    // Invalidate before waiting: active worker scans check this each page.
    auto access = mTraceReadAccess;
    if (access) access->valid.store(false);
    std::unique_lock<std::mutex> readerLock;
    if (access) readerLock = std::unique_lock<std::mutex>(access->mutex);
    if (mDatabase.isValid() && mDatabase.isOpen())
        mDatabase.close();
    mTraceReadAccess.reset();
}

bool WatchDatabase::isOpen() const
{
    return mDatabase.isOpen();
}

QString WatchDatabase::databaseFilePath() const
{
    return mDatabaseFilePath;
}

bool WatchDatabase::inspectImportCandidate(const QString& databaseFilePath,
                                           int* schemaVersion,
                                           int* watchCount,
                                           QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (schemaVersion)
        *schemaVersion = 0;
    if (watchCount)
        *watchCount = 0;

    const QFileInfo fileInfo(databaseFilePath);
    if (!fileInfo.exists() || !fileInfo.isFile() || fileInfo.size() <= 0)
    {
        setError(errorMessage,
                 QStringLiteral("The selected database file does not exist or is empty."));
        return false;
    }

    // Use a short-lived, read-only Qt SQL connection.  This is intentionally
    // separate from WatchDatabase::open(), whose normal job includes creating
    // a new schema for a brand-new ChronoPulse database.
    const QString connectionName = QStringLiteral("ChronoPulseImportInspection_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));

    bool valid = false;
    QString localError;
    {
        QSqlDatabase candidate = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                            connectionName);
        candidate.setDatabaseName(fileInfo.absoluteFilePath());
        candidate.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));

        if (!candidate.open())
        {
            localError = QStringLiteral("Unable to open the selected database read-only: %1")
                .arg(candidate.lastError().text());
        }
        else
        {
            valid = inspectChronoPulseSchema(candidate,
                                             schemaVersion,
                                             watchCount,
                                             &localError)
                && validateConnectionIntegrity(candidate, &localError);
            candidate.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);

    if (!valid)
        setError(errorMessage, localError);
    return valid;
}

bool WatchDatabase::exportSnapshot(const QString& destinationFilePath,
                                   QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    const QFileInfo destinationInfo(destinationFilePath);
    const QString destinationPath = destinationInfo.absoluteFilePath();
    if (destinationPath == QFileInfo(mDatabaseFilePath).absoluteFilePath())
    {
        setError(errorMessage,
                 QStringLiteral("The export destination cannot be the active watch database."));
        return false;
    }

    if (!QDir().mkpath(destinationInfo.absolutePath()))
    {
        setError(errorMessage,
                 QStringLiteral("Unable to create the export directory: %1")
                     .arg(destinationInfo.absolutePath()));
        return false;
    }

    // SQLite VACUUM INTO creates a compact, transactionally consistent copy
    // while the source database remains open.  The destination must not exist.
    if (QFile::exists(destinationPath) && !QFile::remove(destinationPath))
    {
        setError(errorMessage,
                 QStringLiteral("Unable to replace the existing export file: %1")
                     .arg(destinationPath));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral("VACUUM INTO :destination"));
    query.bindValue(QStringLiteral(":destination"), destinationPath);
    if (!query.exec())
    {
        QFile::remove(destinationPath);
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to create the database snapshot"), query));
        return false;
    }

    return true;
}

bool WatchDatabase::validateIntegrity(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    return validateConnectionIntegrity(mDatabase, errorMessage);
}


QString WatchDatabase::applicationSetting(const QString& key,
                                          const QString& defaultValue,
                                          QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return defaultValue;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT setting_value FROM app_settings WHERE setting_key = :key"));
    query.bindValue(QStringLiteral(":key"), key.trimmed());
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read application setting"), query));
        return defaultValue;
    }

    return query.next() ? query.value(0).toString() : defaultValue;
}

bool WatchDatabase::setApplicationSetting(const QString& key,
                                          const QString& value,
                                          QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    const QString cleanedKey = key.trimmed();
    if (cleanedKey.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Application setting key cannot be empty."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "INSERT INTO app_settings(setting_key, setting_value, updated_utc) "
        "VALUES(:key, :value, :updated) "
        "ON CONFLICT(setting_key) DO UPDATE SET "
        "setting_value = excluded.setting_value, "
        "updated_utc = excluded.updated_utc"));
    query.bindValue(QStringLiteral(":key"), cleanedKey);
    query.bindValue(QStringLiteral(":value"), value);
    query.bindValue(QStringLiteral(":updated"),
                    utcToDatabase(QDateTime::currentDateTimeUtc()));

    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to save application setting"), query));
        return false;
    }
    return true;
}

bool WatchDatabase::removeApplicationSetting(const QString& key,
                                             QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    const QString cleanedKey = key.trimmed();
    if (cleanedKey.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Application setting key cannot be empty."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "DELETE FROM app_settings WHERE setting_key = :key"));
    query.bindValue(QStringLiteral(":key"), cleanedKey);

    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to remove application setting"), query));
        return false;
    }
    return true;
}

bool WatchDatabase::createSchema(QString* errorMessage)
{
    QSqlQuery versionQuery(mDatabase);
    if (!versionQuery.exec(QStringLiteral("PRAGMA user_version")) || !versionQuery.next())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read the watch database schema version"),
                            versionQuery));
        return false;
    }

    int existingVersion = versionQuery.value(0).toInt();
    if (existingVersion == kOldestMigratableSchemaVersion)
    {
        if (!migrateSchema44To45(errorMessage))
            return false;
        existingVersion = kSchema45;
    }
    if (existingVersion == kSchema45)
    {
        if (!migrateSchema45To46(errorMessage))
            return false;
        existingVersion = kSchema46;
    }
    if (existingVersion == kSchema46)
    {
        if (!migrateSchema46To47(errorMessage))
            return false;
        existingVersion = kSchema47;
    }
    if (existingVersion == kSchema47)
    {
        if (!migrateSchema47To48(errorMessage))
            return false;
        existingVersion = kSchema48;
    }
    if (existingVersion == kSchema48)
    {
        if (!migrateSchema48To49(errorMessage))
            return false;
        existingVersion = kSchema49;
    }
    if (existingVersion == kSchema49)
    {
        if (!migrateSchema49To50(errorMessage))
            return false;
        existingVersion = kSchema50;
    }
    if (existingVersion == kSchema50)
    {
        if (!migrateSchema50To51(errorMessage))
            return false;
        existingVersion = kSchemaVersion;
    }

    if (existingVersion != 0 && existingVersion != kSchemaVersion)
    {
        setError(errorMessage,
                 QStringLiteral("This database uses schema version %1, but this ChronoPulse build "
                                "requires schema version %2. Schema versions %3 through %4 can be migrated.")
                     .arg(existingVersion)
                     .arg(kSchemaVersion)
                     .arg(kOldestMigratableSchemaVersion)
                     .arg(kSchema49));
        return false;
    }

    const QStringList requiredTables =
    {
        QStringLiteral("owners"),
        QStringLiteral("watches"),
        QStringLiteral("watch_custom_tolerances"),
        QStringLiteral("position_tests"),
        QStringLiteral("measurement_samples"),
        QStringLiteral("tourbillon_runs"),
        QStringLiteral("tourbillon_samples"),
        QStringLiteral("iso_tests"),
        QStringLiteral("iso_position_results"),
        QStringLiteral("iso_curve_samples"),
        QStringLiteral("power_reserve_runs"),
        QStringLiteral("power_reserve_points"),
        QStringLiteral("power_reserve_gaps"),
        QStringLiteral("measurement_provisional_samples"),
        QStringLiteral("power_reserve_display_gaps")
    };

    if (existingVersion == kSchemaVersion)
    {
        QSet<QString> presentTables;
        QSqlQuery tableQuery(mDatabase);
        if (!tableQuery.exec(QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type='table'")))
        {
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to inspect the watch database schema"),
                                tableQuery));
            return false;
        }
        while (tableQuery.next())
            presentTables.insert(tableQuery.value(0).toString());

        for (const QString& tableName : requiredTables)
        {
            if (!presentTables.contains(tableName))
            {
                setError(errorMessage,
                         QStringLiteral("The schema-version-%1 watch database is incomplete; "
                                        "table '%2' is missing.")
                             .arg(kSchemaVersion)
                             .arg(tableName));
                return false;
            }
        }

        QSet<QString> columns;
        QSqlQuery columnQuery(mDatabase);
        if (!columnQuery.exec(QStringLiteral("PRAGMA table_info(position_tests)")))
        {
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to inspect position-test metadata"),
                                columnQuery));
            return false;
        }
        while (columnQuery.next())
            columns.insert(columnQuery.value(1).toString());
        for (const auto& column : positionContextColumns())
        {
            if (!columns.contains(column.first))
            {
                setError(errorMessage,
                         QStringLiteral(
                             "The schema-version-%1 watch database is incomplete; "
                             "position_tests column '%2' is missing.")
                             .arg(kSchemaVersion)
                             .arg(column.first));
                return false;
            }
        }
        QSet<QString> watchColumns;
        QSqlQuery watchColumnQuery(mDatabase);
        if (!watchColumnQuery.exec(QStringLiteral("PRAGMA table_info(watches)")))
        {
            setError(errorMessage, queryError(QStringLiteral("Unable to inspect watch metadata"),
                                              watchColumnQuery));
            return false;
        }
        while (watchColumnQuery.next())
            watchColumns.insert(watchColumnQuery.value(1).toString());
        if (!watchColumns.contains(QStringLiteral("movement_type")))
        {
            setError(errorMessage, QStringLiteral("The schema-version-%1 watch database is incomplete; watches column 'movement_type' is missing.").arg(kSchemaVersion));
            return false;
        }

        QSet<QString> tourbillonColumns;
        QSqlQuery tourbillonColumnQuery(mDatabase);
        if (!tourbillonColumnQuery.exec(QStringLiteral("PRAGMA table_info(tourbillon_runs)")))
        {
            setError(errorMessage, queryError(QStringLiteral("Unable to inspect Tourbillon timebase metadata"),
                                              tourbillonColumnQuery));
            return false;
        }
        while (tourbillonColumnQuery.next())
            tourbillonColumns.insert(tourbillonColumnQuery.value(1).toString());
        for (const QString& column : tourbillonTimebaseColumns())
        {
            if (!tourbillonColumns.contains(column))
            {
                setError(errorMessage, QStringLiteral(
                    "The schema-version-%1 watch database is incomplete; tourbillon_runs column '%2' is missing.")
                    .arg(kSchemaVersion).arg(column));
                return false;
            }
        }
        return WatchTraceStorage::validateSchema(mDatabase, errorMessage);
    }

    QSqlQuery existingTablesQuery(mDatabase);
    if (!existingTablesQuery.exec(QStringLiteral(
            "SELECT COUNT(*) FROM sqlite_master "
            "WHERE type='table' AND name NOT LIKE 'sqlite_%'"))
        || !existingTablesQuery.next())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to inspect the new watch database"),
                            existingTablesQuery));
        return false;
    }

    if (existingTablesQuery.value(0).toInt() != 0)
    {
        setError(errorMessage,
                 QStringLiteral("The selected database contains an unversioned or unsupported "
                                "legacy schema. ChronoPulse cannot migrate it safely."));
        return false;
    }

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin watch schema creation: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QStringList statements =
    {
        QStringLiteral(
            "CREATE TABLE owners ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " name TEXT NOT NULL CHECK(length(trim(name)) > 0),"
            " normalized_name TEXT NOT NULL,"
            " created_utc TEXT NOT NULL,"
            " updated_utc TEXT NOT NULL"
            ")"),
        QStringLiteral(
            "CREATE TABLE watches ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " owner_id INTEGER NOT NULL,"
            " record_date TEXT NOT NULL CHECK(length(trim(record_date)) > 0),"
            " brand TEXT NOT NULL DEFAULT '',"
            " series TEXT NOT NULL DEFAULT '',"
            " watch_type TEXT NOT NULL DEFAULT '',"
            " caliber TEXT NOT NULL DEFAULT '',"
            " reference TEXT NOT NULL DEFAULT '',"
            " serial_number TEXT NOT NULL DEFAULT '',"
            " brand_key TEXT NOT NULL DEFAULT '',"
            " series_key TEXT NOT NULL DEFAULT '',"
            " watch_type_key TEXT NOT NULL DEFAULT '',"
            " caliber_key TEXT NOT NULL DEFAULT '',"
            " reference_key TEXT NOT NULL DEFAULT '',"
            " serial_number_key TEXT NOT NULL DEFAULT '',"
            " notes TEXT NOT NULL DEFAULT '',"
            " movement_type INTEGER NOT NULL DEFAULT 0 CHECK(movement_type IN (0,1)),"
            " created_utc TEXT NOT NULL,"
            " updated_utc TEXT NOT NULL,"
            " FOREIGN KEY(owner_id) REFERENCES owners(id) ON DELETE RESTRICT ON UPDATE RESTRICT,"
            " CHECK(brand_key <> '' OR series_key <> '' OR watch_type_key <> '' OR"
            "       caliber_key <> '' OR reference_key <> '' OR serial_number_key <> ''),"
            " UNIQUE(owner_id, brand_key, series_key, watch_type_key, caliber_key,"
            "        reference_key, serial_number_key)"
            ")"),
        customToleranceTableStatement(),
        QStringLiteral(
            "CREATE TABLE position_tests ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " watch_id INTEGER NOT NULL,"
            " position TEXT NOT NULL CHECK(length(trim(position)) > 0),"
            " started_utc TEXT NOT NULL,"
            " ended_utc TEXT NOT NULL,"
            " duration_ms INTEGER NOT NULL DEFAULT 0 CHECK(duration_ms >= 0),"
            " sample_count INTEGER NOT NULL DEFAULT 0 CHECK(sample_count >= 0),"
            " run_metadata_json TEXT NOT NULL DEFAULT '',"
            " quality_sample_count INTEGER NOT NULL DEFAULT 0,"
            " quality_rate_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_rate_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_sum REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_max REAL NOT NULL DEFAULT 0,"
            " quality_noise_max INTEGER NOT NULL DEFAULT 0,"
            " quality_rejected_max INTEGER NOT NULL DEFAULT 0,"
            " quality_window_min REAL NOT NULL DEFAULT 0,"
            " quality_window_max REAL NOT NULL DEFAULT 0,"
            " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE,"
            " UNIQUE(watch_id, position)"
            ")"),
        QStringLiteral(
            "CREATE TABLE measurement_samples ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " position_test_id INTEGER NOT NULL,"
            " recorded_utc TEXT NOT NULL,"
            " elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms >= 0),"
            " rate_s_per_day REAL NOT NULL,"
            " beat_error_ms REAL NOT NULL,"
            " amplitude_deg REAL NOT NULL,"
            " FOREIGN KEY(position_test_id) REFERENCES position_tests(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE TABLE tourbillon_runs ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " watch_id INTEGER NOT NULL,"
            " started_utc TEXT NOT NULL,"
            " ended_utc TEXT NOT NULL,"
            " completed_normally INTEGER NOT NULL DEFAULT 0,"
            " start_position TEXT NOT NULL,"
            " rotation_direction INTEGER NOT NULL,"
            " rotation_seconds INTEGER NOT NULL CHECK(rotation_seconds > 0),"
            " rotations INTEGER NOT NULL CHECK(rotations > 0),"
            " bin_width_deg REAL NOT NULL CHECK(bin_width_deg > 0),"
            " reference_bph INTEGER NOT NULL DEFAULT 0,"
            " reference_beat_index INTEGER NOT NULL DEFAULT -1,"
            " application_version TEXT NOT NULL DEFAULT '',"
            " input_mode TEXT NOT NULL DEFAULT '',"
            " input_device TEXT NOT NULL DEFAULT '',"
            " bph_mode TEXT NOT NULL DEFAULT '',"
            " lift_angle_deg INTEGER NOT NULL DEFAULT 0,"
            " integration_setting TEXT NOT NULL DEFAULT '',"
            // sample_rate_hz is retained as a rounded effective-rate legacy
            // field for schema-47 compatibility. The fields below are the
            // canonical, lossless timebase provenance for new runs.
            " sample_rate_hz INTEGER NOT NULL DEFAULT 0,"
            " timebase_provenance_available INTEGER NOT NULL DEFAULT 0 CHECK(timebase_provenance_available IN (0,1)),"
            " nominal_sample_rate_hz INTEGER NOT NULL DEFAULT 0,"
            " effective_sample_rate_hz REAL NOT NULL DEFAULT 0,"
            " timebase_correction_applied INTEGER NOT NULL DEFAULT 0 CHECK(timebase_correction_applied IN (0,1)),"
            " calibration_id TEXT NOT NULL DEFAULT '',"
            " clock_error_ppm REAL NOT NULL DEFAULT 0,"
            " uncertainty_ppm REAL NOT NULL DEFAULT 0,"
            " calibration_method TEXT NOT NULL DEFAULT '',"
            " calibration_date_utc TEXT NOT NULL DEFAULT '',"
            " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE TABLE tourbillon_samples ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " tourbillon_run_id INTEGER NOT NULL,"
            " completed_beat_index INTEGER NOT NULL,"
            " angle_deg REAL NOT NULL,"
            " revolution INTEGER NOT NULL CHECK(revolution >= 0),"
            " rate_s_per_day REAL NOT NULL,"
            " beat_error_ms REAL NOT NULL,"
            " amplitude_deg REAL NOT NULL,"
            " FOREIGN KEY(tourbillon_run_id) REFERENCES tourbillon_runs(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral("CREATE INDEX idx_owners_name ON owners(normalized_name, id)"),
        QStringLiteral("CREATE INDEX idx_watches_owner ON watches(owner_id)"),
        QStringLiteral("CREATE INDEX idx_watches_brand ON watches(brand_key)"),
        QStringLiteral("CREATE INDEX idx_watches_reference ON watches(reference_key)"),
        QStringLiteral("CREATE INDEX idx_watches_serial ON watches(serial_number_key)"),
        QStringLiteral("CREATE INDEX idx_position_tests_watch ON position_tests(watch_id)"),
        QStringLiteral("CREATE INDEX idx_samples_position_test_time "
                       "ON measurement_samples(position_test_id, elapsed_ms)"),
        QStringLiteral("CREATE INDEX idx_tourbillon_runs_watch_time "
                       "ON tourbillon_runs(watch_id, started_utc)"),
        QStringLiteral("CREATE INDEX idx_tourbillon_samples_run_angle "
                       "ON tourbillon_samples(tourbillon_run_id, angle_deg)")
    };
    statements.append(isoSchemaStatements());
    statements.append(PowerReserve::schemaStatements());
    statements.append(WatchTraceStorage::schemaStatements(false));
    statements.append(WatchTraceStorage::powerReserveStatements());

    for (const QString& statement : statements)
    {
        QString statementError;
        if (!executeStatement(mDatabase,
                              statement,
                              QStringLiteral("Unable to create the watch database schema"),
                              &statementError))
        {
            mDatabase.rollback();
            setError(errorMessage, statementError);
            return false;
        }
    }

    if (!executeStatement(mDatabase,
                          QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion),
                          QStringLiteral("Unable to set the watch database schema version"),
                          errorMessage))
    {
        mDatabase.rollback();
        return false;
    }

    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the watch database schema: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    return true;
}

bool WatchDatabase::migrateSchema44To45(QString* errorMessage)
{
    const QStringList requiredVersion44Tables =
    {
        QStringLiteral("owners"),
        QStringLiteral("watches"),
        QStringLiteral("position_tests"),
        QStringLiteral("measurement_samples")
    };

    QSet<QString> presentTables;
    QSqlQuery tableQuery(mDatabase);
    if (!tableQuery.exec(QStringLiteral(
            "SELECT name FROM sqlite_master WHERE type='table'")))
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to inspect the version-44 watch database"),
                            tableQuery));
        return false;
    }
    while (tableQuery.next())
        presentTables.insert(tableQuery.value(0).toString());

    for (const QString& tableName : requiredVersion44Tables)
    {
        if (!presentTables.contains(tableName))
        {
            setError(errorMessage,
                     QStringLiteral("The schema-version-44 watch database is incomplete; "
                                    "table '%1' is missing, so migration was not attempted.")
                         .arg(tableName));
            return false;
        }
    }
    if (presentTables.contains(QStringLiteral("watch_custom_tolerances")))
    {
        setError(errorMessage,
                 QStringLiteral("The schema-version-44 database already contains unexpected "
                                "custom-tolerance storage. Migration was stopped to avoid "
                                "overwriting an unknown schema."));
        return false;
    }

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the watch database migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QString migrationError;
    if (!executeStatement(mDatabase,
                          customToleranceTableStatement(),
                          QStringLiteral("Unable to create custom watch tolerance storage"),
                          &migrationError)
        || !executeStatement(mDatabase,
                             QStringLiteral("PRAGMA user_version = %1").arg(kSchema45),
                             QStringLiteral("Unable to update the watch database schema version"),
                             &migrationError))
    {
        mDatabase.rollback();
        setError(errorMessage, migrationError);
        return false;
    }

    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the schema 44-to-45 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema45To46(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the schema 45-to-46 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    for (const auto& column : positionContextColumns())
    {
        const QString statement = QStringLiteral("ALTER TABLE position_tests ADD COLUMN %1 %2")
            .arg(column.first, column.second);
        QString migrationError;
        if (!executeStatement(mDatabase,
                              statement,
                              QStringLiteral("Unable to add position-report metadata"),
                              &migrationError))
        {
            mDatabase.rollback();
            setError(errorMessage, migrationError);
            return false;
        }
    }

    if (!executeStatement(mDatabase,
                          QStringLiteral("PRAGMA user_version = %1").arg(kSchema46),
                          QStringLiteral("Unable to update the watch database schema version"),
                          errorMessage))
    {
        mDatabase.rollback();
        return false;
    }

    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the schema 45-to-46 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema46To47(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the schema 46-to-47 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    const QStringList statements =
    {
        QStringLiteral("ALTER TABLE watches ADD COLUMN movement_type INTEGER NOT NULL DEFAULT 0 CHECK(movement_type IN (0,1))"),
        QStringLiteral(
            "CREATE TABLE tourbillon_runs ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " watch_id INTEGER NOT NULL,"
            " started_utc TEXT NOT NULL,"
            " ended_utc TEXT NOT NULL,"
            " completed_normally INTEGER NOT NULL DEFAULT 0,"
            " start_position TEXT NOT NULL,"
            " rotation_direction INTEGER NOT NULL,"
            " rotation_seconds INTEGER NOT NULL CHECK(rotation_seconds > 0),"
            " rotations INTEGER NOT NULL CHECK(rotations > 0),"
            " bin_width_deg REAL NOT NULL CHECK(bin_width_deg > 0),"
            " reference_bph INTEGER NOT NULL DEFAULT 0,"
            " reference_beat_index INTEGER NOT NULL DEFAULT -1,"
            " application_version TEXT NOT NULL DEFAULT '',"
            " input_mode TEXT NOT NULL DEFAULT '',"
            " input_device TEXT NOT NULL DEFAULT '',"
            " bph_mode TEXT NOT NULL DEFAULT '',"
            " lift_angle_deg INTEGER NOT NULL DEFAULT 0,"
            " integration_setting TEXT NOT NULL DEFAULT '',"
            " sample_rate_hz INTEGER NOT NULL DEFAULT 0,"
            " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE TABLE tourbillon_samples ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " tourbillon_run_id INTEGER NOT NULL,"
            " completed_beat_index INTEGER NOT NULL,"
            " angle_deg REAL NOT NULL,"
            " revolution INTEGER NOT NULL CHECK(revolution >= 0),"
            " rate_s_per_day REAL NOT NULL,"
            " beat_error_ms REAL NOT NULL,"
            " amplitude_deg REAL NOT NULL,"
            " FOREIGN KEY(tourbillon_run_id) REFERENCES tourbillon_runs(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral("CREATE INDEX idx_tourbillon_runs_watch_time ON tourbillon_runs(watch_id, started_utc)"),
        QStringLiteral("CREATE INDEX idx_tourbillon_samples_run_angle ON tourbillon_samples(tourbillon_run_id, angle_deg)")
    };

    for (const QString& statement : statements)
    {
        QString migrationError;
        if (!executeStatement(mDatabase, statement,
                              QStringLiteral("Unable to add Tourbillon persistence"),
                              &migrationError))
        {
            mDatabase.rollback();
            setError(errorMessage, migrationError);
            return false;
        }
    }

    if (!executeStatement(mDatabase,
                          QStringLiteral("PRAGMA user_version = %1").arg(kSchema47),
                          QStringLiteral("Unable to update the watch database schema version"),
                          errorMessage))
    {
        mDatabase.rollback();
        return false;
    }
    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the schema 46-to-47 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema47To48(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the schema 47-to-48 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    const QStringList statements =
    {
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN timebase_provenance_available INTEGER NOT NULL DEFAULT 0 CHECK(timebase_provenance_available IN (0,1))"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN nominal_sample_rate_hz INTEGER NOT NULL DEFAULT 0"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN effective_sample_rate_hz REAL NOT NULL DEFAULT 0"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN timebase_correction_applied INTEGER NOT NULL DEFAULT 0 CHECK(timebase_correction_applied IN (0,1))"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN calibration_id TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN clock_error_ppm REAL NOT NULL DEFAULT 0"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN uncertainty_ppm REAL NOT NULL DEFAULT 0"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN calibration_method TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE tourbillon_runs ADD COLUMN calibration_date_utc TEXT NOT NULL DEFAULT ''"),
        // Schema-47 stored only the nominal integer sample_rate_hz. Preserve it
        // as nominal, but leave effective rate/provenance unavailable rather
        // than pretending that no correction was used.
        QStringLiteral("UPDATE tourbillon_runs SET nominal_sample_rate_hz=sample_rate_hz, effective_sample_rate_hz=0, timebase_provenance_available=0")
    };

    for (const QString& statement : statements)
    {
        QString migrationError;
        if (!executeStatement(mDatabase, statement,
                              QStringLiteral("Unable to add Tourbillon timebase provenance"),
                              &migrationError))
        {
            mDatabase.rollback();
            setError(errorMessage, migrationError);
            return false;
        }
    }

    if (!executeStatement(mDatabase,
                          QStringLiteral("PRAGMA user_version = %1").arg(kSchema48),
                          QStringLiteral("Unable to update the watch database schema version"),
                          errorMessage))
    {
        mDatabase.rollback();
        return false;
    }
    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the schema 47-to-48 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema48To49(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the schema 48-to-49 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    for (const QString& statement : isoSchemaStatements())
    {
        QString migrationError;
        if (!executeStatement(mDatabase, statement,
                              QStringLiteral("Unable to add Isochronism persistence"),
                              &migrationError))
        {
            mDatabase.rollback();
            setError(errorMessage, migrationError);
            return false;
        }
    }

    if (!executeStatement(mDatabase,
                          QStringLiteral("PRAGMA user_version = %1").arg(kSchema49),
                          QStringLiteral("Unable to update the watch database schema version"),
                          errorMessage))
    {
        mDatabase.rollback();
        return false;
    }
    if (!mDatabase.commit())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to commit the schema 48-to-49 migration: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema49To50(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage, mDatabase.lastError().text());
        return false;
    }
    for (const auto& statement : PowerReserve::schemaStatements())
    {
        if (!executeStatement(mDatabase, statement, QStringLiteral("Unable to add Power Reserve history"), errorMessage))
        {
            mDatabase.rollback();
            return false;
        }
    }
    if (!executeStatement(mDatabase, QStringLiteral("PRAGMA user_version=50"),
                          QStringLiteral("Unable to update schema version"), errorMessage)
        || !mDatabase.commit())
    {
        if (errorMessage && errorMessage->isEmpty()) *errorMessage = mDatabase.lastError().text();
        mDatabase.rollback();
        return false;
    }
    return true;
}

bool WatchDatabase::migrateSchema50To51(QString* errorMessage)
{
    if (!mDatabase.transaction())
    {
        setError(errorMessage, mDatabase.lastError().text());
        return false;
    }
    QStringList statements = WatchTraceStorage::schemaStatements(false);
    statements.append(WatchTraceStorage::powerReserveStatements());
    statements.append(QStringLiteral("PRAGMA user_version=51"));
    for (const auto& statement : statements)
    {
        if (!executeStatement(mDatabase, statement,
                QStringLiteral("Unable to add provisional trace history"), errorMessage))
        {
            mDatabase.rollback();
            return false;
        }
    }
    // SQLite permits a view to reference missing columns. Validate before
    // committing so an incomplete legacy file cannot be stamped as schema 51.
    if (!WatchTraceStorage::validateSchema(mDatabase, errorMessage))
    {
        mDatabase.rollback();
        return false;
    }
    if (!mDatabase.commit())
    {
        setError(errorMessage, mDatabase.lastError().text());
        mDatabase.rollback();
        return false;
    }
    return true;
}

bool WatchDatabase::ensurePositionCaptureSchema(QString* errorMessage)
{
    // Capture samples are staged separately from completed position tests.
    // This keeps memory bounded during long runs and leaves the previous good
    // test untouched until the replacement can be committed atomically.
    QStringList statements =
    {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS position_capture_sessions ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " watch_id INTEGER NOT NULL,"
            " position TEXT NOT NULL CHECK(length(trim(position)) > 0),"
            " started_utc TEXT NOT NULL,"
            " ended_utc TEXT NOT NULL DEFAULT '',"
            " duration_ms INTEGER NOT NULL DEFAULT 0 CHECK(duration_ms >= 0),"
            " created_utc TEXT NOT NULL,"
            " updated_utc TEXT NOT NULL,"
            " run_metadata_json TEXT NOT NULL DEFAULT '',"
            " quality_sample_count INTEGER NOT NULL DEFAULT 0,"
            " quality_rate_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_rate_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_sum REAL NOT NULL DEFAULT 0,"
            " quality_amplitude_sigma_max REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_sum REAL NOT NULL DEFAULT 0,"
            " quality_residual_rms_max REAL NOT NULL DEFAULT 0,"
            " quality_noise_max INTEGER NOT NULL DEFAULT 0,"
            " quality_rejected_max INTEGER NOT NULL DEFAULT 0,"
            " quality_window_min REAL NOT NULL DEFAULT 0,"
            " quality_window_max REAL NOT NULL DEFAULT 0,"
            " FOREIGN KEY(watch_id) REFERENCES watches(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS position_capture_samples ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " capture_id INTEGER NOT NULL,"
            " recorded_utc TEXT NOT NULL,"
            " elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms >= 0),"
            " rate_s_per_day REAL NOT NULL,"
            " beat_error_ms REAL NOT NULL,"
            " amplitude_deg REAL NOT NULL,"
            " FOREIGN KEY(capture_id) REFERENCES position_capture_sessions(id) ON DELETE CASCADE"
            ")"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_capture_samples_capture_time "
            "ON position_capture_samples(capture_id, elapsed_ms, id)"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_capture_sessions_watch "
            "ON position_capture_sessions(watch_id, id)")
    };

    statements.append(WatchTraceStorage::schemaStatements(true));

    for (const QString& statement : statements)
    {
        if (!executeStatement(mDatabase,
                              statement,
                              QStringLiteral("Unable to create position-capture staging schema"),
                              errorMessage))
        {
            return false;
        }
    }

    // Staging tables existed before schema 46 but are deliberately separate
    // from the core migration. Add only missing columns so pending captures
    // survive an application upgrade and can still be resumed safely.
    QSet<QString> existingColumns;
    QSqlQuery columnsQuery(mDatabase);
    if (!columnsQuery.exec(QStringLiteral("PRAGMA table_info(position_capture_sessions)")))
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to inspect position-capture metadata"),
                            columnsQuery));
        return false;
    }
    while (columnsQuery.next())
        existingColumns.insert(columnsQuery.value(1).toString());

    for (const auto& column : positionContextColumns())
    {
        if (existingColumns.contains(column.first))
            continue;
        if (!executeStatement(
                mDatabase,
                QStringLiteral("ALTER TABLE position_capture_sessions ADD COLUMN %1 %2")
                    .arg(column.first, column.second),
                QStringLiteral("Unable to upgrade position-capture metadata"),
                errorMessage))
        {
            return false;
        }
    }
    return true;
}


bool WatchDatabase::ensureApplicationSettingsSchema(QString* errorMessage)
{
    const QStringList statements =
    {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS app_settings ("
            " setting_key TEXT PRIMARY KEY,"
            " setting_value TEXT NOT NULL,"
            " updated_utc TEXT NOT NULL"
            ")")
    };

    for (const QString& statement : statements)
    {
        if (!executeStatement(mDatabase,
                              statement,
                              QStringLiteral("Unable to create application-settings schema"),
                              errorMessage))
        {
            return false;
        }
    }
    return true;
}

QVector<WatchRecord> WatchDatabase::searchWatches(const QString& searchText,
                                                  qint64 ownerIdFilter,
                                                  const QString& brandFilter,
                                                  QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchRecord> records;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return records;
    }

    QString sql = QStringLiteral(
        "SELECT w.id, w.owner_id, o.name, w.record_date, w.brand, w.series, w.watch_type,"
        " w.caliber, w.reference, w.serial_number, w.notes, w.created_utc, w.updated_utc,"
        " (SELECT MAX(test_time) FROM ("
        "   SELECT started_utc AS test_time FROM position_tests WHERE watch_id=w.id"
        "   UNION ALL SELECT started_utc AS test_time FROM tourbillon_runs WHERE watch_id=w.id"
        " )) AS last_test_utc,"
        " ct.minimum_rate_s_per_day, ct.maximum_rate_s_per_day,"
        " ct.maximum_beat_error_ms, ct.minimum_horizontal_amplitude_deg,"
        " ct.maximum_horizontal_amplitude_deg, ct.minimum_vertical_amplitude_deg,"
        " ct.maximum_vertical_amplitude_deg, w.movement_type"
        " FROM watches w"
        " INNER JOIN owners o ON o.id = w.owner_id"
        " LEFT JOIN watch_custom_tolerances ct ON ct.watch_id = w.id"
        " WHERE 1 = 1");

    const bool hasSearch = !searchText.trimmed().isEmpty();
    const bool hasOwner = ownerIdFilter > 0;
    const bool hasBrand = !brandFilter.trimmed().isEmpty();

    if (hasSearch)
    {
        sql += QStringLiteral(
            " AND (o.name LIKE :search OR w.brand LIKE :search OR"
            " w.series LIKE :search OR w.watch_type LIKE :search OR"
            " w.caliber LIKE :search OR w.reference LIKE :search OR"
            " w.serial_number LIKE :search)");
    }
    if (hasOwner)
        sql += QStringLiteral(" AND w.owner_id = :owner_id");
    if (hasBrand)
        sql += QStringLiteral(" AND w.brand_key = :brand_key");

    sql += QStringLiteral(
        " GROUP BY w.id"
        " ORDER BY COALESCE(last_test_utc, w.updated_utc) DESC,"
        " o.name COLLATE NOCASE, w.brand COLLATE NOCASE, w.id");

    QSqlQuery query(mDatabase);
    query.prepare(sql);
    if (hasSearch)
        query.bindValue(QStringLiteral(":search"),
                        QStringLiteral("%") + searchText.trimmed() + QStringLiteral("%"));
    if (hasOwner)
        query.bindValue(QStringLiteral(":owner_id"), ownerIdFilter);
    if (hasBrand)
        query.bindValue(QStringLiteral(":brand_key"), normalizedKey(brandFilter));

    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to search watch records"), query));
        return records;
    }

    while (query.next())
        records.push_back(watchRecordFromQuery(query));

    return records;
}

bool WatchDatabase::watchById(qint64 watchId,
                              WatchRecord* record,
                              QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    if (!record)
    {
        setError(errorMessage, QStringLiteral("No destination watch record was supplied."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT w.id, w.owner_id, o.name, w.record_date, w.brand, w.series, w.watch_type,"
        " w.caliber, w.reference, w.serial_number, w.notes, w.created_utc, w.updated_utc,"
        " (SELECT MAX(test_time) FROM ("
        "   SELECT started_utc AS test_time FROM position_tests WHERE watch_id=w.id"
        "   UNION ALL SELECT started_utc AS test_time FROM tourbillon_runs WHERE watch_id=w.id"
        " )),"
        " ct.minimum_rate_s_per_day, ct.maximum_rate_s_per_day,"
        " ct.maximum_beat_error_ms, ct.minimum_horizontal_amplitude_deg,"
        " ct.maximum_horizontal_amplitude_deg, ct.minimum_vertical_amplitude_deg,"
        " ct.maximum_vertical_amplitude_deg, w.movement_type"
        " FROM watches w"
        " INNER JOIN owners o ON o.id = w.owner_id"
        " LEFT JOIN watch_custom_tolerances ct ON ct.watch_id = w.id"
        " WHERE w.id = :id GROUP BY w.id"));
    query.bindValue(QStringLiteral(":id"), watchId);

    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to read watch record"), query));
        return false;
    }
    if (!query.next())
    {
        setError(errorMessage, QStringLiteral("Watch record %1 no longer exists.").arg(watchId));
        return false;
    }

    *record = watchRecordFromQuery(query);
    return true;
}

bool WatchDatabase::setWatchMovementType(qint64 watchId, ChronoPulse::MovementType movementType,
                                         QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (!mDatabase.isOpen() || watchId <= 0)
    {
        setError(errorMessage, QStringLiteral("No open watch record is available."));
        return false;
    }
    const int movementTypeValue =
        ChronoPulse::movementTypeStorageValue(movementType);
    if (!ChronoPulse::isValidMovementTypeStorageValue(movementTypeValue))
    {
        setError(errorMessage, QStringLiteral("The watch Movement Type is invalid."));
        return false;
    }
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "UPDATE watches "
        "SET movement_type=:movement_type, updated_utc=:updated "
        "WHERE id=:id"));
    query.bindValue(QStringLiteral(":movement_type"),
                    movementTypeValue);
    query.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    query.bindValue(QStringLiteral(":id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to save watch movement type"), query));
        return false;
    }
    return query.numRowsAffected() == 1;
}

qint64 WatchDatabase::saveWatch(const WatchRecord& record, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return -1;
    }
    if (!validateWatchRecord(record, errorMessage))
        return -1;

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the watch save transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return -1;
    }

    if (record.id > 0)
    {
        QSqlQuery existingWatch(mDatabase);
        existingWatch.prepare(QStringLiteral("SELECT 1 FROM watches WHERE id = :id"));
        existingWatch.bindValue(QStringLiteral(":id"), record.id);
        if (!existingWatch.exec() || !existingWatch.next())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     existingWatch.lastError().isValid()
                         ? queryError(QStringLiteral("Unable to verify the watch record"), existingWatch)
                         : QStringLiteral("Watch record %1 no longer exists.").arg(record.id));
            return -1;
        }
    }

    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    qint64 ownerId = record.ownerId;

    if (ownerId > 0)
    {
        QSqlQuery ownerQuery(mDatabase);
        ownerQuery.prepare(QStringLiteral("SELECT 1 FROM owners WHERE id = :owner_id"));
        ownerQuery.bindValue(QStringLiteral(":owner_id"), ownerId);
        if (!ownerQuery.exec() || !ownerQuery.next())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     ownerQuery.lastError().isValid()
                         ? queryError(QStringLiteral("Unable to verify the selected owner"), ownerQuery)
                         : QStringLiteral("The selected owner no longer exists."));
            return -1;
        }
    }
    else
    {
        QSqlQuery insertOwner(mDatabase);
        insertOwner.prepare(QStringLiteral(
            "INSERT INTO owners(name, normalized_name, created_utc, updated_utc)"
            " VALUES(:name, :normalized_name, :created, :updated)"));
        insertOwner.bindValue(QStringLiteral(":name"), cleanedText(record.ownerName));
        insertOwner.bindValue(QStringLiteral(":normalized_name"), normalizedKey(record.ownerName));
        insertOwner.bindValue(QStringLiteral(":created"), utcToDatabase(nowUtc));
        insertOwner.bindValue(QStringLiteral(":updated"), utcToDatabase(nowUtc));
        if (!insertOwner.exec())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to create the new owner"), insertOwner));
            return -1;
        }
        ownerId = insertOwner.lastInsertId().toLongLong();
    }

    QSqlQuery query(mDatabase);
    if (record.id > 0)
    {
        query.prepare(QStringLiteral(
            "UPDATE watches SET owner_id=:owner_id, record_date=:record_date, brand=:brand,"
            " series=:series, watch_type=:watch_type, caliber=:caliber, reference=:reference,"
            " serial_number=:serial, brand_key=:brand_key, series_key=:series_key,"
            " watch_type_key=:watch_type_key, caliber_key=:caliber_key,"
            " reference_key=:reference_key, serial_number_key=:serial_key,"
            " notes=:notes, movement_type=:movement_type, updated_utc=:updated WHERE id=:id"));
        query.bindValue(QStringLiteral(":id"), record.id);
    }
    else
    {
        query.prepare(QStringLiteral(
            "INSERT INTO watches(owner_id, record_date, brand, series, watch_type, caliber,"
            " reference, serial_number, brand_key, series_key, watch_type_key, caliber_key,"
            " reference_key, serial_number_key, notes, movement_type, created_utc, updated_utc)"
            " VALUES(:owner_id, :record_date, :brand, :series, :watch_type, :caliber,"
            " :reference, :serial, :brand_key, :series_key, :watch_type_key, :caliber_key,"
            " :reference_key, :serial_key, :notes, :movement_type, :created, :updated)"));
        query.bindValue(QStringLiteral(":created"), utcToDatabase(nowUtc));
    }

    const QString brand = cleanedIdentityText(record.brand);
    const QString series = cleanedIdentityText(record.series);
    const WatchToleranceProfile standardProfile =
        WatchTolerances::profileForWatchType(record.type);
    const QString type = WatchTolerances::isCustomWatchType(record.type)
        ? WatchTolerances::customWatchType()
        : (standardProfile.valid
               ? standardProfile.watchType
               : cleanedIdentityText(record.type));
    const QString caliber = cleanedIdentityText(record.caliber);
    const QString reference = cleanedIdentityText(record.reference);
    const QString serial = cleanedIdentityText(record.serialNumber);

    query.bindValue(QStringLiteral(":owner_id"), ownerId);
    query.bindValue(QStringLiteral(":record_date"), record.recordDate.toString(Qt::ISODate));
    query.bindValue(QStringLiteral(":brand"), brand);
    query.bindValue(QStringLiteral(":series"), series);
    query.bindValue(QStringLiteral(":watch_type"), type);
    query.bindValue(QStringLiteral(":caliber"), caliber);
    query.bindValue(QStringLiteral(":reference"), reference);
    query.bindValue(QStringLiteral(":serial"), serial);
    query.bindValue(QStringLiteral(":brand_key"), normalizedKey(brand));
    query.bindValue(QStringLiteral(":series_key"), normalizedKey(series));
    query.bindValue(QStringLiteral(":watch_type_key"), normalizedKey(type));
    query.bindValue(QStringLiteral(":caliber_key"), normalizedKey(caliber));
    query.bindValue(QStringLiteral(":reference_key"), normalizedKey(reference));
    query.bindValue(QStringLiteral(":serial_key"), normalizedKey(serial));
    // Optional text columns are NOT NULL in the schema. A default/null QString
    // must therefore be normalized to an empty string before binding.
    query.bindValue(QStringLiteral(":notes"), cleanedText(record.notes));
    query.bindValue(QStringLiteral(":movement_type"),
                    ChronoPulse::movementTypeStorageValue(record.movementType));
    query.bindValue(QStringLiteral(":updated"), utcToDatabase(nowUtc));

    if (!query.exec())
    {
        const QSqlError saveError = query.lastError();
        mDatabase.rollback();
        if (isDuplicateIdentityError(saveError))
        {
            setError(errorMessage,
                     QStringLiteral("A matching watch record already exists for this owner. "
                                    "Change at least one of Brand, Series, Type, Caliber, "
                                    "Reference, or Serial Number."));
        }
        else
        {
            setError(errorMessage,
                     QStringLiteral("Unable to save watch record: %1").arg(saveError.text()));
        }
        return -1;
    }

    const qint64 savedWatchId = record.id > 0
        ? record.id
        : query.lastInsertId().toLongLong();

    QSqlQuery toleranceQuery(mDatabase);
    if (WatchTolerances::isCustomWatchType(type))
    {
        const WatchToleranceProfile custom = WatchTolerances::resolvedProfile(
            type, record.customToleranceProfile);
        toleranceQuery.prepare(QStringLiteral(
            "INSERT INTO watch_custom_tolerances("
            " watch_id, minimum_rate_s_per_day, maximum_rate_s_per_day,"
            " maximum_beat_error_ms, minimum_horizontal_amplitude_deg,"
            " maximum_horizontal_amplitude_deg, minimum_vertical_amplitude_deg,"
            " maximum_vertical_amplitude_deg, updated_utc)"
            " VALUES(:watch_id, :minimum_rate, :maximum_rate, :maximum_beat_error,"
            " :minimum_horizontal, :maximum_horizontal, :minimum_vertical,"
            " :maximum_vertical, :updated)"
            " ON CONFLICT(watch_id) DO UPDATE SET"
            " minimum_rate_s_per_day=excluded.minimum_rate_s_per_day,"
            " maximum_rate_s_per_day=excluded.maximum_rate_s_per_day,"
            " maximum_beat_error_ms=excluded.maximum_beat_error_ms,"
            " minimum_horizontal_amplitude_deg=excluded.minimum_horizontal_amplitude_deg,"
            " maximum_horizontal_amplitude_deg=excluded.maximum_horizontal_amplitude_deg,"
            " minimum_vertical_amplitude_deg=excluded.minimum_vertical_amplitude_deg,"
            " maximum_vertical_amplitude_deg=excluded.maximum_vertical_amplitude_deg,"
            " updated_utc=excluded.updated_utc"));
        toleranceQuery.bindValue(QStringLiteral(":watch_id"), savedWatchId);
        toleranceQuery.bindValue(QStringLiteral(":minimum_rate"),
                                 custom.minimumRateSecondsPerDay);
        toleranceQuery.bindValue(QStringLiteral(":maximum_rate"),
                                 custom.maximumRateSecondsPerDay);
        toleranceQuery.bindValue(QStringLiteral(":maximum_beat_error"),
                                 custom.maximumBeatErrorMilliseconds);
        toleranceQuery.bindValue(QStringLiteral(":minimum_horizontal"),
                                 custom.minimumHorizontalAmplitudeDegrees);
        toleranceQuery.bindValue(QStringLiteral(":maximum_horizontal"),
                                 custom.maximumHorizontalAmplitudeDegrees);
        toleranceQuery.bindValue(QStringLiteral(":minimum_vertical"),
                                 custom.minimumVerticalAmplitudeDegrees);
        toleranceQuery.bindValue(QStringLiteral(":maximum_vertical"),
                                 custom.maximumVerticalAmplitudeDegrees);
        toleranceQuery.bindValue(QStringLiteral(":updated"), utcToDatabase(nowUtc));
    }
    else
    {
        // A record that is changed back to a standard type must not retain
        // hidden custom parameters that could be mistaken for active policy.
        toleranceQuery.prepare(QStringLiteral(
            "DELETE FROM watch_custom_tolerances WHERE watch_id=:watch_id"));
        toleranceQuery.bindValue(QStringLiteral(":watch_id"), savedWatchId);
    }

    if (!toleranceQuery.exec())
    {
        const QString toleranceError = toleranceQuery.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to save the watch tolerance profile: %1")
                     .arg(toleranceError));
        return -1;
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit the watch record: %1")
                     .arg(commitError));
        return -1;
    }

    return savedWatchId;
}

bool WatchDatabase::deleteWatch(qint64 watchId, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral("DELETE FROM watches WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to delete watch record"), query));
        return false;
    }
    if (query.numRowsAffected() == 0)
    {
        setError(errorMessage, QStringLiteral("The watch record no longer exists."));
        return false;
    }
    return true;
}

QVector<WatchOwner> WatchDatabase::owners(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchOwner> values;
    QSqlQuery query(mDatabase);
    if (!query.exec(QStringLiteral(
            "SELECT id, name, created_utc, updated_utc FROM owners"
            " ORDER BY normalized_name, id")))
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load owners"), query));
        return values;
    }

    while (query.next())
    {
        WatchOwner owner;
        owner.id = query.value(0).toLongLong();
        owner.name = query.value(1).toString();
        owner.createdUtc = utcFromDatabase(query.value(2));
        owner.updatedUtc = utcFromDatabase(query.value(3));
        values.push_back(owner);
    }
    return values;
}

QVector<WatchOwnerUsage> WatchDatabase::ownerUsage(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchOwnerUsage> values;
    QSqlQuery query(mDatabase);
    if (!query.exec(QStringLiteral(
            "SELECT o.id, o.name, o.created_utc, o.updated_utc, COUNT(w.id) "
            "FROM owners o LEFT JOIN watches w ON w.owner_id = o.id "
            "GROUP BY o.id ORDER BY o.normalized_name, o.id")))
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load owner usage"), query));
        return values;
    }

    while (query.next())
    {
        WatchOwnerUsage usage;
        usage.owner.id = query.value(0).toLongLong();
        usage.owner.name = query.value(1).toString();
        usage.owner.createdUtc = utcFromDatabase(query.value(2));
        usage.owner.updatedUtc = utcFromDatabase(query.value(3));
        usage.watchCount = query.value(4).toLongLong();
        values.push_back(usage);
    }
    return values;
}

bool WatchDatabase::renameOwner(qint64 ownerId,
                                const QString& newName,
                                QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    const QString name = cleanedText(newName);
    if (ownerId <= 0 || name.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Select an owner and enter a non-empty name."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "UPDATE owners SET name=:name, normalized_name=:normalized_name, updated_utc=:updated "
        "WHERE id=:id"));
    query.bindValue(QStringLiteral(":name"), name);
    query.bindValue(QStringLiteral(":normalized_name"), normalizedKey(name));
    query.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    query.bindValue(QStringLiteral(":id"), ownerId);
    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to rename owner"), query));
        return false;
    }
    if (query.numRowsAffected() == 0)
    {
        setError(errorMessage, QStringLiteral("The selected owner no longer exists."));
        return false;
    }
    return true;
}

bool WatchDatabase::deleteUnusedOwner(qint64 ownerId, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (ownerId <= 0)
    {
        setError(errorMessage, QStringLiteral("Select an owner to delete."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "DELETE FROM owners WHERE id=:id "
        "AND NOT EXISTS(SELECT 1 FROM watches WHERE owner_id=:id)"));
    query.bindValue(QStringLiteral(":id"), ownerId);
    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to delete owner"), query));
        return false;
    }
    if (query.numRowsAffected() > 0)
        return true;

    QSqlQuery check(mDatabase);
    check.prepare(QStringLiteral(
        "SELECT COUNT(*) FROM watches WHERE owner_id=:id"));
    check.bindValue(QStringLiteral(":id"), ownerId);
    if (!check.exec() || !check.next())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to verify owner usage"), check));
        return false;
    }
    if (check.value(0).toLongLong() > 0)
    {
        setError(errorMessage,
                 QStringLiteral("This owner still has watch records. Delete or reassign those records first."));
    }
    else
    {
        setError(errorMessage, QStringLiteral("The selected owner no longer exists."));
    }
    return false;
}

QStringList WatchDatabase::distinctBrands(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QStringList values;
    QSqlQuery query(mDatabase);
    if (!query.exec(QStringLiteral(
            "SELECT brand FROM watches WHERE brand_key <> ''"
            " GROUP BY brand_key ORDER BY brand_key")))
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load brands"), query));
        return values;
    }
    while (query.next())
        values.push_back(query.value(0).toString());
    return values;
}

QVector<WatchBrandUsage> WatchDatabase::brandUsage(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchBrandUsage> values;
    QSqlQuery query(mDatabase);
    if (!query.exec(QStringLiteral(
            "SELECT MIN(brand), COUNT(*) FROM watches WHERE brand_key <> '' "
            "GROUP BY brand_key ORDER BY brand_key")))
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load brand usage"), query));
        return values;
    }

    while (query.next())
    {
        WatchBrandUsage usage;
        usage.brand = query.value(0).toString();
        usage.watchCount = query.value(1).toLongLong();
        values.push_back(usage);
    }
    return values;
}

bool WatchDatabase::canClearBrand(const QString& brand,
                                  QString* blockedReason,
                                  QString* errorMessage) const
{
    if (blockedReason)
        blockedReason->clear();
    if (errorMessage)
        errorMessage->clear();

    const QString brandKey = normalizedKey(brand);
    if (brandKey.isEmpty())
    {
        if (blockedReason)
            *blockedReason = QStringLiteral("Select a brand to clear.");
        return false;
    }

    QSqlQuery usageQuery(mDatabase);
    usageQuery.prepare(QStringLiteral(
        "SELECT COUNT(*), "
        "SUM(CASE WHEN series_key='' AND watch_type_key='' AND caliber_key='' "
        "              AND reference_key='' AND serial_number_key='' "
        "         THEN 1 ELSE 0 END) "
        "FROM watches WHERE brand_key=:brand_key"));
    usageQuery.bindValue(QStringLiteral(":brand_key"), brandKey);
    if (!usageQuery.exec() || !usageQuery.next())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to verify whether the brand can be cleared"),
                            usageQuery));
        return false;
    }

    const qint64 watchCount = usageQuery.value(0).toLongLong();
    const qint64 brandOnlyCount = usageQuery.value(1).toLongLong();
    if (watchCount <= 0)
    {
        if (blockedReason)
            *blockedReason = QStringLiteral("The selected brand is no longer used by any watch record.");
        return false;
    }
    if (brandOnlyCount > 0)
    {
        if (blockedReason)
        {
            *blockedReason = QStringLiteral(
                "%1 watch record(s) use Brand as their only identifying field. "
                "Enter a Series, Type, Caliber, Reference, or Serial Number for those records first.")
                                 .arg(brandOnlyCount);
        }
        return false;
    }

    QSqlQuery conflictQuery(mDatabase);
    conflictQuery.prepare(QStringLiteral(
        "SELECT COUNT(*) FROM watches AS source "
        "WHERE source.brand_key=:brand_key AND EXISTS ("
        " SELECT 1 FROM watches AS existing "
        " WHERE existing.brand_key='' "
        "   AND existing.owner_id=source.owner_id "
        "   AND existing.series_key=source.series_key "
        "   AND existing.watch_type_key=source.watch_type_key "
        "   AND existing.caliber_key=source.caliber_key "
        "   AND existing.reference_key=source.reference_key "
        "   AND existing.serial_number_key=source.serial_number_key"
        ")"));
    conflictQuery.bindValue(QStringLiteral(":brand_key"), brandKey);
    if (!conflictQuery.exec() || !conflictQuery.next())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to check for brand-clear conflicts"),
                            conflictQuery));
        return false;
    }

    const qint64 conflictCount = conflictQuery.value(0).toLongLong();
    if (conflictCount > 0)
    {
        if (blockedReason)
        {
            *blockedReason = QStringLiteral(
                "Clearing this brand would duplicate %1 existing watch record(s) with a blank Brand. "
                "Resolve those records individually first.")
                                 .arg(conflictCount);
        }
        return false;
    }

    return true;
}

bool WatchDatabase::replaceBrand(const QString& currentBrand,
                                 const QString& replacementBrand,
                                 QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    const QString currentKey = normalizedKey(currentBrand);
    if (currentKey.isEmpty())
    {
        setError(errorMessage, QStringLiteral("Select a brand to change."));
        return false;
    }

    const QString replacement = cleanedIdentityText(replacementBrand);
    const QString replacementKey = normalizedKey(replacement);

    if (replacementKey.isEmpty())
    {
        QString blockedReason;
        QString checkError;
        if (!canClearBrand(currentBrand, &blockedReason, &checkError))
        {
            setError(errorMessage, checkError.isEmpty() ? blockedReason : checkError);
            return false;
        }
    }

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the brand update transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "UPDATE watches SET brand=:brand, brand_key=:brand_key, updated_utc=:updated "
        "WHERE brand_key=:current_key"));
    query.bindValue(QStringLiteral(":brand"), replacement);
    query.bindValue(QStringLiteral(":brand_key"), replacementKey);
    query.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    query.bindValue(QStringLiteral(":current_key"), currentKey);

    if (!query.exec())
    {
        const QSqlError updateError = query.lastError();
        mDatabase.rollback();
        if (isDuplicateIdentityError(updateError))
        {
            setError(errorMessage,
                     QStringLiteral("Changing this brand would create duplicate watch records for an owner. "
                                    "Change the conflicting watch records individually first."));
        }
        else
        {
            setError(errorMessage, queryError(QStringLiteral("Unable to update brand"), query));
        }
        return false;
    }
    if (query.numRowsAffected() == 0)
    {
        mDatabase.rollback();
        setError(errorMessage, QStringLiteral("The selected brand is no longer used by any watch record."));
        return false;
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit the brand update: %1").arg(commitError));
        return false;
    }
    return true;
}

QVector<WatchTourbillonRunSummary> WatchDatabase::tourbillonRunSummaries(
    qint64 watchId, QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    QVector<WatchTourbillonRunSummary> runs;
    if (!mDatabase.isOpen() || watchId <= 0)
        return runs;

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT r.id, r.watch_id, r.started_utc, r.ended_utc, r.completed_normally,"
        " r.start_position, r.rotation_direction, r.rotation_seconds, r.rotations,"
        " r.bin_width_deg, r.reference_bph, r.reference_beat_index,"
        " r.application_version, r.input_mode, r.input_device, r.bph_mode,"
        " r.lift_angle_deg, r.integration_setting,"
        " r.timebase_provenance_available, r.nominal_sample_rate_hz, r.effective_sample_rate_hz,"
        " r.timebase_correction_applied, r.calibration_id, r.clock_error_ppm,"
        " r.uncertainty_ppm, r.calibration_method, r.calibration_date_utc, COUNT(s.id)"
        " FROM tourbillon_runs r"
        " LEFT JOIN tourbillon_samples s ON s.tourbillon_run_id=r.id"
        " WHERE r.watch_id=:watch_id"
        " GROUP BY r.id"
        " ORDER BY r.started_utc ASC, r.id ASC"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read Tourbillon run history"), query));
        return {};
    }

    while (query.next())
    {
        WatchTourbillonRunSummary run;
        run.id = query.value(0).toLongLong();
        run.watchId = query.value(1).toLongLong();
        run.startedUtc = utcFromDatabase(query.value(2));
        run.endedUtc = utcFromDatabase(query.value(3));
        run.completedNormally = query.value(4).toInt() != 0;
        run.startPosition = query.value(5).toString();
        run.rotationDirection = query.value(6).toInt();
        run.rotationSeconds = query.value(7).toInt();
        run.rotations = query.value(8).toInt();
        run.binWidthDegrees = query.value(9).toDouble();
        run.referenceBph = query.value(10).toInt();
        run.referenceBeatIndex = query.value(11).toLongLong();
        run.applicationVersion = query.value(12).toString();
        run.inputMode = query.value(13).toString();
        run.inputDevice = query.value(14).toString();
        run.bphMode = query.value(15).toString();
        run.liftAngleDegrees = query.value(16).toInt();
        run.integrationSetting = query.value(17).toString();
        run.timebase.provenanceAvailable = query.value(18).toInt() != 0;
        run.timebase.nominalSampleRateHz = query.value(19).toInt();
        run.timebase.effectiveSampleRateHz = query.value(20).toDouble();
        run.timebase.correctionApplied = query.value(21).toInt() != 0;
        run.timebase.calibrationId = query.value(22).toString();
        run.timebase.clockErrorPpm = query.value(23).toDouble();
        run.timebase.uncertaintyPpm = query.value(24).toDouble();
        run.timebase.calibrationMethod = query.value(25).toString();
        run.timebase.calibrationDateUtc = query.value(26).toString();
        run.sampleCount = query.value(27).toLongLong();
        runs.push_back(std::move(run));
    }
    return runs;
}

bool WatchDatabase::tourbillonRunById(qint64 watchId,
                                      qint64 runId,
                                      WatchTourbillonRun* run,
                                      QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    if (run)
        *run = WatchTourbillonRun{};
    if (!mDatabase.isOpen() || watchId <= 0 || runId <= 0 || !run)
    {
        setError(errorMessage, QStringLiteral("No valid Tourbillon run was selected."));
        return false;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT id, watch_id, started_utc, ended_utc, completed_normally, start_position,"
        " rotation_direction, rotation_seconds, rotations, bin_width_deg, reference_bph,"
        " reference_beat_index, application_version, input_mode, input_device, bph_mode,"
        " lift_angle_deg, integration_setting, timebase_provenance_available,"
        " nominal_sample_rate_hz, effective_sample_rate_hz, timebase_correction_applied, calibration_id,"
        " clock_error_ppm, uncertainty_ppm, calibration_method, calibration_date_utc"
        " FROM tourbillon_runs WHERE watch_id=:watch_id AND id=:run_id"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    query.bindValue(QStringLiteral(":run_id"), runId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read Tourbillon run"), query));
        return false;
    }
    if (!query.next())
    {
        setError(errorMessage, QStringLiteral("The selected Tourbillon run no longer exists."));
        return false;
    }

    WatchTourbillonRun loaded;
    loaded.id = query.value(0).toLongLong();
    loaded.watchId = query.value(1).toLongLong();
    loaded.startedUtc = utcFromDatabase(query.value(2));
    loaded.endedUtc = utcFromDatabase(query.value(3));
    loaded.completedNormally = query.value(4).toInt() != 0;
    loaded.startPosition = query.value(5).toString();
    loaded.rotationDirection = query.value(6).toInt();
    loaded.rotationSeconds = query.value(7).toInt();
    loaded.rotations = query.value(8).toInt();
    loaded.binWidthDegrees = query.value(9).toDouble();
    loaded.referenceBph = query.value(10).toInt();
    loaded.referenceBeatIndex = query.value(11).toLongLong();
    loaded.applicationVersion = query.value(12).toString();
    loaded.inputMode = query.value(13).toString();
    loaded.inputDevice = query.value(14).toString();
    loaded.bphMode = query.value(15).toString();
    loaded.liftAngleDegrees = query.value(16).toInt();
    loaded.integrationSetting = query.value(17).toString();
    loaded.timebase.provenanceAvailable = query.value(18).toInt() != 0;
    loaded.timebase.nominalSampleRateHz = query.value(19).toInt();
    loaded.timebase.effectiveSampleRateHz = query.value(20).toDouble();
    loaded.timebase.correctionApplied = query.value(21).toInt() != 0;
    loaded.timebase.calibrationId = query.value(22).toString();
    loaded.timebase.clockErrorPpm = query.value(23).toDouble();
    loaded.timebase.uncertaintyPpm = query.value(24).toDouble();
    loaded.timebase.calibrationMethod = query.value(25).toString();
    loaded.timebase.calibrationDateUtc = query.value(26).toString();

    QSqlQuery samplesQuery(mDatabase);
    samplesQuery.prepare(QStringLiteral(
        "SELECT completed_beat_index, angle_deg, revolution, rate_s_per_day,"
        " beat_error_ms, amplitude_deg FROM tourbillon_samples"
        " WHERE tourbillon_run_id=:run_id ORDER BY id ASC"));
    samplesQuery.bindValue(QStringLiteral(":run_id"), loaded.id);
    if (!samplesQuery.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read Tourbillon samples"), samplesQuery));
        return false;
    }
    while (samplesQuery.next())
    {
        WatchTourbillonSample sample;
        sample.completedBeatIndex = samplesQuery.value(0).toLongLong();
        sample.angleDegrees = samplesQuery.value(1).toDouble();
        sample.revolution = samplesQuery.value(2).toInt();
        sample.rateSecondsPerDay = samplesQuery.value(3).toDouble();
        sample.beatErrorMilliseconds = samplesQuery.value(4).toDouble();
        sample.amplitudeDegrees = samplesQuery.value(5).toDouble();
        loaded.samples.push_back(sample);
    }

    *run = std::move(loaded);
    return true;
}

QVector<WatchTourbillonRun> WatchDatabase::tourbillonRunsByIds(
    qint64 watchId,
    const QVector<qint64>& runIds,
    QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    QVector<WatchTourbillonRun> result;
    if (runIds.isEmpty())
        return result;

    QSet<qint64> requested;
    for (const qint64 id : runIds)
    {
        if (id > 0)
            requested.insert(id);
    }
    if (requested.isEmpty())
        return result;

    QString summaryError;
    const QVector<WatchTourbillonRunSummary> summaries =
        tourbillonRunSummaries(watchId, &summaryError);
    if (!summaryError.isEmpty())
    {
        setError(errorMessage, summaryError);
        return {};
    }

    result.reserve(requested.size());
    for (const WatchTourbillonRunSummary& summary : summaries)
    {
        if (!requested.contains(summary.id))
            continue;
        WatchTourbillonRun run;
        QString loadError;
        if (!tourbillonRunById(watchId, summary.id, &run, &loadError))
        {
            setError(errorMessage, loadError);
            return {};
        }
        result.push_back(std::move(run));
    }
    return result;
}

QVector<WatchTourbillonRun> WatchDatabase::tourbillonRuns(
    qint64 watchId, QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    QString error;
    const QVector<WatchTourbillonRunSummary> summaries =
        tourbillonRunSummaries(watchId, &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, error);
        return {};
    }

    QVector<qint64> ids;
    ids.reserve(summaries.size());
    for (const WatchTourbillonRunSummary& summary : summaries)
        ids.push_back(summary.id);
    return tourbillonRunsByIds(watchId, ids, errorMessage);
}

bool WatchDatabase::hasTourbillonData(qint64 watchId, QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    if (!mDatabase.isOpen() || watchId <= 0)
        return false;
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral("SELECT 1 FROM tourbillon_runs WHERE watch_id=:watch_id AND EXISTS (SELECT 1 FROM tourbillon_samples s WHERE s.tourbillon_run_id=tourbillon_runs.id) LIMIT 1"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to check Tourbillon data"), query));
        return false;
    }
    return query.next();
}

qint64 WatchDatabase::createIsoTest(qint64 watchId,
                                    qint64 targetElapsedSeconds,
                                    const QString& applicationVersion,
                                    QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    constexpr qint64 kMinimumTargetSeconds = 60;
    constexpr qint64 kMaximumTargetSeconds = 365LL * 24LL * 60LL * 60LL;
    if (!mDatabase.isOpen() || watchId <= 0)
    {
        setError(errorMessage,
                 QStringLiteral("Open a saved Watch Record before creating an ISO test."));
        return -1;
    }
    if (targetElapsedSeconds < kMinimumTargetSeconds
        || targetElapsedSeconds > kMaximumTargetSeconds)
    {
        setError(errorMessage,
                 QStringLiteral("ISO elapsed time must be between one minute and 365 days."));
        return -1;
    }

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin the ISO test transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return -1;
    }

    QSqlQuery active(mDatabase);
    active.prepare(QStringLiteral(
        "SELECT 1 FROM iso_tests WHERE watch_id=:watch_id AND state IN (0,1,2) LIMIT 1"));
    active.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!active.exec() || active.next())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 active.lastError().isValid()
                     ? queryError(QStringLiteral("Unable to check active ISO tests"), active)
                     : QStringLiteral(
                           "This watch already has an unfinished ISO test. Load or abandon it before creating another."));
        return -1;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    QSqlQuery insert(mDatabase);
    insert.prepare(QStringLiteral(
        "INSERT INTO iso_tests(watch_id, target_elapsed_seconds, position_mode, state,"
        " started_utc, updated_utc, application_version)"
        " VALUES(:watch_id,:elapsed,6,0,:started,:updated,:version)"));
    insert.bindValue(QStringLiteral(":watch_id"), watchId);
    insert.bindValue(QStringLiteral(":elapsed"), targetElapsedSeconds);
    insert.bindValue(QStringLiteral(":started"), utcToDatabase(now));
    insert.bindValue(QStringLiteral(":updated"), utcToDatabase(now));
    insert.bindValue(QStringLiteral(":version"), cleanedText(applicationVersion));
    if (!insert.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to create the ISO test"), insert));
        return -1;
    }

    const qint64 id = insert.lastInsertId().toLongLong();
    if (id <= 0 || !mDatabase.commit())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit the new ISO test."));
        return -1;
    }
    return id;
}

QVector<WatchIsoTestSummary> WatchDatabase::isoTestSummaries(
    qint64 watchId, QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    QVector<WatchIsoTestSummary> result;
    if (!mDatabase.isOpen() || watchId <= 0)
        return result;

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT t.id,t.watch_id,t.target_elapsed_seconds,t.position_mode,t.state,"
        " t.started_utc,t.phase1_completed_utc,t.phase2_started_utc,t.completed_utc,"
        " t.updated_utc,t.application_version,"
        " SUM(CASE WHEN r.phase=0 THEN 1 ELSE 0 END),"
        " SUM(CASE WHEN r.phase=1 THEN 1 ELSE 0 END)"
        " FROM iso_tests t LEFT JOIN iso_position_results r ON r.iso_test_id=t.id"
        " WHERE t.watch_id=:watch_id GROUP BY t.id ORDER BY t.started_utc DESC,t.id DESC"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read ISO test history"), query));
        return {};
    }
    while (query.next())
        result.push_back(isoTestSummaryFromQuery(query));
    return result;
}

bool WatchDatabase::isoTestById(qint64 watchId, qint64 isoTestId,
                                WatchIsoTest* test,
                                QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    if (!test)
    {
        setError(errorMessage, QStringLiteral("No ISO test destination was supplied."));
        return false;
    }
    *test = WatchIsoTest();
    if (!mDatabase.isOpen() || watchId <= 0 || isoTestId <= 0)
    {
        setError(errorMessage, QStringLiteral("A valid saved ISO test is required."));
        return false;
    }

    QSqlQuery header(mDatabase);
    header.prepare(QStringLiteral(
        "SELECT t.id,t.watch_id,t.target_elapsed_seconds,t.position_mode,t.state,"
        " t.started_utc,t.phase1_completed_utc,t.phase2_started_utc,t.completed_utc,"
        " t.updated_utc,t.application_version,"
        " SUM(CASE WHEN r.phase=0 THEN 1 ELSE 0 END),"
        " SUM(CASE WHEN r.phase=1 THEN 1 ELSE 0 END)"
        " FROM iso_tests t LEFT JOIN iso_position_results r ON r.iso_test_id=t.id"
        " WHERE t.watch_id=:watch_id AND t.id=:test_id GROUP BY t.id"));
    header.bindValue(QStringLiteral(":watch_id"), watchId);
    header.bindValue(QStringLiteral(":test_id"), isoTestId);
    if (!header.exec() || !header.next())
    {
        setError(errorMessage,
                 header.lastError().isValid()
                     ? queryError(QStringLiteral("Unable to read the ISO test"), header)
                     : QStringLiteral("The selected ISO test no longer exists."));
        return false;
    }
    test->summary = isoTestSummaryFromQuery(header);

    QSqlQuery results(mDatabase);
    results.prepare(QStringLiteral(
        "SELECT phase,position,captured_utc,duration_ms,sample_count,"
        " average_rate_s_per_day,average_beat_error_ms,average_amplitude_deg"
        " FROM iso_position_results WHERE iso_test_id=:test_id"
        " ORDER BY phase,CASE position WHEN 'DU' THEN 0 WHEN 'DD' THEN 1"
        " WHEN 'CL' THEN 2 WHEN 'CD' THEN 3 WHEN 'CR' THEN 4 ELSE 5 END"));
    results.bindValue(QStringLiteral(":test_id"), isoTestId);
    if (!results.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read ISO position results"), results));
        return false;
    }
    while (results.next())
    {
        WatchIsoPositionResult value;
        value.phase = static_cast<Isochronism::Phase>(results.value(0).toInt());
        value.position = results.value(1).toString();
        value.capturedUtc = utcFromDatabase(results.value(2));
        value.durationMilliseconds = results.value(3).toLongLong();
        value.sampleCount = results.value(4).toLongLong();
        value.averageRateSecondsPerDay = results.value(5).toDouble();
        value.averageBeatErrorMilliseconds = results.value(6).toDouble();
        value.averageAmplitudeDegrees = results.value(7).toDouble();
        test->results.push_back(value);
    }

    QSqlQuery samples(mDatabase);
    samples.prepare(QStringLiteral(
        "SELECT phase,position,recorded_utc,rate_s_per_day,beat_error_ms,amplitude_deg"
        " FROM iso_curve_samples WHERE iso_test_id=:test_id ORDER BY id"));
    samples.bindValue(QStringLiteral(":test_id"), isoTestId);
    if (!samples.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to read ISO curve samples"), samples));
        return false;
    }
    while (samples.next())
    {
        WatchIsoCurveSample value;
        value.phase = static_cast<Isochronism::Phase>(samples.value(0).toInt());
        value.position = samples.value(1).toString();
        value.recordedAtUtc = utcFromDatabase(samples.value(2));
        value.rateSecondsPerDay = samples.value(3).toDouble();
        value.beatErrorMilliseconds = samples.value(4).toDouble();
        value.amplitudeDegrees = samples.value(5).toDouble();
        test->curveSamples.push_back(value);
    }
    return true;
}

bool WatchDatabase::abandonIsoTest(qint64 watchId, qint64 isoTestId,
                                   QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (!mDatabase.isOpen() || watchId <= 0 || isoTestId <= 0)
        return true;
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "UPDATE iso_tests SET state=4,updated_utc=:updated"
        " WHERE id=:test_id AND watch_id=:watch_id AND state IN (0,1,2)"));
    query.bindValue(QStringLiteral(":updated"),
                    utcToDatabase(QDateTime::currentDateTimeUtc()));
    query.bindValue(QStringLiteral(":test_id"), isoTestId);
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to abandon the ISO test"), query));
        return false;
    }
    return true;
}

bool WatchDatabase::deleteIsoTests(
    qint64 watchId,
    const QVector<qint64>& isoTestIds,
    int* deletedCount,
    QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (deletedCount) *deletedCount = 0;
    if (!mDatabase.isOpen() || watchId <= 0)
    {
        setError(errorMessage,
                 QStringLiteral("No active watch is available for ISO test deletion."));
        return false;
    }
    if (isoTestIds.isEmpty())
        return true;

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin ISO delete transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery deleteTest(mDatabase);
    deleteTest.prepare(QStringLiteral(
        "DELETE FROM iso_tests WHERE id=:test_id AND watch_id=:watch_id"));

    int removed = 0;
    QSet<qint64> processedIds;
    for (const qint64 isoTestId : isoTestIds)
    {
        if (isoTestId <= 0 || processedIds.contains(isoTestId))
            continue;
        processedIds.insert(isoTestId);

        deleteTest.bindValue(QStringLiteral(":test_id"), isoTestId);
        deleteTest.bindValue(QStringLiteral(":watch_id"), watchId);
        if (!deleteTest.exec())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to delete ISO test"),
                                deleteTest));
            return false;
        }
        removed += static_cast<int>(deleteTest.numRowsAffected());
    }

    if (removed > 0)
    {
        QSqlQuery updateWatch(mDatabase);
        updateWatch.prepare(QStringLiteral(
            "UPDATE watches SET updated_utc=:updated WHERE id=:watch_id"));
        updateWatch.bindValue(QStringLiteral(":updated"),
                              utcToDatabase(QDateTime::currentDateTimeUtc()));
        updateWatch.bindValue(QStringLiteral(":watch_id"), watchId);
        if (!updateWatch.exec())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(
                         QStringLiteral("Unable to update watch after ISO deletion"),
                         updateWatch));
            return false;
        }
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit ISO test deletion: %1")
                     .arg(commitError));
        return false;
    }

    if (deletedCount)
        *deletedCount = removed;
    return true;
}

bool WatchDatabase::hasIsoData(qint64 watchId, QString* errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    if (!mDatabase.isOpen() || watchId <= 0)
        return false;
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT 1 FROM iso_position_results r INNER JOIN iso_tests t ON t.id=r.iso_test_id"
        " WHERE t.watch_id=:watch_id LIMIT 1"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to check ISO data"), query));
        return false;
    }
    return query.next();
}

bool WatchDatabase::saveTourbillonRun(const WatchTourbillonRun& run,
                                       QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }
    if (!validateTourbillonRunPayload(run, errorMessage))
        return false;

    // Validate watch ownership before entering the write transaction so a stale
    // UI record produces a clear error rather than only a foreign-key failure.
    QSqlQuery watchQuery(mDatabase);
    watchQuery.prepare(QStringLiteral("SELECT 1 FROM watches WHERE id=:watch_id"));
    watchQuery.bindValue(QStringLiteral(":watch_id"), run.watchId);
    if (!watchQuery.exec() || !watchQuery.next())
    {
        setError(errorMessage, watchQuery.lastError().isValid()
            ? queryError(QStringLiteral("Unable to verify the Tourbillon watch record"), watchQuery)
            : QStringLiteral("The watch record for this Tourbillon run no longer exists."));
        return false;
    }
    if (!mDatabase.transaction())
    {
        setError(errorMessage, QStringLiteral("Unable to begin Tourbillon save transaction: %1").arg(mDatabase.lastError().text()));
        return false;
    }
    QSqlQuery insertRun(mDatabase);
    insertRun.prepare(QStringLiteral(
        "INSERT INTO tourbillon_runs(watch_id, started_utc, ended_utc, completed_normally,"
        " start_position, rotation_direction, rotation_seconds, rotations, bin_width_deg,"
        " reference_bph, reference_beat_index, application_version, input_mode, input_device,"
        " bph_mode, lift_angle_deg, integration_setting, sample_rate_hz,"
        " timebase_provenance_available, nominal_sample_rate_hz, effective_sample_rate_hz, timebase_correction_applied,"
        " calibration_id, clock_error_ppm, uncertainty_ppm, calibration_method, calibration_date_utc) VALUES("
        " :watch_id,:started,:ended,:completed,:start_position,:direction,:rotation_seconds,"
        " :rotations,:bin_width,:bph,:beat_index,:version,:input_mode,:input_device,:bph_mode,"
        " :lift_angle,:integration,:sample_rate,:provenance_available,:nominal_sample_rate,:effective_sample_rate,"
        " :correction_applied,:calibration_id,:clock_error_ppm,:uncertainty_ppm,"
        " :calibration_method,:calibration_date_utc)"));
    insertRun.bindValue(QStringLiteral(":watch_id"), run.watchId);
    insertRun.bindValue(QStringLiteral(":started"), utcToDatabase(run.startedUtc));
    insertRun.bindValue(QStringLiteral(":ended"), utcToDatabase(run.endedUtc));
    insertRun.bindValue(QStringLiteral(":completed"), run.completedNormally ? 1 : 0);
    insertRun.bindValue(QStringLiteral(":start_position"), run.startPosition.trimmed().toUpper());
    insertRun.bindValue(QStringLiteral(":direction"), run.rotationDirection);
    insertRun.bindValue(QStringLiteral(":rotation_seconds"), run.rotationSeconds);
    insertRun.bindValue(QStringLiteral(":rotations"), run.rotations);
    insertRun.bindValue(QStringLiteral(":bin_width"), run.binWidthDegrees);
    insertRun.bindValue(QStringLiteral(":bph"), run.referenceBph);
    insertRun.bindValue(QStringLiteral(":beat_index"), run.referenceBeatIndex);
    // The schema stores optional textual run context as NOT NULL empty
    // strings. Normalize default/null QString values at the database boundary
    // just as saveWatch() does for optional watch text.
    insertRun.bindValue(QStringLiteral(":version"), cleanedText(run.applicationVersion));
    insertRun.bindValue(QStringLiteral(":input_mode"), cleanedText(run.inputMode));
    insertRun.bindValue(QStringLiteral(":input_device"), cleanedText(run.inputDevice));
    insertRun.bindValue(QStringLiteral(":bph_mode"), cleanedText(run.bphMode));
    insertRun.bindValue(QStringLiteral(":lift_angle"), run.liftAngleDegrees);
    insertRun.bindValue(QStringLiteral(":integration"), cleanedText(run.integrationSetting));
    // Keep the schema-47 integer field populated for compatibility while the
    // schema-48 columns retain the exact effective rate and its provenance.
    insertRun.bindValue(QStringLiteral(":sample_rate"),
                        qRound(run.timebase.effectiveSampleRateHz));
    insertRun.bindValue(QStringLiteral(":provenance_available"),
                        run.timebase.provenanceAvailable ? 1 : 0);
    insertRun.bindValue(QStringLiteral(":nominal_sample_rate"),
                        run.timebase.nominalSampleRateHz);
    insertRun.bindValue(QStringLiteral(":effective_sample_rate"),
                        run.timebase.effectiveSampleRateHz);
    insertRun.bindValue(QStringLiteral(":correction_applied"),
                        run.timebase.correctionApplied ? 1 : 0);
    insertRun.bindValue(QStringLiteral(":calibration_id"),
                        cleanedText(run.timebase.calibrationId));
    insertRun.bindValue(QStringLiteral(":clock_error_ppm"),
                        run.timebase.clockErrorPpm);
    insertRun.bindValue(QStringLiteral(":uncertainty_ppm"),
                        run.timebase.uncertaintyPpm);
    insertRun.bindValue(QStringLiteral(":calibration_method"),
                        cleanedText(run.timebase.calibrationMethod));
    insertRun.bindValue(QStringLiteral(":calibration_date_utc"),
                        cleanedText(run.timebase.calibrationDateUtc));
    if (!insertRun.exec())
    {
        mDatabase.rollback();
        setError(errorMessage, queryError(QStringLiteral("Unable to save Tourbillon run"), insertRun));
        return false;
    }
    const qint64 runId = insertRun.lastInsertId().toLongLong();
    QSqlQuery insertSample(mDatabase);
    insertSample.prepare(QStringLiteral(
        "INSERT INTO tourbillon_samples(tourbillon_run_id, completed_beat_index, angle_deg,"
        " revolution, rate_s_per_day, beat_error_ms, amplitude_deg) VALUES("
        " :run_id,:beat_index,:angle,:revolution,:rate,:beat_error,:amplitude)"));
    for (const WatchTourbillonSample& sample : run.samples)
    {
        insertSample.bindValue(QStringLiteral(":run_id"), runId);
        insertSample.bindValue(QStringLiteral(":beat_index"), sample.completedBeatIndex);
        insertSample.bindValue(QStringLiteral(":angle"), sample.angleDegrees);
        insertSample.bindValue(QStringLiteral(":revolution"), sample.revolution);
        insertSample.bindValue(QStringLiteral(":rate"), sample.rateSecondsPerDay);
        insertSample.bindValue(QStringLiteral(":beat_error"), sample.beatErrorMilliseconds);
        insertSample.bindValue(QStringLiteral(":amplitude"), sample.amplitudeDegrees);
        if (!insertSample.exec())
        {
            mDatabase.rollback();
            setError(errorMessage, queryError(QStringLiteral("Unable to save Tourbillon samples"), insertSample));
            return false;
        }
    }
    QSqlQuery updateWatch(mDatabase);
    updateWatch.prepare(QStringLiteral("UPDATE watches SET updated_utc=:updated WHERE id=:watch_id"));
    updateWatch.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    updateWatch.bindValue(QStringLiteral(":watch_id"), run.watchId);
    if (!updateWatch.exec() || !mDatabase.commit())
    {
        mDatabase.rollback();
        setError(errorMessage, QStringLiteral("Unable to commit Tourbillon run."));
        return false;
    }
    return true;
}

bool WatchDatabase::deleteTourbillonRuns(
    qint64 watchId,
    const QVector<qint64>& runIds,
    int* deletedCount,
    QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (deletedCount) *deletedCount = 0;
    if (!mDatabase.isOpen() || watchId <= 0)
    {
        setError(errorMessage, QStringLiteral("No active watch is available for Tourbillon run deletion."));
        return false;
    }
    if (runIds.isEmpty())
        return true;

    if (!mDatabase.transaction())
    {
        setError(errorMessage, QStringLiteral(
            "Unable to begin Tourbillon delete transaction: %1")
            .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery deleteRun(mDatabase);
    deleteRun.prepare(QStringLiteral(
        "DELETE FROM tourbillon_runs WHERE id=:run_id AND watch_id=:watch_id"));

    int removed = 0;
    QSet<qint64> processedIds;
    for (const qint64 runId : runIds)
    {
        if (runId <= 0 || processedIds.contains(runId))
            continue;
        processedIds.insert(runId);

        deleteRun.bindValue(QStringLiteral(":run_id"), runId);
        deleteRun.bindValue(QStringLiteral(":watch_id"), watchId);
        if (!deleteRun.exec())
        {
            mDatabase.rollback();
            setError(errorMessage, queryError(
                QStringLiteral("Unable to delete Tourbillon run"), deleteRun));
            return false;
        }
        removed += static_cast<int>(deleteRun.numRowsAffected());
    }

    if (removed > 0)
    {
        QSqlQuery updateWatch(mDatabase);
        updateWatch.prepare(QStringLiteral(
            "UPDATE watches SET updated_utc=:updated WHERE id=:watch_id"));
        updateWatch.bindValue(QStringLiteral(":updated"),
                              utcToDatabase(QDateTime::currentDateTimeUtc()));
        updateWatch.bindValue(QStringLiteral(":watch_id"), watchId);
        if (!updateWatch.exec())
        {
            mDatabase.rollback();
            setError(errorMessage, queryError(
                QStringLiteral("Unable to update watch after Tourbillon deletion"),
                updateWatch));
            return false;
        }
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage, QStringLiteral(
            "Unable to commit Tourbillon run deletion: %1").arg(commitError));
        return false;
    }

    if (deletedCount)
        *deletedCount = removed;
    return true;
}

QVector<WatchPositionSummary> WatchDatabase::positionSummaries(
    qint64 watchId,
    QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchPositionSummary> summaries;
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT position, duration_ms, sample_count, started_utc"
        " FROM position_tests WHERE watch_id = :watch_id"
        " ORDER BY CASE position"
        " WHEN 'DU' THEN 1 WHEN 'DD' THEN 2 WHEN 'CL' THEN 3"
        " WHEN 'CD-' THEN 4 WHEN 'CD' THEN 5 WHEN 'CD+' THEN 6"
        " WHEN 'CR' THEN 7 WHEN 'CU+' THEN 8 WHEN 'CU' THEN 9"
        " WHEN 'CU-' THEN 10 ELSE 99 END"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);

    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load position summaries"), query));
        return summaries;
    }

    while (query.next())
    {
        WatchPositionSummary summary;
        summary.position = query.value(0).toString();
        summary.durationMilliseconds = query.value(1).toLongLong();
        summary.sampleCount = query.value(2).toLongLong();
        summary.lastTestUtc = utcFromDatabase(query.value(3));
        summaries.push_back(summary);
    }

    return summaries;
}

QVector<WatchMeasurementSample> WatchDatabase::measurementSamples(
    qint64 watchId,
    const QString& position,
    QString* errorMessage,
    int maximumSamples,
    WatchSampleLimitStrategy limitStrategy,
    qint64 smoothingWindowMilliseconds) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchMeasurementSample> samples;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return samples;
    }

    const QString cleanedPosition = cleanedText(position);
    qint64 sampleCount = 0;
    qint64 firstSampleId = 0;
    qint64 lastSampleId = 0;
    qint64 firstElapsedMilliseconds = 0;
    qint64 lastElapsedMilliseconds = 0;
    qint64 stride = 1;

    const bool traceReduction =
        limitStrategy == WatchSampleLimitStrategy::TraceEnvelope
        || smoothingWindowMilliseconds > 0;
    if (maximumSamples > 0 || traceReduction)
    {
        QSqlQuery boundsQuery(mDatabase);
        boundsQuery.prepare(QStringLiteral(
            "SELECT COUNT(ms.id), COALESCE(MIN(ms.id), 0),"
            " COALESCE(MAX(ms.id), 0), COALESCE(MIN(ms.elapsed_ms), 0),"
            " COALESCE(MAX(ms.elapsed_ms), 0)"
            " FROM measurement_samples ms"
            " INNER JOIN position_tests pt ON pt.id = ms.position_test_id"
            " WHERE pt.watch_id = :watch_id AND pt.position = :position"));
        boundsQuery.bindValue(QStringLiteral(":watch_id"), watchId);
        boundsQuery.bindValue(QStringLiteral(":position"), cleanedPosition);
        if (!boundsQuery.exec() || !boundsQuery.next())
        {
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to inspect measurement samples"),
                                boundsQuery));
            return samples;
        }

        sampleCount = boundsQuery.value(0).toLongLong();
        firstSampleId = boundsQuery.value(1).toLongLong();
        lastSampleId = boundsQuery.value(2).toLongLong();
        firstElapsedMilliseconds = boundsQuery.value(3).toLongLong();
        lastElapsedMilliseconds = boundsQuery.value(4).toLongLong();
        if (!traceReduction && maximumSamples > 0
            && sampleCount > maximumSamples)
        {
            stride = (sampleCount + maximumSamples - 1) / maximumSamples;
        }
    }

    QString sql = QStringLiteral(
        "SELECT ms.recorded_utc, ms.elapsed_ms, ms.rate_s_per_day,"
        " ms.beat_error_ms, ms.amplitude_deg"
        " FROM measurement_samples ms"
        " INNER JOIN position_tests pt ON pt.id = ms.position_test_id"
        " WHERE pt.watch_id = :watch_id AND pt.position = :position");
    if (!traceReduction && stride > 1)
    {
        sql += QStringLiteral(
            " AND (((ms.id - :first_id) % :stride) = 0 OR ms.id = :last_id)");
    }
    sql += QStringLiteral(" ORDER BY ms.elapsed_ms, ms.id");

    QSqlQuery query(mDatabase);
    query.setForwardOnly(traceReduction);
    query.prepare(sql);
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    query.bindValue(QStringLiteral(":position"), cleanedPosition);
    if (!traceReduction && stride > 1)
    {
        query.bindValue(QStringLiteral(":first_id"), firstSampleId);
        query.bindValue(QStringLiteral(":stride"), stride);
        query.bindValue(QStringLiteral(":last_id"), lastSampleId);
    }

    if (!query.exec())
    {
        setError(errorMessage, queryError(QStringLiteral("Unable to load measurement samples"), query));
        return samples;
    }

    if (!traceReduction)
    {
        while (query.next())
        {
            WatchMeasurementSample sample;
            sample.recordedAtUtc = utcFromDatabase(query.value(0));
            sample.elapsedMilliseconds = query.value(1).toLongLong();
            sample.rateSecondsPerDay = query.value(2).toDouble();
            sample.beatErrorMilliseconds = query.value(3).toDouble();
            sample.amplitudeDegrees = query.value(4).toDouble();
            samples.push_back(sample);
        }
        return samples;
    }

    // Smoothing must see chronological raw measurements. Applying it after a
    // SQL stride or display reduction would make the average depend on which
    // rows happened to survive decimation.
    MeasurementSampleQueryStream stream(
        &query,
        smoothingWindowMilliseconds,
        [](const QVariant& value) { return utcFromDatabase(value); });
    const auto nextSample = [&stream](WatchMeasurementSample* destination)
    {
        return stream.next(destination);
    };

    if (maximumSamples > 0 && sampleCount > maximumSamples)
    {
        const std::vector<WatchMeasurementSample> reduced =
            WatchAnalysis::TraceDecimation::collectExtremaPreservingSamples<3,
                WatchMeasurementSample>(
                    static_cast<long double>(firstElapsedMilliseconds),
                    static_cast<long double>(lastElapsedMilliseconds),
                    static_cast<std::size_t>(maximumSamples),
                    nextSample,
                    [](const WatchMeasurementSample& sample)
                    {
                        return sample.elapsedMilliseconds;
                    },
                    [](const WatchMeasurementSample& sample,
                       std::size_t metric)
                    {
                        if (metric == 0)
                            return sample.rateSecondsPerDay;
                        if (metric == 1)
                            return sample.beatErrorMilliseconds;
                        return sample.amplitudeDegrees;
                    });
        samples.reserve(static_cast<qsizetype>(reduced.size()));
        for (const WatchMeasurementSample& sample : reduced)
            samples.push_back(sample);
    }
    else
    {
        WatchMeasurementSample sample;
        while (nextSample(&sample))
            samples.push_back(sample);
    }
    return samples;
}

QVector<WatchPositionStatistics> WatchDatabase::positionStatistics(
    qint64 watchId,
    QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchPositionStatistics> statistics;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return statistics;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT pt.position, COUNT(ms.id), AVG(ms.rate_s_per_day),"
        " AVG(ms.beat_error_ms), AVG(ms.amplitude_deg)"
        " FROM position_tests pt"
        " INNER JOIN measurement_samples ms ON ms.position_test_id = pt.id"
        " WHERE pt.watch_id = :watch_id"
        " GROUP BY pt.id, pt.position"
        " ORDER BY CASE pt.position"
        " WHEN 'DU' THEN 1 WHEN 'DD' THEN 2 WHEN 'CL' THEN 3"
        " WHEN 'CD-' THEN 4 WHEN 'CD' THEN 5 WHEN 'CD+' THEN 6"
        " WHEN 'CR' THEN 7 WHEN 'CU+' THEN 8 WHEN 'CU' THEN 9"
        " WHEN 'CU-' THEN 10 ELSE 99 END"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);

    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to load position statistics"), query));
        return statistics;
    }

    while (query.next())
    {
        WatchPositionStatistics value;
        value.position = query.value(0).toString();
        value.sampleCount = query.value(1).toLongLong();
        value.averageRateSecondsPerDay = query.value(2).toDouble();
        value.averageBeatErrorMilliseconds = query.value(3).toDouble();
        value.averageAmplitudeDegrees = query.value(4).toDouble();
        statistics.push_back(value);
    }

    return statistics;
}

QVector<WatchPositionTestContext> WatchDatabase::positionTestContexts(
    qint64 watchId,
    QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchPositionTestContext> contexts;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return contexts;
    }

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT id, position, run_metadata_json, quality_sample_count,"
        " quality_rate_sigma_sum, quality_rate_sigma_max,"
        " quality_amplitude_sigma_sum, quality_amplitude_sigma_max,"
        " quality_residual_rms_sum, quality_residual_rms_max,"
        " quality_noise_max, quality_rejected_max,"
        " quality_window_min, quality_window_max"
        " FROM position_tests WHERE watch_id=:watch_id"
        " ORDER BY CASE position"
        " WHEN 'DU' THEN 1 WHEN 'DD' THEN 2 WHEN 'CL' THEN 3"
        " WHEN 'CD-' THEN 4 WHEN 'CD' THEN 5 WHEN 'CD+' THEN 6"
        " WHEN 'CR' THEN 7 WHEN 'CU+' THEN 8 WHEN 'CU' THEN 9"
        " WHEN 'CU-' THEN 10 ELSE 99 END"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to load position-test settings"), query));
        return contexts;
    }

    while (query.next())
    {
        WatchPositionTestContext context;
        context.positionTestId = query.value(0).toLongLong();
        context.position = query.value(1).toString();
        applyContextMetadata(query.value(2).toString(), &context);
        context.qualitySampleCount = query.value(3).toLongLong();
        if (context.qualitySampleCount > 0)
        {
            const double divisor = static_cast<double>(context.qualitySampleCount);
            context.averageRateSigmaSecondsPerDay = query.value(4).toDouble() / divisor;
            context.maximumRateSigmaSecondsPerDay = query.value(5).toDouble();
            context.averageAmplitudeSigmaDegrees = query.value(6).toDouble() / divisor;
            context.maximumAmplitudeSigmaDegrees = query.value(7).toDouble();
            context.averageResidualRmsMicroseconds = query.value(8).toDouble() / divisor;
            context.maximumResidualRmsMicroseconds = query.value(9).toDouble();
            context.maximumNoiseEventCount = query.value(10).toInt();
            context.maximumRejectedEventCount = query.value(11).toInt();
            context.minimumIntegrationWindowSeconds = query.value(12).toDouble();
            context.maximumIntegrationWindowSeconds = query.value(13).toDouble();
        }
        contexts.push_back(context);
    }
    return contexts;
}

QVector<WatchPositionTraceSample> WatchDatabase::allMeasurementSamples(
    qint64 watchId,
    QString* errorMessage,
    int maximumSamplesPerPosition,
    qint64 smoothingWindowMilliseconds,
    bool includeProvisional) const
{
    if (errorMessage)
        errorMessage->clear();

    QVector<WatchPositionTraceSample> samples;
    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return samples;
    }

    struct PositionTestInfo
    {
        qint64 id = -1;
        QString position;
        QDateTime startedUtc;
        qint64 durationMilliseconds = 0;
        qint64 sampleCount = 0;
        qint64 firstElapsedMilliseconds = 0;
        qint64 lastElapsedMilliseconds = 0;
    };

    QVector<PositionTestInfo> tests;
    QSqlQuery testQuery(mDatabase);
    const QString traceTable = includeProvisional ? QStringLiteral("measurement_trace_samples")
                                                    : QStringLiteral("measurement_samples");
    testQuery.prepare(QStringLiteral(
        "SELECT pt.id, pt.position, pt.started_utc, pt.duration_ms,"
        " COUNT(ms.id), COALESCE(MIN(ms.elapsed_ms), 0),"
        " COALESCE(MAX(ms.elapsed_ms), 0)"
        " FROM position_tests pt"
        " INNER JOIN %1 ms ON ms.position_test_id = pt.id"
        " WHERE pt.watch_id = :watch_id"
        " GROUP BY pt.id, pt.position, pt.started_utc, pt.duration_ms"
        " ORDER BY pt.started_utc, pt.id").arg(traceTable));
    testQuery.bindValue(QStringLiteral(":watch_id"), watchId);

    if (!testQuery.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to inspect total trace position tests"),
                            testQuery));
        return samples;
    }

    while (testQuery.next())
    {
        PositionTestInfo test;
        test.id = testQuery.value(0).toLongLong();
        test.position = testQuery.value(1).toString();
        test.startedUtc = utcFromDatabase(testQuery.value(2));
        test.durationMilliseconds = testQuery.value(3).toLongLong();
        test.sampleCount = testQuery.value(4).toLongLong();
        test.firstElapsedMilliseconds = testQuery.value(5).toLongLong();
        test.lastElapsedMilliseconds = testQuery.value(6).toLongLong();
        tests.push_back(test);
    }

    for (const PositionTestInfo& test : tests)
    {
        const QString sql = QStringLiteral(
            "SELECT recorded_utc, elapsed_ms, rate_s_per_day,"
            " beat_error_ms, amplitude_deg, %2"
            " FROM %1"
            " WHERE position_test_id = :position_test_id"
            " ORDER BY elapsed_ms, id").arg(traceTable, includeProvisional ? QStringLiteral("provisional") : QStringLiteral("0"));

        QSqlQuery sampleQuery(mDatabase);
        sampleQuery.setForwardOnly(true);
        sampleQuery.prepare(sql);
        sampleQuery.bindValue(QStringLiteral(":position_test_id"), test.id);

        if (!sampleQuery.exec())
        {
            samples.clear();
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to load total trace samples"),
                                sampleQuery));
            return samples;
        }

        MeasurementSampleQueryStream stream(
            &sampleQuery,
            smoothingWindowMilliseconds,
            [](const QVariant& value) { return utcFromDatabase(value); });
        std::vector<std::pair<qint64, qint64>> displayGaps;
        qint64 previousSourceTime = -1;
        const auto nextSample = [&](WatchMeasurementSample* destination)
        {
            if (!stream.next(destination)) return false;
            if (previousSourceTime >= 0 && destination->elapsedMilliseconds - previousSourceTime
                > WatchAnalysis::TraceHistory::gapMilliseconds)
                displayGaps.emplace_back(previousSourceTime, destination->elapsedMilliseconds);
            previousSourceTime = destination->elapsedMilliseconds;
            return true;
        };

        std::vector<WatchMeasurementSample> reduced;
        if (maximumSamplesPerPosition > 0
            && test.sampleCount > maximumSamplesPerPosition)
        {
            reduced = WatchAnalysis::TraceHistory::
                collectSegmentedSamples<3, WatchMeasurementSample>(
                    static_cast<long double>(test.firstElapsedMilliseconds),
                    static_cast<long double>(test.lastElapsedMilliseconds),
                    static_cast<std::size_t>(maximumSamplesPerPosition),
                    nextSample,
                    [](const WatchMeasurementSample& sample)
                    {
                        return sample.elapsedMilliseconds;
                    },
                    [](const WatchMeasurementSample& sample,
                       std::size_t metric)
                    {
                        if (metric == 0)
                            return sample.rateSecondsPerDay;
                        if (metric == 1)
                            return sample.beatErrorMilliseconds;
                        return sample.amplitudeDegrees;
                    });
        }
        else
        {
            WatchMeasurementSample sample;
            while (nextSample(&sample))
                reduced.push_back(sample);
        }

        samples.reserve(samples.size()
                        + static_cast<qsizetype>(reduced.size()));
        std::size_t gapIndex = 0;
        for (const WatchMeasurementSample& source : reduced)
        {
            WatchPositionTraceSample sample;
            sample.positionTestId = test.id;
            sample.position = test.position;
            sample.positionStartedUtc = test.startedUtc;
            sample.positionDurationMilliseconds = test.durationMilliseconds;
            sample.provisional = source.provisional;
            sample.recordedAtUtc = source.recordedAtUtc;
            sample.elapsedMilliseconds = source.elapsedMilliseconds;
            sample.rateSecondsPerDay = source.rateSecondsPerDay;
            sample.beatErrorMilliseconds = source.beatErrorMilliseconds;
            sample.amplitudeDegrees = source.amplitudeDegrees;
            const qint64 previousTime = samples.isEmpty() || samples.back().positionTestId != test.id
                ? -1 : samples.back().elapsedMilliseconds;
            while (gapIndex < displayGaps.size() && displayGaps[gapIndex].second <= previousTime) ++gapIndex;
            if (includeProvisional && previousTime >= 0 && gapIndex < displayGaps.size()
                && displayGaps[gapIndex].first < sample.elapsedMilliseconds
                && displayGaps[gapIndex].second > previousTime)
            {
                auto missing = sample;
                missing.elapsedMilliseconds = samples.back().elapsedMilliseconds
                    + (sample.elapsedMilliseconds - samples.back().elapsedMilliseconds) / 2;
                missing.rateSecondsPerDay = missing.beatErrorMilliseconds = missing.amplitudeDegrees
                    = std::numeric_limits<double>::quiet_NaN();
                samples.push_back(missing);
            }
            samples.push_back(sample);
        }
    }

    return samples;
}

qint64 WatchDatabase::beginPositionCapture(
    qint64 watchId,
    const QString& position,
    const QDateTime& startedUtc,
    const WatchPositionTestContext& context,
    QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    if (!mDatabase.isOpen())
    {
        setError(errorMessage, QStringLiteral("Watch database is not open."));
        return -1;
    }
    if (watchId <= 0 || cleanedText(position).isEmpty())
    {
        setError(errorMessage, QStringLiteral("A valid watch and watch position are required."));
        return -1;
    }

    const QString nowUtc = utcToDatabase(QDateTime::currentDateTimeUtc());
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "INSERT INTO position_capture_sessions("
        " watch_id, position, started_utc, ended_utc, duration_ms, created_utc, updated_utc,"
        " run_metadata_json)"
        " VALUES(:watch_id, :position, :started, '', 0, :created, :updated, :metadata)"));
    query.bindValue(QStringLiteral(":watch_id"), watchId);
    query.bindValue(QStringLiteral(":position"), cleanedText(position));
    query.bindValue(QStringLiteral(":started"), utcToDatabase(startedUtc));
    query.bindValue(QStringLiteral(":created"), nowUtc);
    query.bindValue(QStringLiteral(":updated"), nowUtc);
    query.bindValue(QStringLiteral(":metadata"), contextMetadataJson(context));

    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to start position capture"), query));
        return -1;
    }
    return query.lastInsertId().toLongLong();
}

bool WatchDatabase::appendPositionCaptureSamples(
    qint64 captureId,
    const QVector<WatchMeasurementSample>& samples,
    QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (samples.isEmpty())
        return true;
    if (!mDatabase.isOpen() || captureId <= 0)
    {
        setError(errorMessage, QStringLiteral("A valid staged position capture is required."));
        return false;
    }

    qint64 qualityCount = 0;
    double rateSigmaSum = 0.0;
    double rateSigmaMaximum = 0.0;
    double amplitudeSigmaSum = 0.0;
    double amplitudeSigmaMaximum = 0.0;
    double residualRmsSum = 0.0;
    double residualRmsMaximum = 0.0;
    int noiseMaximum = 0;
    int rejectedMaximum = 0;
    double windowMinimum = std::numeric_limits<double>::infinity();
    double windowMaximum = 0.0;

    for (const WatchMeasurementSample& sample : samples)
    {
        if (sample.provisional)
        {
            if (!std::isfinite(sample.rateSecondsPerDay)
                || !std::isfinite(sample.beatErrorMilliseconds) || sample.beatErrorMilliseconds < 0.0
                || !std::isfinite(sample.amplitudeDegrees) || sample.amplitudeDegrees <= 0.0)
            {
                setError(errorMessage, QStringLiteral("Invalid provisional trace reading."));
                return false;
            }
            continue;
        }
        const double rateSigma = std::isfinite(sample.rateSigmaSecondsPerDay)
            ? qMax(0.0, sample.rateSigmaSecondsPerDay) : 0.0;
        const double amplitudeSigma = std::isfinite(sample.amplitudeSigmaDegrees)
            ? qMax(0.0, sample.amplitudeSigmaDegrees) : 0.0;
        const double residualRms = std::isfinite(sample.residualRmsMicroseconds)
            ? qMax(0.0, sample.residualRmsMicroseconds) : 0.0;
        const double window = std::isfinite(sample.integrationWindowSeconds)
            ? qMax(0.0, sample.integrationWindowSeconds) : 0.0;

        ++qualityCount;
        rateSigmaSum += rateSigma;
        rateSigmaMaximum = qMax(rateSigmaMaximum, rateSigma);
        amplitudeSigmaSum += amplitudeSigma;
        amplitudeSigmaMaximum = qMax(amplitudeSigmaMaximum, amplitudeSigma);
        residualRmsSum += residualRms;
        residualRmsMaximum = qMax(residualRmsMaximum, residualRms);
        noiseMaximum = qMax(noiseMaximum, qMax(0, sample.noiseEventCount));
        rejectedMaximum = qMax(rejectedMaximum, qMax(0, sample.rejectedEventCount));
        if (window > 0.0)
        {
            windowMinimum = qMin(windowMinimum, window);
            windowMaximum = qMax(windowMaximum, window);
        }
    }
    if (!std::isfinite(windowMinimum))
        windowMinimum = 0.0;

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin sample batch transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery insert(mDatabase);
    insert.prepare(QStringLiteral(
        "INSERT INTO position_capture_samples("
        " capture_id, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg)"
        " VALUES(:capture_id, :recorded, :elapsed, :rate, :beat_error, :amplitude)"));

    QSqlQuery provisionalInsert(mDatabase);
    provisionalInsert.prepare(QStringLiteral(
        "INSERT INTO position_capture_provisional_samples("
        " capture_id,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg)"
        " VALUES(:capture_id,:recorded,:elapsed,:rate,:beat_error,:amplitude)"));
    for (const WatchMeasurementSample& sample : samples)
    {
        QSqlQuery& target = sample.provisional ? provisionalInsert : insert;
        target.bindValue(QStringLiteral(":capture_id"), captureId);
        target.bindValue(QStringLiteral(":recorded"), utcToDatabase(sample.recordedAtUtc));
        target.bindValue(QStringLiteral(":elapsed"), qMax<qint64>(0, sample.elapsedMilliseconds));
        target.bindValue(QStringLiteral(":rate"), sample.rateSecondsPerDay);
        target.bindValue(QStringLiteral(":beat_error"), sample.beatErrorMilliseconds);
        target.bindValue(QStringLiteral(":amplitude"), sample.amplitudeDegrees);
        if (!target.exec())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to stage measurement sample"), target));
            return false;
        }
    }

    QSqlQuery touch(mDatabase);
    touch.prepare(QStringLiteral(
        "UPDATE position_capture_sessions SET updated_utc=:updated,"
        " quality_sample_count=quality_sample_count+:quality_count,"
        " quality_rate_sigma_sum=quality_rate_sigma_sum+:rate_sigma_sum,"
        " quality_rate_sigma_max=MAX(quality_rate_sigma_max, :rate_sigma_max),"
        " quality_amplitude_sigma_sum=quality_amplitude_sigma_sum+:amplitude_sigma_sum,"
        " quality_amplitude_sigma_max=MAX(quality_amplitude_sigma_max, :amplitude_sigma_max),"
        " quality_residual_rms_sum=quality_residual_rms_sum+:residual_rms_sum,"
        " quality_residual_rms_max=MAX(quality_residual_rms_max, :residual_rms_max),"
        " quality_noise_max=MAX(quality_noise_max, :noise_max),"
        " quality_rejected_max=MAX(quality_rejected_max, :rejected_max),"
        " quality_window_min=CASE"
        "   WHEN :window_min <= 0 THEN quality_window_min"
        "   WHEN quality_window_min <= 0 THEN :window_min"
        "   ELSE MIN(quality_window_min, :window_min) END,"
        " quality_window_max=MAX(quality_window_max, :window_max)"
        " WHERE id=:capture_id"));
    touch.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    touch.bindValue(QStringLiteral(":capture_id"), captureId);
    touch.bindValue(QStringLiteral(":quality_count"), qualityCount);
    touch.bindValue(QStringLiteral(":rate_sigma_sum"), rateSigmaSum);
    touch.bindValue(QStringLiteral(":rate_sigma_max"), rateSigmaMaximum);
    touch.bindValue(QStringLiteral(":amplitude_sigma_sum"), amplitudeSigmaSum);
    touch.bindValue(QStringLiteral(":amplitude_sigma_max"), amplitudeSigmaMaximum);
    touch.bindValue(QStringLiteral(":residual_rms_sum"), residualRmsSum);
    touch.bindValue(QStringLiteral(":residual_rms_max"), residualRmsMaximum);
    touch.bindValue(QStringLiteral(":noise_max"), noiseMaximum);
    touch.bindValue(QStringLiteral(":rejected_max"), rejectedMaximum);
    touch.bindValue(QStringLiteral(":window_min"), windowMinimum);
    touch.bindValue(QStringLiteral(":window_max"), windowMaximum);
    if (!touch.exec() || touch.numRowsAffected() == 0)
    {
        mDatabase.rollback();
        setError(errorMessage,
                 touch.lastError().isValid()
                     ? queryError(QStringLiteral("Unable to update staged capture"), touch)
                     : QStringLiteral("The staged position capture no longer exists."));
        return false;
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit staged sample batch: %1").arg(commitError));
        return false;
    }
    return true;
}

bool WatchDatabase::invalidateIsoPositionCapture(
    qint64 captureId, const QString& reason, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!mDatabase.isOpen() || captureId <= 0 || reason.trimmed().isEmpty())
    {
        setError(errorMessage, QStringLiteral("A staged ISO capture and invalidation reason are required."));
        return false;
    }
    if (!mDatabase.transaction())
    {
        setError(errorMessage, mDatabase.lastError().text());
        return false;
    }
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT run_metadata_json FROM position_capture_sessions WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), captureId);
    if (!query.exec() || !query.next())
    {
        mDatabase.rollback();
        setError(errorMessage, QStringLiteral("Unable to read the staged ISO capture."));
        return false;
    }
    const QString metadata = query.value(0).toString();
    WatchPositionTestContext context;
    applyContextMetadata(metadata, &context);
    query.finish();
    if (context.isoTestId <= 0)
    {
        mDatabase.rollback();
        setError(errorMessage, QStringLiteral("Only an ISO capture can be invalidated."));
        return false;
    }
    // Keep unknown metadata fields and the original reason across retries.
    QJsonObject object = QJsonDocument::fromJson(metadata.toUtf8()).object();
    if (context.isoInvalidationReason.isEmpty())
        object.insert(QStringLiteral("isoInvalidationReason"), reason.trimmed());
    query.prepare(QStringLiteral(
        "UPDATE position_capture_sessions SET run_metadata_json=:metadata WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), captureId);
    query.bindValue(QStringLiteral(":metadata"), QString::fromUtf8(
        QJsonDocument(object).toJson(QJsonDocument::Compact)));
    if (!query.exec() || query.numRowsAffected() != 1)
    {
        mDatabase.rollback();
        setError(errorMessage, queryError(QStringLiteral("Unable to invalidate ISO capture"), query));
        return false;
    }
    if (!mDatabase.commit())
    {
        const QString error = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage, error);
        return false;
    }
    return true;
}

bool WatchDatabase::finalizePositionCapture(
    qint64 captureId,
    const QDateTime& endedUtc,
    qint64 durationMilliseconds,
    QString* errorMessage,
    WatchPositionCaptureFinalizeResult* finalizeResult)
{
    if (errorMessage)
        errorMessage->clear();
    if (finalizeResult)
        *finalizeResult = WatchPositionCaptureFinalizeResult{};
    if (!mDatabase.isOpen() || captureId <= 0)
    {
        setError(errorMessage, QStringLiteral("A valid staged position capture is required."));
        return false;
    }

    if (!mDatabase.transaction())
    {
        setError(errorMessage,
                 QStringLiteral("Unable to begin position finalization transaction: %1")
                     .arg(mDatabase.lastError().text()));
        return false;
    }

    QSqlQuery captureQuery(mDatabase);
    captureQuery.prepare(QStringLiteral(
        "SELECT pcs.watch_id, pcs.position, pcs.started_utc, COUNT(ps.id),"
        " pcs.run_metadata_json, pcs.quality_sample_count,"
        " pcs.quality_rate_sigma_sum, pcs.quality_rate_sigma_max,"
        " pcs.quality_amplitude_sigma_sum, pcs.quality_amplitude_sigma_max,"
        " pcs.quality_residual_rms_sum, pcs.quality_residual_rms_max,"
        " pcs.quality_noise_max, pcs.quality_rejected_max,"
        " pcs.quality_window_min, pcs.quality_window_max "
        "FROM position_capture_sessions pcs "
        "LEFT JOIN position_capture_samples ps ON ps.capture_id=pcs.id "
        "WHERE pcs.id=:capture_id GROUP BY pcs.id"));
    captureQuery.bindValue(QStringLiteral(":capture_id"), captureId);
    if (!captureQuery.exec() || !captureQuery.next())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 captureQuery.lastError().isValid()
                     ? queryError(QStringLiteral("Unable to read staged position capture"), captureQuery)
                     : QStringLiteral("The staged position capture no longer exists."));
        return false;
    }

    const qint64 watchId = captureQuery.value(0).toLongLong();
    const QString position = captureQuery.value(1).toString();
    const QString startedUtc = captureQuery.value(2).toString();
    const qint64 sampleCount = captureQuery.value(3).toLongLong();
    QSqlQuery provisionalCount(mDatabase);
    provisionalCount.prepare(QStringLiteral("SELECT COUNT(*) FROM position_capture_provisional_samples WHERE capture_id=?"));
    provisionalCount.addBindValue(captureId);
    if (!provisionalCount.exec() || !provisionalCount.next())
    {
        mDatabase.rollback();
        setError(errorMessage, queryError(QStringLiteral("Unable to inspect provisional capture"), provisionalCount));
        return false;
    }
    if (sampleCount <= 0 && provisionalCount.value(0).toLongLong() <= 0)
    {
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("No valid measurement samples were captured. Existing position data was not changed."));
        return false;
    }

    WatchPositionTestContext finalizedContext;
    applyContextMetadata(captureQuery.value(4).toString(), &finalizedContext);
    const bool isoCapture = finalizedContext.isoTestId > 0
        && Isochronism::isValidPhase(
            static_cast<Isochronism::Phase>(finalizedContext.isoPhase));
    qint64 isoTargetDurationMilliseconds = 0;
    WatchPositionCaptureFinalizeResult committedResult;

    if (isoCapture)
    {
        if (!Isochronism::isRequiredPosition(position.toStdString()))
        {
            mDatabase.rollback();
            setError(errorMessage,
                     QStringLiteral("The staged ISO capture has an unsupported position."));
            return false;
        }

        QSqlQuery isoState(mDatabase);
        isoState.prepare(QStringLiteral(
            "SELECT watch_id,state,target_elapsed_seconds FROM iso_tests"
            " WHERE id=:test_id"));
        isoState.bindValue(QStringLiteral(":test_id"), finalizedContext.isoTestId);
        if (!isoState.exec() || !isoState.next())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     isoState.lastError().isValid()
                         ? queryError(QStringLiteral("Unable to validate the ISO capture"), isoState)
                         : QStringLiteral("The ISO test for this staged capture no longer exists."));
            return false;
        }

        const Isochronism::TestState state =
            static_cast<Isochronism::TestState>(isoState.value(1).toInt());
        isoTargetDurationMilliseconds =
            isoState.value(2).toLongLong() * 1000LL;
        if (isoState.value(0).toLongLong() != watchId
            || state != Isochronism::TestState::Active
            || isoTargetDurationMilliseconds <= 0)
        {
            mDatabase.rollback();
            setError(errorMessage,
                     QStringLiteral(
                         "The continuous ISO test changed before this position capture could be saved."));
            return false;
        }
    }

    if (isoCapture)
    {
        // Re-evaluate continuity at the transaction boundary. The GUI can
        // update status between samples, but only the persisted accepted
        // timeline is authoritative for ISO endpoint promotion.
        QSqlQuery timelineQuery(mDatabase);
        timelineQuery.setForwardOnly(true);
        timelineQuery.prepare(QStringLiteral(
            "SELECT elapsed_ms FROM position_capture_samples"
            " WHERE capture_id=:capture_id ORDER BY elapsed_ms,id"));
        timelineQuery.bindValue(QStringLiteral(":capture_id"), captureId);
        if (!timelineQuery.exec())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(QStringLiteral(
                                    "Unable to validate the ISO sample timeline"),
                                timelineQuery));
            return false;
        }

        qint64 timelineSampleCount = 0;
        qint64 previousElapsedMilliseconds = -1;
        qint64 maximumGapMilliseconds = 0;
        while (timelineQuery.next())
        {
            const qint64 elapsedMilliseconds =
                timelineQuery.value(0).toLongLong();
            if (timelineSampleCount == 0)
            {
                committedResult.firstAcceptedElapsedMilliseconds =
                    elapsedMilliseconds;
            }
            else
            {
                const qint64 gap = elapsedMilliseconds - previousElapsedMilliseconds;
                maximumGapMilliseconds = qMax(maximumGapMilliseconds, gap);
                if (gap > Isochronism::kDiagnosticSampleGapMilliseconds)
                {
                    ++committedResult.acceptedSampleGapCount;
                    committedResult.acceptedSampleGapSpanMilliseconds += gap;
                }
            }
            previousElapsedMilliseconds = elapsedMilliseconds;
            committedResult.lastAcceptedElapsedMilliseconds =
                elapsedMilliseconds;
            ++timelineSampleCount;
        }
        committedResult.maximumAcceptedSampleGapMilliseconds =
            maximumGapMilliseconds;

        if (timelineQuery.lastError().isValid())
        {
            mDatabase.rollback();
            setError(errorMessage, queryError(QStringLiteral("Unable to read the ISO sample timeline"), timelineQuery));
            return false;
        }
        finalizedContext.isoAcceptedSampleGapCount = committedResult.acceptedSampleGapCount;
        finalizedContext.isoAcceptedSampleGapSpanMilliseconds = committedResult.acceptedSampleGapSpanMilliseconds;
        finalizedContext.isoMaximumAcceptedSampleGapMilliseconds = maximumGapMilliseconds;

        // Invalidation takes precedence over elapsed time and fresh endpoints.
        // The persisted marker also protects captures recovered after restart.
        if (!finalizedContext.isoInvalidationReason.isEmpty())
        {
            committedResult.isoPromotionStatus = WatchIsoCapturePromotionStatus::Invalidated;
        }
        else if (durationMilliseconds < isoTargetDurationMilliseconds)
        {
            committedResult.isoPromotionStatus =
                WatchIsoCapturePromotionStatus::TargetNotReached;
        }
        else
        {
            const Isochronism::CaptureTimelineAssessment assessment =
                Isochronism::assessCaptureTimeline(
                    committedResult.firstAcceptedElapsedMilliseconds,
                    committedResult.lastAcceptedElapsedMilliseconds,
                    committedResult.maximumAcceptedSampleGapMilliseconds,
                    timelineSampleCount,
                    isoTargetDurationMilliseconds);
            committedResult.isoPromotionStatus = assessment.accepted
                ? WatchIsoCapturePromotionStatus::Promoted
                : WatchIsoCapturePromotionStatus::ContinuityRejected;
        }
    }

    QSqlQuery updateCapture(mDatabase);
    updateCapture.prepare(QStringLiteral(
        "UPDATE position_capture_sessions SET ended_utc=:ended, duration_ms=:duration, "
        "updated_utc=:updated WHERE id=:capture_id"));
    updateCapture.bindValue(QStringLiteral(":ended"), utcToDatabase(endedUtc));
    updateCapture.bindValue(QStringLiteral(":duration"), qMax<qint64>(0, durationMilliseconds));
    updateCapture.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    updateCapture.bindValue(QStringLiteral(":capture_id"), captureId);
    if (!updateCapture.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to update staged capture metadata"), updateCapture));
        return false;
    }

    // The previous completed test is deleted only after the staged capture has
    // been validated.  Any later error rolls this whole transaction back.
    QSqlQuery deleteOld(mDatabase);
    deleteOld.prepare(QStringLiteral(
        "DELETE FROM position_tests WHERE watch_id=:watch_id AND position=:position"));
    deleteOld.bindValue(QStringLiteral(":watch_id"), watchId);
    deleteOld.bindValue(QStringLiteral(":position"), position);
    if (!deleteOld.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to replace old position data"), deleteOld));
        return false;
    }

    QSqlQuery insertTest(mDatabase);
    insertTest.prepare(QStringLiteral(
        "INSERT INTO position_tests("
        " watch_id, position, started_utc, ended_utc, duration_ms, sample_count,"
        " run_metadata_json, quality_sample_count,"
        " quality_rate_sigma_sum, quality_rate_sigma_max,"
        " quality_amplitude_sigma_sum, quality_amplitude_sigma_max,"
        " quality_residual_rms_sum, quality_residual_rms_max,"
        " quality_noise_max, quality_rejected_max,"
        " quality_window_min, quality_window_max)"
        " VALUES(:watch_id, :position, :started, :ended, :duration, :sample_count,"
        " :metadata, :quality_count, :rate_sigma_sum, :rate_sigma_max,"
        " :amplitude_sigma_sum, :amplitude_sigma_max,"
        " :residual_rms_sum, :residual_rms_max, :noise_max, :rejected_max,"
        " :window_min, :window_max)"));
    insertTest.bindValue(QStringLiteral(":watch_id"), watchId);
    insertTest.bindValue(QStringLiteral(":position"), position);
    insertTest.bindValue(QStringLiteral(":started"), startedUtc);
    insertTest.bindValue(QStringLiteral(":ended"), utcToDatabase(endedUtc));
    insertTest.bindValue(QStringLiteral(":duration"), qMax<qint64>(0, durationMilliseconds));
    insertTest.bindValue(QStringLiteral(":sample_count"), sampleCount);
    // Persist diagnostics with the ordinary trace, including rejected/early runs.
    // Non-ISO metadata is copied unchanged.
    insertTest.bindValue(QStringLiteral(":metadata"), isoCapture
        ? contextMetadataJson(finalizedContext) : captureQuery.value(4).toString());
    insertTest.bindValue(QStringLiteral(":quality_count"), captureQuery.value(5));
    insertTest.bindValue(QStringLiteral(":rate_sigma_sum"), captureQuery.value(6));
    insertTest.bindValue(QStringLiteral(":rate_sigma_max"), captureQuery.value(7));
    insertTest.bindValue(QStringLiteral(":amplitude_sigma_sum"), captureQuery.value(8));
    insertTest.bindValue(QStringLiteral(":amplitude_sigma_max"), captureQuery.value(9));
    insertTest.bindValue(QStringLiteral(":residual_rms_sum"), captureQuery.value(10));
    insertTest.bindValue(QStringLiteral(":residual_rms_max"), captureQuery.value(11));
    insertTest.bindValue(QStringLiteral(":noise_max"), captureQuery.value(12));
    insertTest.bindValue(QStringLiteral(":rejected_max"), captureQuery.value(13));
    insertTest.bindValue(QStringLiteral(":window_min"), captureQuery.value(14));
    insertTest.bindValue(QStringLiteral(":window_max"), captureQuery.value(15));
    if (!insertTest.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to save position test"), insertTest));
        return false;
    }

    const qint64 positionTestId = insertTest.lastInsertId().toLongLong();
    QSqlQuery copySamples(mDatabase);
    copySamples.prepare(QStringLiteral(
        "INSERT INTO measurement_samples("
        " position_test_id, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg) "
        "SELECT :position_test_id, recorded_utc, elapsed_ms, rate_s_per_day, beat_error_ms, amplitude_deg "
        "FROM position_capture_samples WHERE capture_id=:capture_id ORDER BY id"));
    copySamples.bindValue(QStringLiteral(":position_test_id"), positionTestId);
    copySamples.bindValue(QStringLiteral(":capture_id"), captureId);
    if (!copySamples.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to promote staged measurement samples"), copySamples));
        return false;
    }

    QSqlQuery copyProvisional(mDatabase);
    copyProvisional.prepare(QStringLiteral(
        "INSERT INTO measurement_provisional_samples("
        "position_test_id,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg) "
        "SELECT ?,recorded_utc,elapsed_ms,rate_s_per_day,beat_error_ms,amplitude_deg "
        "FROM position_capture_provisional_samples WHERE capture_id=? ORDER BY id"));
    copyProvisional.addBindValue(positionTestId);
    copyProvisional.addBindValue(captureId);
    if (!copyProvisional.exec())
    {
        mDatabase.rollback();
        setError(errorMessage, queryError(QStringLiteral("Unable to save provisional trace"), copyProvisional));
        return false;
    }

    if (isoCapture)
    {
        // A manually stopped run remains an ordinary saved position capture,
        // and a run with invalid timing/reference remains available for diagnosis.
        // Neither may replace previously valid ISO results or masquerade as 0h/Nh.
        // Internal accepted-result gaps alone do not invalidate the endpoint pair.
        if (committedResult.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::Promoted)
        {
            // Derive both endpoints from the same settled continuous capture.
            // Each source value is already a complete integration result, so
            // the first is 0h and the final is Nh without further smoothing.
            for (int phase = 0; phase <= 1; ++phase)
            {
                const QString order = phase == 0
                    ? QStringLiteral("ASC") : QStringLiteral("DESC");
                QSqlQuery upsertEndpoint(mDatabase);
                upsertEndpoint.prepare(QStringLiteral(
                    "INSERT INTO iso_position_results("
                    " iso_test_id,phase,position,captured_utc,duration_ms,sample_count,"
                    " average_rate_s_per_day,average_beat_error_ms,average_amplitude_deg)"
                    " SELECT :test_id,:phase,:position,recorded_utc,:duration,1,"
                    " rate_s_per_day,beat_error_ms,amplitude_deg"
                    " FROM position_capture_samples WHERE capture_id=:capture_id"
                    " ORDER BY elapsed_ms %1,id %1 LIMIT 1"
                    " ON CONFLICT(iso_test_id,phase,position) DO UPDATE SET"
                    " captured_utc=excluded.captured_utc,duration_ms=excluded.duration_ms,"
                    " sample_count=excluded.sample_count,"
                    " average_rate_s_per_day=excluded.average_rate_s_per_day,"
                    " average_beat_error_ms=excluded.average_beat_error_ms,"
                    " average_amplitude_deg=excluded.average_amplitude_deg").arg(order));
                upsertEndpoint.bindValue(QStringLiteral(":test_id"), finalizedContext.isoTestId);
                upsertEndpoint.bindValue(QStringLiteral(":phase"), phase);
                upsertEndpoint.bindValue(QStringLiteral(":position"), position);
                upsertEndpoint.bindValue(QStringLiteral(":duration"),
                                         qMax<qint64>(0, durationMilliseconds));
                upsertEndpoint.bindValue(QStringLiteral(":capture_id"), captureId);
                if (!upsertEndpoint.exec() || upsertEndpoint.numRowsAffected() == 0)
                {
                    mDatabase.rollback();
                    setError(errorMessage,
                             queryError(QStringLiteral("Unable to save an ISO endpoint"),
                                        upsertEndpoint));
                    return false;
                }
            }

            QSqlQuery deleteCurve(mDatabase);
            deleteCurve.prepare(QStringLiteral(
                "DELETE FROM iso_curve_samples WHERE iso_test_id=:test_id"
                " AND position=:position"));
            deleteCurve.bindValue(QStringLiteral(":test_id"), finalizedContext.isoTestId);
            deleteCurve.bindValue(QStringLiteral(":position"), position);
            if (!deleteCurve.exec())
            {
                mDatabase.rollback();
                setError(errorMessage,
                         queryError(QStringLiteral("Unable to replace ISO curve samples"),
                                    deleteCurve));
                return false;
            }

            // Use the same robust ten-second aggregation as the live display.
            // This prevents a lone doubled/mistracked integration value from
            // dominating a persisted point while retaining a consistently
            // fast or slow watch without an arbitrary absolute-rate cutoff.
            QSqlQuery curveSource(mDatabase);
            curveSource.setForwardOnly(true);
            curveSource.prepare(QStringLiteral(
                "SELECT recorded_utc,elapsed_ms,rate_s_per_day,"
                " beat_error_ms,amplitude_deg"
                " FROM position_capture_samples WHERE capture_id=:capture_id"
                " ORDER BY elapsed_ms,id"));
            curveSource.bindValue(QStringLiteral(":capture_id"), captureId);
            if (!curveSource.exec())
            {
                mDatabase.rollback();
                setError(errorMessage,
                         queryError(QStringLiteral(
                                        "Unable to read ISO curve samples"),
                                    curveSource));
                return false;
            }

            QSqlQuery insertCurve(mDatabase);
            insertCurve.prepare(QStringLiteral(
                "INSERT INTO iso_curve_samples("
                " iso_test_id,phase,position,recorded_utc,rate_s_per_day,"
                " beat_error_ms,amplitude_deg)"
                " VALUES(:test_id,0,:position,:recorded,:rate,:beat_error,"
                " :amplitude)"));

            Isochronism::CurveSampleAggregator aggregator;
            const auto saveAggregate = [&](
                const std::optional<Isochronism::CurveAggregate>& aggregate)
            {
                if (!aggregate)
                    return true;
                insertCurve.bindValue(QStringLiteral(":test_id"),
                                      finalizedContext.isoTestId);
                insertCurve.bindValue(QStringLiteral(":position"), position);
                insertCurve.bindValue(
                    QStringLiteral(":recorded"),
                    utcToDatabase(QDateTime::fromMSecsSinceEpoch(
                        aggregate->recordedAtUtcMilliseconds, QTimeZone::UTC)));
                insertCurve.bindValue(QStringLiteral(":rate"),
                                      aggregate->rateSecondsPerDay);
                insertCurve.bindValue(QStringLiteral(":beat_error"),
                                      aggregate->beatErrorMilliseconds);
                insertCurve.bindValue(QStringLiteral(":amplitude"),
                                      aggregate->amplitudeDegrees);
                return insertCurve.exec();
            };

            while (curveSource.next())
            {
                Isochronism::CurveInputSample sample;
                sample.recordedAtUtcMilliseconds =
                    utcFromDatabase(curveSource.value(0)).toMSecsSinceEpoch();
                sample.elapsedMilliseconds = curveSource.value(1).toLongLong();
                sample.rateSecondsPerDay = curveSource.value(2).toDouble();
                sample.beatErrorMilliseconds = curveSource.value(3).toDouble();
                sample.amplitudeDegrees = curveSource.value(4).toDouble();
                if (!saveAggregate(aggregator.add(sample)))
                {
                    mDatabase.rollback();
                    setError(errorMessage,
                             queryError(QStringLiteral(
                                            "Unable to save an ISO curve point"),
                                        insertCurve));
                    return false;
                }
            }
            if (!saveAggregate(aggregator.finish()))
            {
                mDatabase.rollback();
                setError(errorMessage,
                         queryError(QStringLiteral(
                                        "Unable to save the final ISO curve point"),
                                    insertCurve));
                return false;
            }
        }

        QSqlQuery countResults(mDatabase);
        countResults.prepare(QStringLiteral(
            "SELECT COUNT(*) FROM iso_position_results"
            " WHERE iso_test_id=:test_id AND phase=1"));
        countResults.bindValue(QStringLiteral(":test_id"), finalizedContext.isoTestId);
        if (!countResults.exec() || !countResults.next())
        {
            mDatabase.rollback();
            setError(errorMessage,
                     queryError(QStringLiteral("Unable to update ISO test progress"),
                                countResults));
            return false;
        }

        const bool testComplete =
            countResults.value(0).toInt()
            == static_cast<int>(Isochronism::kRequiredPositions.size());
        QSqlQuery updateIso(mDatabase);
        updateIso.prepare(testComplete
            ? QStringLiteral(
                  "UPDATE iso_tests SET state=3,completed_utc=:captured,"
                  " updated_utc=:captured WHERE id=:test_id AND state=0")
            : QStringLiteral(
                  "UPDATE iso_tests SET updated_utc=:captured"
                  " WHERE id=:test_id AND state=0"));
        updateIso.bindValue(QStringLiteral(":captured"), utcToDatabase(endedUtc));
        updateIso.bindValue(QStringLiteral(":test_id"), finalizedContext.isoTestId);
        if (!updateIso.exec() || updateIso.numRowsAffected() != 1)
        {
            mDatabase.rollback();
            setError(errorMessage,
                     updateIso.lastError().isValid()
                         ? queryError(QStringLiteral("Unable to advance the ISO test"), updateIso)
                         : QStringLiteral("The ISO test state changed while the position was saved."));
            return false;
        }
    }

    QSqlQuery deleteCapture(mDatabase);
    deleteCapture.prepare(QStringLiteral("DELETE FROM position_capture_sessions WHERE id=:capture_id"));
    deleteCapture.bindValue(QStringLiteral(":capture_id"), captureId);
    if (!deleteCapture.exec())
    {
        mDatabase.rollback();
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to remove completed staged capture"), deleteCapture));
        return false;
    }

    QSqlQuery updateWatch(mDatabase);
    updateWatch.prepare(QStringLiteral("UPDATE watches SET updated_utc=:updated WHERE id=:watch_id"));
    updateWatch.bindValue(QStringLiteral(":updated"), utcToDatabase(QDateTime::currentDateTimeUtc()));
    updateWatch.bindValue(QStringLiteral(":watch_id"), watchId);
    if (!updateWatch.exec() || updateWatch.numRowsAffected() == 0)
    {
        mDatabase.rollback();
        setError(errorMessage,
                 updateWatch.lastError().isValid()
                     ? queryError(QStringLiteral("Unable to update watch timestamp"), updateWatch)
                     : QStringLiteral("The selected watch record no longer exists."));
        return false;
    }

    if (!mDatabase.commit())
    {
        const QString commitError = mDatabase.lastError().text();
        mDatabase.rollback();
        setError(errorMessage,
                 QStringLiteral("Unable to commit position test: %1").arg(commitError));
        return false;
    }
    if (finalizeResult)
        *finalizeResult = committedResult;
    return true;
}

bool WatchDatabase::latestPendingPositionCapture(
    WatchPendingPositionCapture* capture,
    QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();
    if (!capture)
    {
        setError(errorMessage, QStringLiteral("No pending-capture destination was supplied."));
        return false;
    }

    *capture = WatchPendingPositionCapture();
    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral(
        "SELECT pcs.id, pcs.watch_id, pcs.position, pcs.started_utc, "
        "CASE WHEN pcs.ended_utc <> '' THEN pcs.ended_utc ELSE MAX(ps.recorded_utc) END, "
        "CASE WHEN pcs.duration_ms > 0 THEN pcs.duration_ms ELSE COALESCE(MAX(ps.elapsed_ms), 0) END, "
        "COUNT(ps.id) "
        "FROM position_capture_sessions pcs "
        "LEFT JOIN position_capture_trace_samples ps ON ps.capture_id=pcs.id "
        "GROUP BY pcs.id ORDER BY pcs.id DESC LIMIT 1"));
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to inspect pending position captures"), query));
        return false;
    }
    if (!query.next())
        return true;

    capture->id = query.value(0).toLongLong();
    capture->watchId = query.value(1).toLongLong();
    capture->position = query.value(2).toString();
    capture->startedUtc = utcFromDatabase(query.value(3));
    capture->endedUtc = utcFromDatabase(query.value(4));
    capture->durationMilliseconds = query.value(5).toLongLong();
    capture->sampleCount = query.value(6).toLongLong();
    return true;
}

bool WatchDatabase::discardPositionCapture(qint64 captureId, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!mDatabase.isOpen() || captureId <= 0)
        return true;

    QSqlQuery query(mDatabase);
    query.prepare(QStringLiteral("DELETE FROM position_capture_sessions WHERE id=:capture_id"));
    query.bindValue(QStringLiteral(":capture_id"), captureId);
    if (!query.exec())
    {
        setError(errorMessage,
                 queryError(QStringLiteral("Unable to discard staged position capture"), query));
        return false;
    }
    return true;
}

bool WatchDatabase::validateWatchRecord(const WatchRecord& record,
                                        QString* errorMessage) const
{
    if (record.ownerId <= 0 && normalizedKey(record.ownerName).isEmpty())
    {
        setError(errorMessage,
                 QStringLiteral("Select an existing owner or enter a name for a new owner."));
        return false;
    }
    if (!record.recordDate.isValid())
    {
        setError(errorMessage, QStringLiteral("A valid record date is required."));
        return false;
    }

    const int movementTypeValue =
        ChronoPulse::movementTypeStorageValue(record.movementType);
    if (!ChronoPulse::isValidMovementTypeStorageValue(movementTypeValue))
    {
        setError(errorMessage, QStringLiteral("The watch Movement Type is invalid."));
        return false;
    }

    if (!WatchTolerances::isSupportedWatchType(record.type))
    {
        setError(errorMessage,
                 QStringLiteral("Select a supported standard Watch Type or Custom."));
        return false;
    }

    if (WatchTolerances::isCustomWatchType(record.type))
    {
        QString profileError;
        if (!WatchTolerances::validateCustomProfile(
                record.customToleranceProfile, &profileError))
        {
            setError(errorMessage,
                     profileError.isEmpty()
                         ? QStringLiteral("Define valid Watch Parameters for the Custom type.")
                         : profileError);
            return false;
        }
    }

    const bool hasIdentity = !normalizedKey(record.brand).isEmpty()
        || !normalizedKey(record.series).isEmpty()
        || !normalizedKey(record.type).isEmpty()
        || !normalizedKey(record.caliber).isEmpty()
        || !normalizedKey(record.reference).isEmpty()
        || !normalizedKey(record.serialNumber).isEmpty();

    if (!hasIdentity)
    {
        setError(errorMessage,
                 QStringLiteral("Enter at least one of Brand, Series, Type, Caliber, "
                                "Reference, or Serial Number."));
        return false;
    }

    return true;
}

QString WatchDatabase::cleanedText(const QString& value)
{
    const QString trimmed = value.trimmed();
    // A null QString binds as SQL NULL.  The watch schema deliberately stores
    // optional text fields as non-null empty strings instead.
    return trimmed.isNull() ? QStringLiteral("") : trimmed;
}

QString WatchDatabase::cleanedIdentityText(const QString& value)
{
    // Identity fields are user data, not semantic placeholders.  Preserve
    // entries such as "Unknown", "N/A", and "?" exactly as typed apart from
    // trimming accidental leading/trailing whitespace.
    return cleanedText(value);
}

QString WatchDatabase::normalizedKey(const QString& value)
{
    return cleanedIdentityText(value).simplified().toCaseFolded();
}

QString WatchDatabase::utcToDatabase(const QDateTime& value)
{
    const QDateTime validValue = value.isValid() ? value : QDateTime::currentDateTimeUtc();
    return validValue.toUTC().toString(Qt::ISODateWithMs);
}

QDateTime WatchDatabase::utcFromDatabase(const QVariant& value)
{
    return dateTimeFromDatabaseValue(value);
}

void WatchDatabase::setError(QString* errorMessage, const QString& message)
{
    if (errorMessage)
        *errorMessage = message;
}
