#ifndef WATCHDATABASE_H
#define WATCHDATABASE_H

#include "PowerReserve/PowerReserveData.h"

#include <QDate>
#include <QDateTime>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QVariant>
#include <atomic>
#include <memory>
#include <mutex>

#include "WatchToleranceProfile.h"
#include "MovementType.h"
#include "Isochronism/IsochronismModel.h"

struct WatchOwner
{
    qint64 id = -1;
    QString name;
    QDateTime createdUtc;
    QDateTime updatedUtc;
};

struct WatchOwnerUsage
{
    WatchOwner owner;
    qint64 watchCount = 0;
};

struct WatchBrandUsage
{
    QString brand;
    qint64 watchCount = 0;
};

struct WatchRecord
{
    qint64 id = -1;
    qint64 ownerId = -1;
    QString ownerName;
    QDate recordDate;
    QString brand;
    QString series;
    QString type;
    QString caliber;
    QString reference;
    QString serialNumber;
    QString notes;
    // Stored per watch so a global UI preference cannot reinterpret existing
    // records when the user switches between Standard and Tourbillon watches.
    ChronoPulse::MovementType movementType = ChronoPulse::MovementType::Standard;
    WatchToleranceProfile customToleranceProfile;
    QDateTime createdUtc;
    QDateTime updatedUtc;
    QDateTime lastTestUtc;
};

struct WatchMeasurementSample
{
    QDateTime recordedAtUtc;
    qint64 elapsedMilliseconds = 0;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
    // Quality values are aggregated into the position-test context.  They are
    // intentionally not duplicated in measurement_samples, which keeps the
    // long trace table compact while retaining report-level diagnostics.
    double rateSigmaSecondsPerDay = 0.0;
    double amplitudeSigmaDegrees = 0.0;
    double residualRmsMicroseconds = 0.0;
    int rejectedEventCount = 0;
    int noiseEventCount = 0;
    double integrationWindowSeconds = 0.0;
    // Display-only estimate from a populated rate fit but an incomplete window.
    // Persisted separately; accepted measurement queries never read these rows.
    bool provisional = false;
};

// Histogram/report callers retain the historical every-Nth limit by default.
// Trace displays opt into a time-uniform extrema envelope so an isolated real
// excursion cannot disappear merely because its row fell between strides.
enum class WatchSampleLimitStrategy
{
    EvenStride,
    TraceEnvelope
};

enum class WatchIsoCapturePromotionStatus
{
    NotIsoCapture,
    Promoted,
    TargetNotReached,
    ContinuityRejected,
    Invalidated
};

// Returned after a successful staged-position commit. An ISO run that fails
// promotion is still saved as the ordinary position trace; existing valid ISO
// endpoints and curve samples remain unchanged.
struct WatchPositionCaptureFinalizeResult
{
    WatchIsoCapturePromotionStatus isoPromotionStatus =
        WatchIsoCapturePromotionStatus::NotIsoCapture;
    qint64 firstAcceptedElapsedMilliseconds = -1;
    qint64 lastAcceptedElapsedMilliseconds = -1;
    qint64 maximumAcceptedSampleGapMilliseconds = 0;
    qint64 acceptedSampleGapCount = 0;
    qint64 acceptedSampleGapSpanMilliseconds = 0;
};

// Immutable configuration and aggregate signal-quality information for one
// completed position test.  Static values are captured when recording starts;
// quality fields are updated transactionally as complete samples are staged.
// metadataAvailable is false for tests migrated from databases that predate
// this structure, so reports never present guessed historical settings.
struct WatchPositionTestContext
{
    qint64 positionTestId = -1;
    QString position;
    bool metadataAvailable = false;
    QString applicationVersion;
    int positionMode = 0;
    QString inputMode;
    QString inputDevice;
    QString bphMode;
    int resolvedBph = 0;
    int liftAngleDegrees = 0;
    QString integrationSetting;
    int sampleRateHz = 0;
    double highPassCutoffHz = 0.0;
    bool electricalNoiseFilterEnabled = false;
    QString cEventTimingMode;
    bool agcAvailable = false;
    bool agcEnabled = false;
    bool enhancementsAvailable = false;
    bool enhancementsEnabled = false;
    qint64 stabilizationMilliseconds = 0;
    qint64 plannedMeasurementMilliseconds = 0;

    // Present only when the ordinary position-capture pipeline is serving a
    // continuous ISO run. isoPhase remains a schema-49 metadata compatibility
    // marker; both endpoint rows are now derived from this single capture.
    qint64 isoTestId = -1;
    // Nonempty means this capture must never promote ISO endpoints, including
    // after a pending-save retry. Stored in the existing capture metadata.
    QString isoInvalidationReason;
    int isoPhase = -1;
    // Derived from accepted-result timestamps at finalization, not estimates
    // of missing audio. Stored in existing JSON metadata (no schema change).
    qint64 isoAcceptedSampleGapCount = 0;
    qint64 isoAcceptedSampleGapSpanMilliseconds = 0;
    qint64 isoMaximumAcceptedSampleGapMilliseconds = 0;

    qint64 qualitySampleCount = 0;
    double averageRateSigmaSecondsPerDay = 0.0;
    double maximumRateSigmaSecondsPerDay = 0.0;
    double averageAmplitudeSigmaDegrees = 0.0;
    double maximumAmplitudeSigmaDegrees = 0.0;
    double averageResidualRmsMicroseconds = 0.0;
    double maximumResidualRmsMicroseconds = 0.0;
    int maximumNoiseEventCount = 0;
    int maximumRejectedEventCount = 0;
    double minimumIntegrationWindowSeconds = 0.0;
    double maximumIntegrationWindowSeconds = 0.0;
};

struct WatchIsoPositionResult
{
    Isochronism::Phase phase = Isochronism::Phase::FullyWound;
    QString position;
    QDateTime capturedUtc;
    qint64 durationMilliseconds = 0;
    qint64 sampleCount = 0;
    double averageRateSecondsPerDay = 0.0;
    double averageBeatErrorMilliseconds = 0.0;
    double averageAmplitudeDegrees = 0.0;
};

struct WatchIsoCurveSample
{
    Isochronism::Phase phase = Isochronism::Phase::FullyWound;
    QString position;
    QDateTime recordedAtUtc;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
};

struct WatchIsoTestSummary
{
    qint64 id = -1;
    qint64 watchId = -1;
    qint64 targetElapsedSeconds = 24 * 60 * 60;
    int positionMode = 6;
    Isochronism::TestState state = Isochronism::TestState::Active;
    QDateTime startedUtc;
    QDateTime phase1CompletedUtc;
    QDateTime phase2StartedUtc;
    QDateTime completedUtc;
    QDateTime updatedUtc;
    QString applicationVersion;
    int zeroHourPositionCount = 0;
    int elapsedPositionCount = 0;
};

struct WatchIsoTest
{
    WatchIsoTestSummary summary;
    QVector<WatchIsoPositionResult> results;
    QVector<WatchIsoCurveSample> curveSamples;
};

struct WatchPositionSummary
{
    QString position;
    qint64 durationMilliseconds = 0;
    qint64 sampleCount = 0;
    QDateTime lastTestUtc;
};


struct WatchPositionStatistics
{
    QString position;
    qint64 sampleCount = 0;
    double averageRateSecondsPerDay = 0.0;
    double averageBeatErrorMilliseconds = 0.0;
    double averageAmplitudeDegrees = 0.0;
};

struct WatchPositionTraceSample
{
    qint64 positionTestId = -1;
    QString position;
    QDateTime positionStartedUtc;
    qint64 positionDurationMilliseconds = 0;
    QDateTime recordedAtUtc;
    qint64 elapsedMilliseconds = 0;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
    bool provisional = false;
};


// Source bounds are independent of loaded/decimated viewport samples.
// Staged IDs come from the active capture owner; completed IDs from traceSources.
struct WatchTraceSource
{
    qint64 id = -1;
    QString position;
    qint64 firstElapsedMilliseconds = 0;
    qint64 lastElapsedMilliseconds = 0;
    bool staged = false;
};

struct WatchTourbillonSample
{
    qint64 completedBeatIndex = -1;
    double angleDegrees = 0.0;
    int revolution = 0;
    double rateSecondsPerDay = 0.0;
    double beatErrorMilliseconds = 0.0;
    double amplitudeDegrees = 0.0;
};

/**
 * Exact timing provenance used by one Tourbillon Polar acquisition.
 *
 * Polar measurement values are computed against effectiveSampleRateHz, while
 * cage phase remains mechanically beat-index based.  Keeping both nominal and
 * effective rates makes stored results auditable without implying that the
 * cage angle was derived from wall time.  Calibration fields are empty/zero
 * when no timebase correction was active.
 */
struct WatchTourbillonTimebaseContext
{
    // False only for legacy schema-47 runs where the exact effective rate and
    // calibration state were not recorded. New acquisitions always set true.
    bool provenanceAvailable = false;
    int nominalSampleRateHz = 0;
    double effectiveSampleRateHz = 0.0;
    bool correctionApplied = false;
    QString calibrationId;
    double clockErrorPpm = 0.0;
    double uncertaintyPpm = 0.0;
    QString calibrationMethod;
    QString calibrationDateUtc;
};

/*
 * Lightweight history row.  It intentionally carries no sample vector so the
 * Run History and PDF-selection UIs can enumerate years of measurements without
 * reading all cage-angle samples into memory.
 */
struct WatchTourbillonRunSummary
{
    qint64 id = -1;
    qint64 watchId = -1;
    QDateTime startedUtc;
    QDateTime endedUtc;
    bool completedNormally = false;
    QString startPosition;
    int rotationDirection = 0;
    int rotationSeconds = 60;
    int rotations = 1;
    double binWidthDegrees = 5.0;
    int referenceBph = 0;
    qint64 referenceBeatIndex = -1;
    QString applicationVersion;
    QString inputMode;
    QString inputDevice;
    QString bphMode;
    int liftAngleDegrees = 0;
    QString integrationSetting;
    WatchTourbillonTimebaseContext timebase;
    qint64 sampleCount = 0;
};

struct WatchTourbillonRun
{
    qint64 id = -1;
    qint64 watchId = -1;
    QDateTime startedUtc;
    QDateTime endedUtc;
    bool completedNormally = false;
    QString startPosition;
    int rotationDirection = 0;
    int rotationSeconds = 60;
    int rotations = 1;
    double binWidthDegrees = 5.0;
    int referenceBph = 0;
    qint64 referenceBeatIndex = -1;
    QString applicationVersion;
    QString inputMode;
    QString inputDevice;
    QString bphMode;
    int liftAngleDegrees = 0;
    QString integrationSetting;
    WatchTourbillonTimebaseContext timebase;
    QVector<WatchTourbillonSample> samples;
};

struct WatchPendingPositionCapture
{
    qint64 id = -1;
    qint64 watchId = -1;
    QString position;
    QDateTime startedUtc;
    QDateTime endedUtc;
    qint64 durationMilliseconds = 0;
    qint64 sampleCount = 0;
};

// A read-only worker holds this lease while its SQLite connection is open.
// Closing/replacing the database cancels readers and waits for their short
// paged query to finish before moving the file (also required on Windows).
struct WatchTraceReadAccess
{
    QString token;
    std::atomic_bool valid{true};
    std::mutex mutex;
};

class WatchDatabase
{
public:
    WatchDatabase();
    ~WatchDatabase();

    WatchDatabase(const WatchDatabase&) = delete;
    WatchDatabase& operator=(const WatchDatabase&) = delete;

    bool open(const QString& databaseFilePath, QString* errorMessage = nullptr);
    void close();
    bool isOpen() const;
    QString databaseFilePath() const;
    std::shared_ptr<WatchTraceReadAccess> traceReadAccess() const { return mTraceReadAccess; }

    // Create a transactionally consistent standalone SQLite copy of the live
    // database.  This is used for user backups/transfer files and avoids
    // copying a database file while SQLite still has it open.
    bool exportSnapshot(const QString& destinationFilePath,
                        QString* errorMessage = nullptr) const;

    // Inspect an existing file without modifying it.  Import uses this before
    // creating/migrating a staging copy so empty or unrelated SQLite files can
    // never be initialized and mistaken for ChronoPulse databases.
    static bool inspectImportCandidate(const QString& databaseFilePath,
                                       int* schemaVersion = nullptr,
                                       int* watchCount = nullptr,
                                       QString* errorMessage = nullptr);

    // Validate both SQLite's internal structure and foreign-key relationships.
    // Import staging uses this after any supported schema migration and before
    // the database is allowed to replace the user's active database.
    bool validateIntegrity(QString* errorMessage = nullptr) const;

    // Application-wide preferences are stored in the same SQLite file as the
    // watch records so the selected appearance follows the user's database.
    QString applicationSetting(const QString& key,
                               const QString& defaultValue = QString(),
                               QString* errorMessage = nullptr) const;
    bool setApplicationSetting(const QString& key,
                               const QString& value,
                               QString* errorMessage = nullptr);
    bool removeApplicationSetting(const QString& key,
                                  QString* errorMessage = nullptr);

    QVector<WatchRecord> searchWatches(const QString& searchText,
                                       qint64 ownerIdFilter,
                                       const QString& brandFilter,
                                       QString* errorMessage = nullptr) const;
    bool watchById(qint64 watchId,
                   WatchRecord* record,
                   QString* errorMessage = nullptr) const;
    bool setWatchMovementType(qint64 watchId, ChronoPulse::MovementType movementType,
                              QString* errorMessage = nullptr);
    qint64 saveWatch(const WatchRecord& record,
                     QString* errorMessage = nullptr);
    bool deleteWatch(qint64 watchId,
                     QString* errorMessage = nullptr);

    QVector<WatchOwner> owners(QString* errorMessage = nullptr) const;
    QVector<WatchOwnerUsage> ownerUsage(QString* errorMessage = nullptr) const;
    bool renameOwner(qint64 ownerId,
                     const QString& newName,
                     QString* errorMessage = nullptr);
    bool deleteUnusedOwner(qint64 ownerId,
                           QString* errorMessage = nullptr);

    QStringList distinctBrands(QString* errorMessage = nullptr) const;
    QVector<WatchBrandUsage> brandUsage(QString* errorMessage = nullptr) const;
    bool canClearBrand(const QString& brand,
                       QString* blockedReason = nullptr,
                       QString* errorMessage = nullptr) const;
    bool replaceBrand(const QString& currentBrand,
                      const QString& replacementBrand,
                      QString* errorMessage = nullptr);

    QVector<WatchPositionSummary> positionSummaries(
        qint64 watchId,
        QString* errorMessage = nullptr) const;

    // History screens use metadata-only summaries so years of Polar samples are
    // not loaded merely to populate a table. Full sample data is fetched only
    // for the run(s) the caller actually needs to view or report.
    QVector<WatchTourbillonRunSummary> tourbillonRunSummaries(
        qint64 watchId, QString* errorMessage = nullptr) const;
    bool tourbillonRunById(qint64 watchId, qint64 runId,
                           WatchTourbillonRun* run,
                           QString* errorMessage = nullptr) const;
    QVector<WatchTourbillonRun> tourbillonRunsByIds(
        qint64 watchId, const QVector<qint64>& runIds,
        QString* errorMessage = nullptr) const;

    // Compatibility/all-history helper. Prefer summaries + run-by-id for UI.
    QVector<WatchTourbillonRun> tourbillonRuns(
        qint64 watchId, QString* errorMessage = nullptr) const;
    bool saveTourbillonRun(const WatchTourbillonRun& run,
                           QString* errorMessage = nullptr);

    // Remove only the requested Polar runs for this watch. The schema-level
    // foreign key cascades each run deletion to its tourbillon_samples rows.
    // Standard position measurements and the watch record are untouched.
    bool deleteTourbillonRuns(qint64 watchId,
                              const QVector<qint64>& runIds,
                              int* deletedCount = nullptr,
                              QString* errorMessage = nullptr);

    bool hasTourbillonData(qint64 watchId,
                           QString* errorMessage = nullptr) const;

    qint64 createIsoTest(qint64 watchId,
                         qint64 targetElapsedSeconds,
                         const QString& applicationVersion,
                         QString* errorMessage = nullptr);
    QVector<WatchIsoTestSummary> isoTestSummaries(
        qint64 watchId, QString* errorMessage = nullptr) const;
    bool isoTestById(qint64 watchId, qint64 isoTestId,
                     WatchIsoTest* test,
                     QString* errorMessage = nullptr) const;
    bool abandonIsoTest(qint64 watchId, qint64 isoTestId,
                        QString* errorMessage = nullptr);

    // Remove only the requested ISO tests for this watch. Foreign-key
    // cascades remove their endpoint/curve rows; the Watch Record and ordinary
    // position measurements are intentionally left intact.
    bool deleteIsoTests(qint64 watchId,
                        const QVector<qint64>& isoTestIds,
                        int* deletedCount = nullptr,
                        QString* errorMessage = nullptr);
    // Reportable ISO data requires at least one stored endpoint. Creating an
    // empty test or retaining an ISO-rejected ordinary capture is not enough.
    bool hasIsoData(qint64 watchId,
                    QString* errorMessage = nullptr) const;

    qint64 createPowerReserveRun(const PowerReserve::Run& run, QString* errorMessage = nullptr);
    QVector<PowerReserve::Run> powerReserveRuns(qint64 watchId, QString* errorMessage = nullptr) const;
    // Bounded full-run representatives for printing. NaNs break all three
    // curves at stored gaps; accumulated error is never re-integrated here.
    bool powerReserveReportPoints(qint64 watchId, qint64 runId,
                                  std::vector<PowerReserve::Point>* points,
                                  QString* errorMessage = nullptr,
                                  int maximumPoints = 2500) const;
    bool deletePowerReserveRun(qint64 watchId, qint64 runId, QString* errorMessage = nullptr);

    QVector<WatchMeasurementSample> measurementSamples(
        qint64 watchId,
        const QString& position,
        QString* errorMessage = nullptr,
        int maximumSamples = 0,
        WatchSampleLimitStrategy limitStrategy =
            WatchSampleLimitStrategy::EvenStride,
        qint64 smoothingWindowMilliseconds = 0) const;


    QVector<WatchPositionStatistics> positionStatistics(
        qint64 watchId,
        QString* errorMessage = nullptr) const;

    QVector<WatchPositionTestContext> positionTestContexts(
        qint64 watchId,
        QString* errorMessage = nullptr) const;

    QVector<WatchPositionTraceSample> allMeasurementSamples(
        qint64 watchId,
        QString* errorMessage = nullptr,
        int maximumSamplesPerPosition = 0,
        qint64 smoothingWindowMilliseconds = 0,
        bool includeProvisional = false) const;

    QVector<WatchTraceSource> traceSources(
        qint64 watchId, QString* errorMessage = nullptr) const;

    // Select raw viewport rows BEFORE smoothing/reduction, retaining boundary
    // neighbors and their smoothing halo. The tail must contain only samples
    // not yet staged by the capture owner; this API never changes stored rows.
    QVector<WatchMeasurementSample> traceWindow(
        const WatchTraceSource& source, qint64 firstElapsedMilliseconds,
        qint64 lastElapsedMilliseconds, int maximumSamples,
        qint64 smoothingWindowMilliseconds,
        const QVector<WatchMeasurementSample>& uncommittedTail = {},
        QString* errorMessage = nullptr) const;

    qint64 beginPositionCapture(
        qint64 watchId,
        const QString& position,
        const QDateTime& startedUtc,
        const WatchPositionTestContext& context,
        QString* errorMessage = nullptr);

    bool appendPositionCaptureSamples(
        qint64 captureId,
        const QVector<WatchMeasurementSample>& samples,
        QString* errorMessage = nullptr);

    // Idempotent, ISO-only invalidation; preserves the first recorded reason.
    bool invalidateIsoPositionCapture(qint64 captureId, const QString& reason,
                                      QString* errorMessage = nullptr);

    bool finalizePositionCapture(
        qint64 captureId,
        const QDateTime& endedUtc,
        qint64 durationMilliseconds,
        QString* errorMessage = nullptr,
        WatchPositionCaptureFinalizeResult* finalizeResult = nullptr);

    bool discardPositionCapture(
        qint64 captureId,
        QString* errorMessage = nullptr);

    bool latestPendingPositionCapture(
        WatchPendingPositionCapture* capture,
        QString* errorMessage = nullptr) const;

private:
    bool createSchema(QString* errorMessage);
    bool migrateSchema44To45(QString* errorMessage);
    bool migrateSchema45To46(QString* errorMessage);
    bool migrateSchema46To47(QString* errorMessage);
    bool migrateSchema47To48(QString* errorMessage);
    bool migrateSchema48To49(QString* errorMessage);
    bool migrateSchema49To50(QString* errorMessage);
    bool migrateSchema50To51(QString* errorMessage);
    bool recoverPowerReserveRuns(QString* errorMessage);
    bool ensurePositionCaptureSchema(QString* errorMessage);
    bool ensureApplicationSettingsSchema(QString* errorMessage);
    bool validateWatchRecord(const WatchRecord& record,
                             QString* errorMessage) const;
    static QString cleanedText(const QString& value);
    static QString cleanedIdentityText(const QString& value);
    static QString normalizedKey(const QString& value);
    static QString utcToDatabase(const QDateTime& value);
    static QDateTime utcFromDatabase(const QVariant& value);
    static void setError(QString* errorMessage, const QString& message);

    QString mConnectionName;
    QString mDatabaseFilePath;
    QSqlDatabase mDatabase;
    std::shared_ptr<WatchTraceReadAccess> mTraceReadAccess;
};

#endif // WATCHDATABASE_H
