#include "WatchRecords/WatchDatabase.h"
#include "WatchRecords/WatchRecordsPdfPowerReserve.h"
#include "WatchRecords/WatchRecordsPdfReportCharts.h"
#include "PowerReserve/PowerReserveStorage.h"

#include <QDir>
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}
void noError(const QString& error)
{
    if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
}

qint64 createWatch(WatchDatabase& database, const QString& brand)
{
    WatchRecord record;
    record.ownerName = QStringLiteral("PDF regression fixture");
    record.brand = brand;
    record.recordDate = QDate(2026, 9, 14);
    record.type = QStringLiteral("Men's watch");
    QString error;
    const auto id = database.saveWatch(record, &error);
    noError(error);
    require(id > 0, "watch creation failed");
    return id;
}

PowerReserve::Run createTest(WatchDatabase& database, qint64 watchId,
                              PowerReserve::State state, bool withPoints)
{
    PowerReserve::Run run;
    run.watchId = watchId;
    run.position = QStringLiteral("DU");
    run.startedUtc = QDateTime::fromString(QStringLiteral("2026-09-13T23:59:00Z"), Qt::ISODate);
    run.updatedUtc = run.startedUtc;
    run.expectedMilliseconds = 72000; // Fractional-hour regression: 0.02 h.
    // Historical acquisition settings retain their original version when
    // exported by the newer application.
    run.metadataJson = QStringLiteral(
        "{\"format_version\":1,\"application_version\":\"15.4\",\"input_device\":\"Mic <fixture> & test\","
        "\"input_mode\":\"LIVE\",\"integration\":\"10 s\",\"configured_bph\":28800,"
        "\"bph_mode\":\"Manual\",\"lift_angle_degrees\":52,\"nominal_sample_rate_hz\":48000,"
        "\"effective_sample_rate_hz\":48000.25,\"clock_correction_applied\":true,"
        "\"calibration_id\":\"fixture\",\"high_pass_hz\":500,\"electrical_noise_filter\":false,"
        "\"trend_bucket_ms\":10000,\"confirmation_ms\":180000}");
    QString error;
    run.id = database.createPowerReserveRun(run, &error);
    noError(error);
    require(run.id > 0, "test creation failed");
    run.state = state;
    run.lastBeatMilliseconds = withPoints ? 72000 : -1;
    run.observedMilliseconds = withPoints ? 252000 : 30000;
    run.elapsedMilliseconds = withPoints ? 253000 : 31000;
    run.coveredMilliseconds = withPoints ? 57000 : 0;
    run.accumulatedSeconds = withPoints ? -0.010 : 0;
    run.gapCount = withPoints ? 2 : 0;
    run.gapMilliseconds = withPoints ? 15000 : 0;
    run.updatedUtc = run.startedUtc.addMSecs(run.elapsedMilliseconds);
    run.endedUtc = run.updatedUtc;
    run.reason = QStringLiteral("Fixture <reason> & retained");
    PowerReserve::Checkpoint checkpoint;
    checkpoint.run = run;
    if (withPoints)
    {
        checkpoint.points = {{5000, -20, 290, 0}, {10000, -18, 280, -0.001},
                             {20000, -16, 270, -0.001}, {30000, -14, 250, -0.003},
                             {72000, -12, 190, -0.010}};
        checkpoint.gaps = {{0, 5000}, {10000, 20000}};
    }
    const QString connection = QStringLiteral("power-reserve-pdf-fixture-writer");
    {
        auto sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(database.databaseFilePath());
        require(sql.open(), "fixture SQL connection failed");
        require(PowerReserve::saveCheckpoint(sql, checkpoint, &error), "checkpoint failed");
        noError(error);
        sql.close();
    }
    QSqlDatabase::removeDatabase(connection);
    return run;
}

QString normalizedPdfText(const QString& text)
{
    // PDF font shaping may extract "fi" as a single ligature, and table cells
    // can wrap differently across platforms. Compare the words after Unicode
    // compatibility normalization and whitespace folding, retaining negation.
    return text.normalized(QString::NormalizationForm_KC).simplified();
}

void pdfTextNormalizationTests()
{
    const QString expected = QStringLiteral("Not confirmed (partial observation)");
    for (const QString& extracted : {
             expected,
             QStringLiteral("Not con\uFB01rmed (partial observation)"),
             QStringLiteral("Not\nconfirmed (partial\nobservation)"),
             QStringLiteral("  Not\u00A0con\uFB01rmed\t(partial\r\nobservation)\f ")})
    {
        require(normalizedPdfText(extracted) == expected,
                "PDF comparison changed the meaning of a wrapped/ligature partial label");
    }
    for (const QString& extracted : {
             QStringLiteral("Confirmed"), QStringLiteral("Con\uFB01rmed"),
             QStringLiteral("Not determined; confirmed stop"), QStringLiteral("Not unconfirmed")})
    {
        require(!normalizedPdfText(extracted).contains(QStringLiteral("Not confirmed")),
                "PDF comparison fabricated the partial-observation label");
    }
    require(normalizedPdfText(QStringLiteral(" \n\t\f")).isEmpty(),
            "PDF comparison fabricated text from an empty page");
}

void requirePdfText(const QString& text, const QString& expected, const char* message)
{
    if (text.contains(expected))
        return;
    throw std::runtime_error(QStringLiteral(
        "%1\nExpected normalized PDF text: %2\nExtracted text (first 2000 characters):\n%3")
        .arg(QString::fromUtf8(message), expected, text.left(2000)).toStdString());
}

QString pdfText(const QString& path, const QString& tool)
{
    // Poppler is optional on developer machines; the HTML/model checks and
    // PDF creation still run without it. main() reports that skip explicitly.
    if (tool.isEmpty()) return {};
    QProcess process;
    process.start(tool, {QStringLiteral("-enc"), QStringLiteral("UTF-8"),
                        QStringLiteral("-nopgbrk"), path, QStringLiteral("-")});
    require(process.waitForFinished(30000) && process.exitStatus() == QProcess::NormalExit
                && process.exitCode() == 0,
            "PDF text extraction failed");
    const QString text = normalizedPdfText(QString::fromUtf8(process.readAllStandardOutput()));
    // An installed extractor returning no content is a failure, not a skip.
    require(!text.isEmpty(), "pdftotext succeeded but returned no report text");
    return text;
}

void tests(const QString& databasePath, const QString& outputDirectory,
           const QString& pdfTextTool)
{
    WatchDatabase database;
    QString error;
    require(database.open(databasePath, &error), "database open failed");
    noError(error);
    const auto watchId = createWatch(database, QStringLiteral("Power Reserve Fixture"));
    const auto otherWatch = createWatch(database, QStringLiteral("Empty Fixture"));
    const auto completed = createTest(database, watchId, PowerReserve::State::Completed, true);
    const auto partial = createTest(database, watchId, PowerReserve::State::Interrupted, true);
    const auto history = database.powerReserveRuns(watchId, &error);
    noError(error);
    require(history.size() == 2, "history count changed");

    WatchRecordsPdfReportOptions options;
    QVector<PowerReserve::Run> selected;
    require(WatchRecordsPdf::selectPowerReserveTests(history, options, &selected, &error), "latest selection failed");
    require(selected.size() == 1 && selected.front().id == partial.id,
            "Latest Test skipped a partial observation");
    options.powerReserveTestSelection = WatchRecordsPowerReserveTestSelection::AllTests;
    require(WatchRecordsPdf::selectPowerReserveTests(history, options, &selected, &error), "all selection failed");
    require(selected.size() == 2 && selected.front().id == completed.id && selected.back().id == partial.id,
            "history is not chronological");
    options.powerReserveTestSelection = WatchRecordsPowerReserveTestSelection::SelectedTests;
    options.selectedPowerReserveTestIds = {completed.id, completed.id};
    require(WatchRecordsPdf::selectPowerReserveTests(history, options, &selected, &error), "subset selection failed");
    require(selected.size() == 1, "duplicate selections duplicated a test");
    options.selectedPowerReserveTestIds = {completed.id, partial.id + 999};
    require(!WatchRecordsPdf::selectPowerReserveTests(history, options, &selected, &error)
                && selected.isEmpty(), "missing selection silently replaced");

    const auto crown = WatchAnalysis::PositionNomenclature::Crown;
    const QString completedHtml = WatchRecordsPdf::powerReserveTestsHtml({completed}, crown);
    require(completedHtml.contains(QStringLiteral("0:01:12 (0.020 h)")), "fractional reserve lost");
    require(completedHtml.contains(QStringLiteral("-0.010 s (measured intervals only)")), "negative estimate lost");
    require(completedHtml.contains(QStringLiteral("Mic &lt;fixture&gt; &amp; test")), "device name is not escaped");
    require(completedHtml.contains(QStringLiteral("Fixture &lt;reason&gt; &amp; retained")), "reason is not escaped");
    const QString partialHtml = WatchRecordsPdf::powerReserveTestsHtml({partial}, crown);
    require(partialHtml.contains(QStringLiteral("Not confirmed (partial observation)")), "partial certified a stop");
    auto inconsistent = completed;
    inconsistent.observedMilliseconds = inconsistent.lastBeatMilliseconds;
    require(!WatchRecordsPdf::powerReserveStopConfirmed(inconsistent), "inconsistent completion certified");

    std::vector<PowerReserve::Point> points;
    require(database.powerReserveReportPoints(watchId, completed.id, &points, &error), "trend read failed");
    noError(error);
    require(points.size() == 6 && std::isnan(points[2].rate), "stored gap is not preserved");
    require(points.back().milliseconds == 72000 && points.back().accumulatedSeconds == -0.010,
            "stored endpoint or integral changed");
    const QImage chart = WatchRecordsPdf::renderPowerReserveTrends(completed, points, QStringLiteral("DU"));
    require(!chart.isNull() && chart.size() == QSize(1800, 1420), "trend chart unavailable");
    const QImage partialChart = WatchRecordsPdf::renderPowerReserveTrends(partial, points, QStringLiteral("DU"));
    bool confirmedMarker = false;
    for (int y = 135; y < 415; ++y)
    {
        for (int x = 145; x < 1655; ++x)
        {
            confirmedMarker = confirmedMarker || chart.pixelColor(x, y) == QColor(QStringLiteral("#B91C1C"));
            require(partialChart.pixelColor(x, y) != QColor(QStringLiteral("#B91C1C")),
                    "partial trend has a confirmed-stop marker");
        }
        // This interval lies strictly inside the stored 10-20 s gap on the
        // first panel's 253 s full-observation axis. No blue line may bridge it.
        for (int x = 220; x <= 250; ++x)
            require(chart.pixelColor(x, y) != QColor(QStringLiteral("#0072B2")),
                    "printed rate line bridges a stored gap");
    }
    require(confirmedMarker, "confirmed trend lacks its stopping marker");
    require(database.powerReserveReportPoints(watchId, completed.id, &points, &error, 8), "bounded read failed");
    require(points.size() <= 16, "trend output is unbounded");
    require(!database.powerReserveReportPoints(otherWatch, completed.id, &points, &error),
            "cross-watch trend read accepted");

    const auto exportFixture = [&](const QString& name, const WatchRecordsPdfReportOptions& choice) {
        const QString path = QDir(outputDirectory).filePath(name);
        require(WatchRecordsPdfReportExporter::exportActiveWatch(&database, watchId, crown, path, choice, &error),
                "Power Reserve-only PDF export failed");
        noError(error);
        QFile file(path);
        require(file.open(QIODevice::ReadOnly) && file.read(5) == QByteArray("%PDF-"), "invalid PDF output");
        return pdfText(path, pdfTextTool);
    };
    options = {};
    const QString latestText = exportFixture(QStringLiteral("latest_partial.pdf"), options);
    if (!latestText.isEmpty())
    {
        requirePdfText(latestText, QStringLiteral("Power Reserve Analysis"), "PDF lacks Power Reserve section");
        requirePdfText(latestText, QStringLiteral("Not confirmed"),
                       "PDF text is missing the partial-observation label");
        require(!latestText.contains(QStringLiteral("All-Position Results")), "Power Reserve-only report includes positional section");
    }
    options.powerReserveTestSelection = WatchRecordsPowerReserveTestSelection::AllTests;
    exportFixture(QStringLiteral("all_tests.pdf"), options);
    options.powerReserveTestSelection = WatchRecordsPowerReserveTestSelection::SelectedTests;
    options.selectedPowerReserveTestIds = {completed.id};
    exportFixture(QStringLiteral("completed_only.pdf"), options);
    const auto noSignal = createTest(database, watchId, PowerReserve::State::Stopped, false);
    require(database.powerReserveReportPoints(watchId, noSignal.id, &points, &error) && points.empty(),
            "no-signal observation invented trend data");
    options = {};
    const QString noSignalText = exportFixture(QStringLiteral("no_initial_ticking.pdf"), options);
    if (!noSignalText.isEmpty())
        requirePdfText(noSignalText, QStringLiteral("Not established"),
                       "PDF text is missing the no-initial-ticking label");
    require(!WatchRecordsPdfReportExporter::exportActiveWatch(&database, otherWatch, crown,
        QDir(outputDirectory).filePath(QStringLiteral("empty_should_not_exist.pdf")), options, &error),
        "empty watch exported a report");
    require(database.positionSummaries(watchId, &error).isEmpty(), "report modified positional history");
    require(database.powerReserveRuns(watchId, &error).size() == 3, "report modified test history");

    const auto addPosition = [&](qint64 id) {
        const QDateTime start = completed.startedUtc;
        WatchPositionTestContext context;
        context.metadataAvailable = true;
        context.positionMode = 6;
        context.applicationVersion = QStringLiteral("15.4");
        context.inputMode = QStringLiteral("LIVE");
        const auto capture = database.beginPositionCapture(id, QStringLiteral("DU"), start, context, &error);
        require(capture > 0, "ordinary position fixture failed");
        QVector<WatchMeasurementSample> samples;
        for (int index = 1; index <= 10; ++index)
        {
            WatchMeasurementSample sample;
            sample.elapsedMilliseconds = index * 1000;
            sample.recordedAtUtc = start.addMSecs(sample.elapsedMilliseconds);
            sample.rateSecondsPerDay = index * 0.1;
            sample.amplitudeDegrees = 280;
            sample.beatErrorMilliseconds = 0.1;
            samples.push_back(sample);
        }
        require(database.appendPositionCaptureSamples(capture, samples, &error), "ordinary samples failed");
        require(database.finalizePositionCapture(capture, start.addSecs(10), 10000, &error), "ordinary finalization failed");
        noError(error);
    };
    addPosition(watchId);
    const QString mixedText = exportFixture(QStringLiteral("mixed_position_power_reserve.pdf"), options);
    if (!mixedText.isEmpty())
    {
        requirePdfText(mixedText, QStringLiteral("Power Reserve Analysis"), "mixed report lost Power Reserve data");
        requirePdfText(mixedText, QStringLiteral("Overall Statistics"), "mixed report lost position statistics");
    }
    addPosition(otherWatch);
    const QString standardPath = QDir(outputDirectory).filePath(QStringLiteral("standard_only.pdf"));
    require(WatchRecordsPdfReportExporter::exportActiveWatch(&database, otherWatch, crown, standardPath, options, &error),
            "standard-only export regressed");
    require(!pdfText(standardPath, pdfTextTool).contains(QStringLiteral("Power Reserve Analysis")),
            "standard-only report acquired a Power Reserve section");
    require(database.validateIntegrity(&error), "database integrity failed");
    noError(error);
}
} // namespace

int main(int argc, char** argv)
{
    QGuiApplication application(argc, argv);
    QCoreApplication::setApplicationVersion(QStringLiteral("15.5"));
    try
    {
        // These cases also run when Poppler is absent, including on Windows.
        pdfTextNormalizationTests();
        const QString pdfTextTool = QStandardPaths::findExecutable(QStringLiteral("pdftotext"));
        std::cout << (pdfTextTool.isEmpty()
            ? "SKIP: extracted PDF text checks (pdftotext not installed); normalization, HTML, chart and PDF creation checks still run.\n"
            : "Extracted PDF text checks enabled (pdftotext, UTF-8).\n");
        QTemporaryDir temporary;
        require(temporary.isValid(), "temporary directory failed");
        const QString output = argc > 1 ? QString::fromLocal8Bit(argv[1]) : temporary.path();
        require(QDir().mkpath(output), "unable to create fixture output directory");
        tests(temporary.filePath(QStringLiteral("report.sqlite")), output, pdfTextTool);
        std::cout << "Power Reserve report database, selection, HTML and PDF tests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
