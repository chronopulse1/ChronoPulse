#include "Isochronism/IsochronismModel.h"
#include "WatchRecords/WatchDatabase.h"

#include <QCoreApplication>
#include <QDate>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void requireCondition(bool condition, const char* expression, int line)
{
    if (!condition)
    {
        throw std::runtime_error(
            std::string("line ") + std::to_string(line)
            + ": requirement failed: " + expression);
    }
}
#define REQUIRE(expression) \
    requireCondition(static_cast<bool>(expression), #expression, __LINE__)

qint64 createWatch(WatchDatabase& database)
{
    WatchRecord record;
    record.ownerName = QStringLiteral("ISO Persistence Owner");
    record.recordDate = QDate::currentDate();
    record.brand = QStringLiteral("ISO Test Brand");
    record.type = QStringLiteral("Men's watch");
    QString error;
    const qint64 id = database.saveWatch(record, &error);
    if (id <= 0)
        throw std::runtime_error(error.toStdString());
    return id;
}

WatchPositionCaptureFinalizeResult capturePosition(
    WatchDatabase& database,
    qint64 watchId,
    qint64 isoTestId,
    const QString& position,
    double rate0h,
    double rateNh,
    double beatError,
    double amplitude0h,
    double amplitudeNh,
    const QDateTime& recordedUtc,
    qint64 durationMilliseconds,
    qint64 firstSampleElapsedMilliseconds = 0,
    qint64 lastSampleElapsedMilliseconds = -1,
    qint64 excludedGapStartMilliseconds = -1,
    qint64 excludedGapEndMilliseconds = -1,
    bool injectRateOutlier = false,
    const QString& invalidationRetryPath = QString())
{
    WatchPositionTestContext context;
    context.metadataAvailable = true;
    context.applicationVersion = QStringLiteral("14.1");
    context.positionMode = 6;
    context.inputMode = QStringLiteral("Simulation");
    context.isoTestId = isoTestId;
    context.isoPhase = static_cast<int>(Isochronism::Phase::FullyWound);

    QString error;
    const qint64 captureId = database.beginPositionCapture(
        watchId, position, recordedUtc, context, &error);
    REQUIRE(captureId > 0);
    if (isoTestId <= 0)
    {
        REQUIRE(!database.invalidateIsoPositionCapture(
            captureId, QStringLiteral("must reject normal capture"), &error));
        REQUIRE(!error.isEmpty());
    }

    const qint64 finalSampleElapsed = lastSampleElapsedMilliseconds >= 0
        ? lastSampleElapsedMilliseconds
        : durationMilliseconds;
    QVector<WatchMeasurementSample> samples;
    for (qint64 elapsed = firstSampleElapsedMilliseconds;
         elapsed <= finalSampleElapsed;
         elapsed += 1000)
    {
        if (excludedGapStartMilliseconds >= 0
            && elapsed >= excludedGapStartMilliseconds
            && elapsed <= excludedGapEndMilliseconds)
        {
            continue;
        }
        const double fraction = durationMilliseconds > 0
            ? static_cast<double>(elapsed)
                / static_cast<double>(durationMilliseconds)
            : 0.0;
        WatchMeasurementSample sample;
        sample.recordedAtUtc = recordedUtc.addMSecs(elapsed);
        sample.elapsedMilliseconds = elapsed;
        sample.rateSecondsPerDay =
            rate0h + (rateNh - rate0h) * fraction;
        if (injectRateOutlier && elapsed == 25000)
            sample.rateSecondsPerDay = 49.0;
        sample.beatErrorMilliseconds = beatError;
        sample.amplitudeDegrees =
            amplitude0h + (amplitudeNh - amplitude0h) * fraction;
        samples.push_back(sample);
    }
    if (!samples.isEmpty())
    {
        auto warmup = samples.front();
        warmup.provisional = true;
        warmup.rateSecondsPerDay = -999;
        warmup.amplitudeDegrees = 350;
        warmup.elapsedMilliseconds = qMax<qint64>(0, warmup.elapsedMilliseconds - 500);
        warmup.recordedAtUtc = recordedUtc.addMSecs(warmup.elapsedMilliseconds);
        samples.prepend(warmup);
        warmup.elapsedMilliseconds = finalSampleElapsed + 500;
        warmup.recordedAtUtc = recordedUtc.addMSecs(warmup.elapsedMilliseconds);
        samples.push_back(warmup);
    }
    REQUIRE(database.appendPositionCaptureSamples(captureId, samples, &error));
    WatchPositionCaptureFinalizeResult result;
    if (!invalidationRetryPath.isEmpty())
    {
        REQUIRE(database.invalidateIsoPositionCapture(
            captureId, QStringLiteral("audio discontinuity"), &error));
        // A repeated write must preserve the first cause.
        REQUIRE(database.invalidateIsoPositionCapture(
            captureId, QStringLiteral("later reason"), &error));
        const QString connectionName = QStringLiteral("iso_invalidation_failure");
        {
            QSqlDatabase inspection = QSqlDatabase::addDatabase(
                QStringLiteral("QSQLITE"), connectionName);
            inspection.setDatabaseName(invalidationRetryPath);
            REQUIRE(inspection.open());
            QSqlQuery query(inspection);
            REQUIRE(query.exec(QStringLiteral(
                "CREATE TRIGGER fail_iso_test_save BEFORE INSERT ON position_tests "
                "BEGIN SELECT RAISE(ABORT, 'injected save failure'); END")));
            REQUIRE(!database.finalizePositionCapture(
                captureId, recordedUtc.addMSecs(durationMilliseconds),
                durationMilliseconds, &error, &result));
            REQUIRE(!error.isEmpty());
            REQUIRE(query.exec(QStringLiteral("DROP TRIGGER fail_iso_test_save")));
            inspection.close();
        }
        QSqlDatabase::removeDatabase(connectionName);
        database.close();
        REQUIRE(database.open(invalidationRetryPath, &error));
    }
    REQUIRE(database.finalizePositionCapture(
        captureId, recordedUtc.addMSecs(durationMilliseconds),
        durationMilliseconds, &error, &result));
    REQUIRE(error.isEmpty());
    if (!invalidationRetryPath.isEmpty())
    {
        REQUIRE(result.isoPromotionStatus == WatchIsoCapturePromotionStatus::Invalidated);
        const auto contexts = database.positionTestContexts(watchId, &error);
        const auto saved = std::find_if(contexts.cbegin(), contexts.cend(),
            [&position](const WatchPositionTestContext& value) { return value.position == position; });
        REQUIRE(saved != contexts.cend());
        REQUIRE(saved->isoInvalidationReason == QStringLiteral("audio discontinuity"));
        REQUIRE(!database.measurementSamples(watchId, position, &error).isEmpty());
    }
    return result;
}

// A real persisted day-long timeline with a 22-second internal gap. Reopen
// before inspection to test durable metadata and the exact original endpoints.
void verifyOvernightGapRecovery()
{
    QTemporaryDir directory;
    WatchDatabase database;
    QString error;
    const QString path = directory.filePath(QStringLiteral("overnight.sqlite"));
    REQUIRE(database.open(path, &error));
    const qint64 watchId = createWatch(database);
    const qint64 testId = database.createIsoTest(watchId, 86400, QStringLiteral("14.8"), &error);
    REQUIRE(testId > 0);
    const QDateTime start = QDateTime::currentDateTimeUtc();
    constexpr qint64 day = 86400000;
    const auto saved = capturePosition(database, watchId, testId,
        QStringLiteral("DU"), 25.0, 23.0, 0.2, 295.0, 260.0, start,
        day, 0, -1, 43200000, 43220000);
    REQUIRE(saved.isoPromotionStatus == WatchIsoCapturePromotionStatus::Promoted);
    REQUIRE(saved.acceptedSampleGapCount == 1);
    REQUIRE(saved.maximumAcceptedSampleGapMilliseconds == 22000);
    database.close();
    REQUIRE(database.open(path, &error));
    WatchIsoTest test;
    REQUIRE(database.isoTestById(watchId, testId, &test, &error));
    REQUIRE(test.results.size() == 2);
    REQUIRE(test.results[0].capturedUtc == start);
    REQUIRE(test.results[0].averageRateSecondsPerDay == 25.0);
    REQUIRE(test.results[1].capturedUtc == start.addMSecs(day));
    REQUIRE(test.results[1].averageRateSecondsPerDay == 23.0);
    const auto contexts = database.positionTestContexts(watchId, &error);
    REQUIRE(contexts.size() == 1);
    REQUIRE(contexts[0].isoAcceptedSampleGapCount == 1);
    REQUIRE(contexts[0].isoAcceptedSampleGapSpanMilliseconds == 22000);
    REQUIRE(contexts[0].isoMaximumAcceptedSampleGapMilliseconds == 22000);
    const auto samples = database.measurementSamples(watchId, QStringLiteral("DU"), &error);
    REQUIRE(std::none_of(samples.cbegin(), samples.cend(), [](const WatchMeasurementSample& sample) {
        return sample.elapsedMilliseconds >= 43200000 && sample.elapsedMilliseconds <= 43220000;
    }));

    // Failure near the deadline preserves the prior good endpoint pair.
    const auto stale = capturePosition(database, watchId, testId,
        QStringLiteral("DU"), 80.0, 90.0, 0.2, 295.0, 260.0, start,
        day, 0, day - 22000, 43200000, 43220000);
    REQUIRE(stale.isoPromotionStatus == WatchIsoCapturePromotionStatus::ContinuityRejected);
    REQUIRE(database.isoTestById(watchId, testId, &test, &error));
    REQUIRE(test.results[0].averageRateSecondsPerDay == 25.0);
    REQUIRE(test.results[1].averageRateSecondsPerDay == 23.0);
}

void verifyIsoLifecycleAndCascade()
{
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("iso.sqlite"));

    WatchDatabase database;
    QString error;
    REQUIRE(database.open(path, &error));
    const qint64 watchId = createWatch(database);
    const auto ordinary = capturePosition(database, watchId, -1,
        QStringLiteral("DU"), 1.0, 2.0, 0.1, 280.0, 279.0,
        QDateTime::currentDateTimeUtc(), 10000);
    REQUIRE(ordinary.isoPromotionStatus == WatchIsoCapturePromotionStatus::NotIsoCapture);
    const qint64 isoTestId = database.createIsoTest(
        watchId, 60, QStringLiteral("14.1"), &error);
    REQUIRE(isoTestId > 0);
    REQUIRE(!database.hasIsoData(watchId, &error));
    REQUIRE(error.isEmpty());
    REQUIRE(database.createIsoTest(
                watchId, 60, QStringLiteral("14.1"), &error) < 0);

    const QStringList positions{
        QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
        QStringLiteral("CD"), QStringLiteral("CR"), QStringLiteral("CU")
    };
    const double rate0[]{9.1, 10.0, 8.3, 3.2, 7.2, 11.2};
    const double rateN[]{8.6, 11.7, 11.2, 2.6, 6.7, 11.1};
    const double amp0[]{298, 294, 287, 283, 287, 278};
    const double ampN[]{298, 286, 264, 268, 275, 279};
    const QDateTime base = QDateTime::currentDateTimeUtc();

    // A stopped-early run remains ordinary position history but must not
    // manufacture either ISO endpoint or replace an established ISO curve.
    const WatchPositionCaptureFinalizeResult earlyResult = capturePosition(
        database, watchId, isoTestId,
        positions[0], rate0[0], rateN[0], 0.0,
        amp0[0], ampN[0], base, 30000);
    REQUIRE(earlyResult.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::TargetNotReached);
    WatchIsoTest stored;
    REQUIRE(database.isoTestById(watchId, isoTestId, &stored, &error));
    REQUIRE(stored.summary.state == Isochronism::TestState::Active);
    REQUIRE(stored.results.isEmpty());
    REQUIRE(stored.curveSamples.isEmpty());

    for (int index = 0; index < positions.size(); ++index)
    {
        const WatchPositionCaptureFinalizeResult result = capturePosition(
            database, watchId, isoTestId,
            positions[index], rate0[index], rateN[index],
            index < 2 ? 0.0 : 0.1,
            amp0[index], ampN[index],
            base.addSecs(index * 90), 60000,
            0, -1, -1, -1, index == 0);
        REQUIRE(result.isoPromotionStatus
                == WatchIsoCapturePromotionStatus::Promoted);
        if (index == 0)
        {
            REQUIRE(database.isoTestById(
                watchId, isoTestId, &stored, &error));
            REQUIRE(stored.results.size() == 2);
            REQUIRE(stored.curveSamples.size() == 6);
            const double preservedZeroHourRate =
                stored.results.front().averageRateSecondsPerDay;

            // Invalidation overrides both early-stop and fresh-Nh acceptance.
            // Exercise a failed commit and reopen before retrying each case.
            const auto preservedResults = stored.results;
            const auto preservedCurve = stored.curveSamples;
            for (const qint64 duration : {59900LL, 60000LL, 60100LL})
            {
                capturePosition(database, watchId, isoTestId, positions[index],
                    35.0, 40.0, 0.5, 250.0, 220.0, base.addSecs(65),
                    duration, 0, -1, -1, -1, false, path);
                REQUIRE(database.isoTestById(watchId, isoTestId, &stored, &error));
                REQUIRE(stored.results.size() == preservedResults.size());
                REQUIRE(stored.curveSamples.size() == preservedCurve.size());
                for (qsizetype i = 0; i < stored.results.size(); ++i)
                    REQUIRE(stored.results[i].averageRateSecondsPerDay
                            == preservedResults[i].averageRateSecondsPerDay);
                for (qsizetype i = 0; i < stored.curveSamples.size(); ++i)
                    REQUIRE(stored.curveSamples[i].rateSecondsPerDay
                            == preservedCurve[i].rateSecondsPerDay);
            }

            const WatchPositionCaptureFinalizeResult rejectedRepeat =
                capturePosition(
                    database, watchId, isoTestId,
                    positions[index], 30.0, 40.0, 0.5,
                    250.0, 220.0, base.addSecs(70), 60000,
                    0, 54000);
            REQUIRE(rejectedRepeat.isoPromotionStatus
                    == WatchIsoCapturePromotionStatus::ContinuityRejected);
            REQUIRE(database.isoTestById(
                watchId, isoTestId, &stored, &error));
            REQUIRE(stored.results.size() == 2);
            REQUIRE(stored.curveSamples.size() == 6);
            REQUIRE(std::fabs(
                stored.results.front().averageRateSecondsPerDay
                    - preservedZeroHourRate) < 1.0e-12);
        }
    }

    REQUIRE(database.isoTestById(watchId, isoTestId, &stored, &error));
    REQUIRE(stored.summary.state == Isochronism::TestState::Complete);
    REQUIRE(stored.summary.zeroHourPositionCount == 6);
    REQUIRE(stored.summary.elapsedPositionCount == 6);
    REQUIRE(stored.results.size() == 12);
    REQUIRE(stored.curveSamples.size() == 36);
    REQUIRE(std::none_of(
        stored.curveSamples.cbegin(), stored.curveSamples.cend(),
        [](const WatchIsoCurveSample& sample)
        {
            return sample.rateSecondsPerDay > 20.0;
        }));

    std::vector<Isochronism::Measurement> measurements;
    for (const WatchIsoPositionResult& value : stored.results)
    {
        Isochronism::Measurement measurement;
        measurement.position = value.position.toStdString();
        measurement.phase = value.phase;
        measurement.rateSecondsPerDay = value.averageRateSecondsPerDay;
        measurement.beatErrorMilliseconds = value.averageBeatErrorMilliseconds;
        measurement.amplitudeDegrees = value.averageAmplitudeDegrees;
        measurement.durationMilliseconds = value.durationMilliseconds;
        measurement.sampleCount = value.sampleCount;
        measurements.push_back(measurement);
    }
    const Isochronism::Analysis analysis = Isochronism::analyze(measurements);
    REQUIRE(analysis.complete);
    REQUIRE(std::fabs(analysis.imSecondsPerDay - (-2.9)) < 1.0e-9);
    REQUIRE(std::fabs(analysis.pmaxSecondsPerDay - 8.0) < 1.0e-9);

    REQUIRE(database.hasIsoData(watchId, &error));

    // ISO history deletion is deliberately narrower than Watch Record
    // deletion. It accepts multi-selection, ignores duplicate/invalid IDs,
    // verifies watch ownership in SQL, cascades endpoint/curve rows, and must
    // retain the ordinary position captures produced by the same runs.
    const qint64 secondIsoTestId = database.createIsoTest(
        watchId, 60, QStringLiteral("14.1"), &error);
    REQUIRE(secondIsoTestId > 0);
    const WatchPositionCaptureFinalizeResult staleEndpoint = capturePosition(
        database, watchId, secondIsoTestId,
        positions[0], 2.0, 1.0, 0.0,
        290.0, 270.0, base.addSecs(700), 60000,
        0, 54000);
    REQUIRE(staleEndpoint.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::ContinuityRejected);
    REQUIRE(database.isoTestById(
        watchId, secondIsoTestId, &stored, &error));
    REQUIRE(stored.results.isEmpty());
    REQUIRE(stored.curveSamples.isEmpty());
    REQUIRE(database.abandonIsoTest(watchId, secondIsoTestId, &error));

    const qint64 thirdIsoTestId = database.createIsoTest(
        watchId, 60, QStringLiteral("14.1"), &error);
    REQUIRE(thirdIsoTestId > 0);
    const WatchPositionCaptureFinalizeResult internalGap = capturePosition(
        database, watchId, thirdIsoTestId,
        positions[1], 3.0, 2.0, 0.0,
        288.0, 269.0, base.addSecs(800), 60000,
        0, -1, 20000, 32000);
    REQUIRE(internalGap.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::Promoted);
    REQUIRE(internalGap.acceptedSampleGapCount == 1);
    REQUIRE(internalGap.acceptedSampleGapSpanMilliseconds == 14000);
    REQUIRE(internalGap.maximumAcceptedSampleGapMilliseconds > 10000);
    REQUIRE(database.isoTestById(
        watchId, thirdIsoTestId, &stored, &error));
    REQUIRE(stored.results.size() == 2);
    REQUIRE(!stored.curveSamples.isEmpty());

    const qint64 otherWatchId = createWatch(database);
    int deletedCount = -1;
    REQUIRE(database.deleteIsoTests(
        otherWatchId, QVector<qint64>{isoTestId}, &deletedCount, &error));
    REQUIRE(deletedCount == 0);
    REQUIRE(database.isoTestById(
        watchId, isoTestId, &stored, &error));

    REQUIRE(database.deleteIsoTests(
        watchId,
        QVector<qint64>{isoTestId, secondIsoTestId, isoTestId, -1},
        &deletedCount, &error));
    REQUIRE(deletedCount == 2);
    REQUIRE(!database.isoTestById(
        watchId, isoTestId, &stored, &error));
    REQUIRE(!database.isoTestById(
        watchId, secondIsoTestId, &stored, &error));
    REQUIRE(database.isoTestById(
        watchId, thirdIsoTestId, &stored, &error));
    REQUIRE(database.isoTestSummaries(watchId, &error).size() == 1);
    REQUIRE(!database.positionSummaries(watchId, &error).isEmpty());

    REQUIRE(database.deleteIsoTests(
        watchId, QVector<qint64>{thirdIsoTestId}, &deletedCount, &error));
    REQUIRE(deletedCount == 1);
    REQUIRE(!database.hasIsoData(watchId, &error));
    REQUIRE(database.isoTestSummaries(watchId, &error).isEmpty());
    REQUIRE(!database.positionSummaries(watchId, &error).isEmpty());

    // A late first sample must leave this new test without reportable ISO
    // data. The rejected capture is retained only as ordinary position history.
    const qint64 cascadeIsoTestId = database.createIsoTest(
        watchId, 60, QStringLiteral("14.1"), &error);
    REQUIRE(cascadeIsoTestId > 0);
    const WatchPositionCaptureFinalizeResult lateInitial = capturePosition(
        database, watchId, cascadeIsoTestId,
        positions[2], 4.0, 3.0, 0.1,
        285.0, 265.0, base.addSecs(900), 60000,
        31000);
    REQUIRE(lateInitial.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::ContinuityRejected);
    REQUIRE(!database.hasIsoData(watchId, &error));
    REQUIRE(error.isEmpty());
    REQUIRE(database.isoTestById(
        watchId, cascadeIsoTestId, &stored, &error));
    REQUIRE(stored.summary.state == Isochronism::TestState::Active);
    REQUIRE(stored.results.isEmpty());
    REQUIRE(stored.curveSamples.isEmpty());

    // Populate real endpoint/curve rows before checking the independent
    // watch->test->endpoint/curve cascade. Deleting an empty test would not
    // exercise child-row cleanup.
    const WatchPositionCaptureFinalizeResult cascadeCapture = capturePosition(
        database, watchId, cascadeIsoTestId,
        positions[2], 4.0, 3.0, 0.1,
        285.0, 265.0, base.addSecs(1000), 60000);
    REQUIRE(cascadeCapture.isoPromotionStatus
            == WatchIsoCapturePromotionStatus::Promoted);
    REQUIRE(database.isoTestById(
        watchId, cascadeIsoTestId, &stored, &error));
    REQUIRE(stored.results.size() == 2);
    REQUIRE(stored.curveSamples.size() == 6);
    REQUIRE(database.hasIsoData(watchId, &error));
    REQUIRE(error.isEmpty());
    REQUIRE(database.deleteWatch(watchId, &error));
    REQUIRE(!database.hasIsoData(watchId, &error));
    REQUIRE(database.isoTestSummaries(watchId, &error).isEmpty());

    database.close();
    const QString inspectConnection = QStringLiteral("iso-schema-inspect");
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(
            QStringLiteral("QSQLITE"), inspectConnection);
        sql.setDatabaseName(path);
        REQUIRE(sql.open());
        QSqlQuery query(sql);
        REQUIRE(query.exec(QStringLiteral("PRAGMA user_version")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 51);
        REQUIRE(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM iso_tests")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 0);
        REQUIRE(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM iso_position_results")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 0);
        REQUIRE(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM iso_curve_samples")));
        REQUIRE(query.next());
        REQUIRE(query.value(0).toInt() == 0);
        sql.close();
    }
    QSqlDatabase::removeDatabase(inspectConnection);
}
}

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    try
    {
        verifyIsoLifecycleAndCascade();
        verifyOvernightGapRecovery();
        std::cout << "IsochronismPersistenceTests: PASS\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "IsochronismPersistenceTests: FAIL: " << error.what() << '\n';
        return 1;
    }
}
