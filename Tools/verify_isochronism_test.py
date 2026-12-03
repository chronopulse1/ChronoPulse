#!/usr/bin/env python3
"""Source-contract checks for the compact ChronoPulse ISO test feature."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def text(relative_path: str) -> str:
    return (ROOT / relative_path).read_text(encoding="utf-8")


def main() -> int:
    cmake = text("CMakeLists.txt")
    main_h = text("MainWindow.h")
    main_cpp = text("MainWindow.cpp")
    database_h = text("WatchRecords/WatchDatabase.h")
    database_cpp = text("WatchRecords/WatchDatabase.cpp")
    model_h = text("Isochronism/IsochronismModel.h")
    model_cpp = text("Isochronism/IsochronismModel.cpp")
    history_h = text("Isochronism/IsochronismTestHistoryDialog.h")
    history_cpp = text("Isochronism/IsochronismTestHistoryDialog.cpp")
    widget_cpp = text("Isochronism/IsochronismWidget.cpp")
    plot_cpp = text("Isochronism/IsochronismPlotWidget.cpp")
    plot_data_cpp = text("Isochronism/IsochronismPlotData.cpp")
    aggregator_h = text("Isochronism/IsochronismCurveAggregator.h")
    aggregator_cpp = text("Isochronism/IsochronismCurveAggregator.cpp")
    report_h = text("WatchRecords/WatchRecordsPdfReportExporter.h")
    report_cpp = text("WatchRecords/WatchRecordsPdfReportExporter.cpp")
    report_charts_cpp = text("WatchRecords/WatchRecordsPdfReportCharts.cpp")
    records_widget_cpp = text("WatchRecords/WatchRecordsWidget.cpp")
    model_tests = text("Tests/IsochronismModelTests.cpp")
    persistence_tests = text("Tests/IsochronismPersistenceTests.cpp")
    aggregator_tests = text("Tests/IsochronismCurveAggregatorTests.cpp")

    for source in (
        "Isochronism/IsochronismModel.cpp",
        "Isochronism/IsochronismCurveAggregator.cpp",
        "Isochronism/IsochronismPlotData.cpp",
        "Isochronism/IsochronismPlotWidget.cpp",
        "Isochronism/IsochronismTestHistoryDialog.cpp",
        "Isochronism/IsochronismWidget.cpp",
        "Tests/IsochronismModelTests.cpp",
        "Tests/IsochronismPersistenceTests.cpp",
        "Tests/IsochronismCurveAggregatorTests.cpp",
    ):
        require(source in cmake, f"CMake does not build {source}")

    require("Isochronism" in main_h and "MeasurementRunType::Isochronism" in main_cpp,
            "MainWindow does not latch a distinct ISO run contract")
    require("BuildPositionTestContext" in main_cpp
            and "context.isoTestId" in main_cpp
            and "context.isoPhase" in main_cpp,
            "ISO test identity is not attached to staged position capture")
    require("positionSetDefinition(6).positions" in main_cpp
            and "context.positionMode = 6" in main_cpp,
            "ISO does not use the established six-position rail/metadata contract")

    for token in ("DU", "DD", "CL", "CD", "CR", "CU"):
        require(f'"{token}"' in model_h, f"required ISO position missing: {token}")
    require('cleaned != "CR"' in model_cpp,
            "NIHS Im must omit physical 12H/ChronoPulse CR")
    require("fullyWound.rateSecondsPerDay" in model_cpp
            and "afterElapsed.rateSecondsPerDay" in model_cpp,
            "per-position 0h-Nh calculation is missing")
    for characteristic in (
        "ieSecondsPerDay", "imSecondsPerDay", "imStarSecondsPerDay",
        "dxRateSecondsPerDay", "dxBeatErrorMilliseconds",
        "dxAmplitudeDegrees", "pmaxSecondsPerDay",
    ):
        require(characteristic in model_h and characteristic in model_cpp,
                f"ISO characteristic is not implemented: {characteristic}")

    require("constexpr int kSchemaVersion = 51" in database_cpp,
            "watch database schema is not version 51")
    require("migrateSchema48To49" in database_h and "migrateSchema48To49" in database_cpp,
            "schema 48-to-49 migration is missing")
    for table in ("iso_tests", "iso_position_results", "iso_curve_samples"):
        require(table in database_cpp, f"ISO persistence table missing: {table}")
    require("mDatabase.transaction()" in database_cpp
            and "Unable to save an ISO endpoint" in database_cpp
            and "Unable to save an ISO curve point" in database_cpp,
            "ISO promotion is not protected by position finalization transaction")
    require("durationMilliseconds < isoTargetDurationMilliseconds" in database_cpp
            and "ORDER BY elapsed_ms %1" in database_cpp,
            "continuous run target gate or endpoint extraction is missing")
    require("assessCaptureTimeline" in model_h
            and "kDiagnosticSampleGapMilliseconds" in model_h
            and "assessCaptureTimeline(" in database_cpp
            and "ContinuityRejected" in database_cpp,
            "ISO endpoint freshness/continuity promotion gate is incomplete")
    require("mProcessSamplesPrevSync" in main_cpp
            and "isoCapture && !mProcessSamplesPrevSync" in main_cpp,
            "ISO persistence does not require current detector synchronization")
    recovery_body = main_cpp.split("void MainWindow::SuspendContinuousIntegrationForSignalLoss()", 1)[1].split(
        "void MainWindow::CheckForNoData()", 1)[0]
    require("MeasurementRunType::Isochronism" in recovery_body
            and "invalidateIntegrationWindow()" in recovery_body,
            "ISO signal recovery must use integration-only invalidation")
    for forbidden in ("RestartPositionCaptureForReset", "mMeasurementPhaseElapsed.restart",
                      "mPositionCaptureElapsed.restart", "beginLiveCapture", "Reset();"):
        require(forbidden not in recovery_body,
                f"ISO signal recovery must preserve its acquisition reference: {forbidden}")
    no_data_body = main_cpp.split("void MainWindow::CheckForNoData()", 1)[1].split(
        "void MainWindow::ResetDeviationCollectionGate", 1)[0]
    require(no_data_body.index("MeasurementRunType::Isochronism")
            < no_data_body.index("RestartMeasurementEpoch("),
            "ISO silence must recover without restarting the measurement epoch")
    require("isoAcceptedSampleGapCount" in database_cpp
            and "isoMaximumAcceptedSampleGapMilliseconds" in database_cpp,
            "ISO accepted-result gap diagnostics must be persisted")
    require("isoInvalidationReason" in database_h
            and "invalidateIsoPositionCapture" in database_cpp
            and "WatchIsoCapturePromotionStatus::Invalidated" in database_cpp,
            "durable ISO invalidation contract is missing")
    finalize_body = database_cpp.split("bool WatchDatabase::finalizePositionCapture(", 1)[1]
    require(finalize_body.index("!finalizedContext.isoInvalidationReason.isEmpty()")
            < finalize_body.index("durationMilliseconds < isoTargetDurationMilliseconds"),
            "ISO invalidation must precede target and freshness acceptance")
    retry_body = main_cpp.split("bool MainWindow::TryFinalizePendingPositionCapture(", 1)[1].split(
        "bool MainWindow::ResolvePendingPositionCapture", 1)[0]
    require(retry_body.index("invalidateIsoPositionCapture(")
            < retry_body.index("finalizePositionCapture("),
            "save retries must persist invalidation before finalization")
    require("fail_iso_test_save" in persistence_tests
            and "59900LL, 60000LL, 60100LL" in persistence_tests
            and "database.open(invalidationRetryPath" in persistence_tests,
            "ISO invalidation retry/reopen boundary coverage is missing")
    require("CurveSampleAggregator" in aggregator_h
            and "robustMean" in aggregator_cpp
            and "liveCurveAggregator_.add" in widget_cpp
            and "CurveSampleAggregator aggregator" in database_cpp,
            "live and stored ISO curves do not share robust bucket aggregation")
    require("kSettlingMilliseconds" in model_h
            and "settlingMilliseconds()" in main_cpp,
            "one-minute pre-0h settling contract is missing")

    require("deleteIsoTests" in database_h and "deleteIsoTests" in database_cpp,
            "scoped ISO history deletion API is missing")
    require("DELETE FROM iso_tests WHERE id=:test_id AND watch_id=:watch_id"
            in database_cpp,
            "ISO deletion is not scoped to the selected watch")
    require("Unable to commit ISO test deletion" in database_cpp,
            "ISO deletion is not transactional")
    require("Delete Selected" in history_cpp
            and "ExtendedSelection" in history_cpp
            and "deleteRequested" in history_h,
            "multi-select ISO history management is incomplete")
    require("standard-position measurements" in widget_cpp
            and "testIds.contains(activeTestId_)" in widget_cpp,
            "ISO delete confirmation or displayed-test reset is missing")
    require("displayStoredTest" in widget_cpp
            and "deleteStoredTests" in widget_cpp,
            "ISO history actions were not extracted into named widget methods")

    for label in (
        "Isochronism (ISO) Measurement", "Elapsed Target", "New Test",
        "Manage Tests", "Rate (s/d) vs Amplitude", "Continuous Run Endpoints",
        "Export Image",
    ):
        require(label in widget_cpp, f"compact ISO UI element missing: {label}")
    require("Position" in widget_cpp and "Rate 0h" in widget_cpp
            and "Amp Nh" in widget_cpp and "ISO" in widget_cpp,
            "0h/Nh position comparison columns are incomplete")
    require("kAmplitudeBinWidth = 5.0" in plot_data_cpp
            and "selectStableRawPoints" in plot_data_cpp
            and "Isochronism::buildPlotData" in plot_cpp
            and "zeroLine" in plot_cpp
            and "setRange" in plot_cpp,
            "ISO plot binning, zero reference, or auto range is missing")

    require("WatchRecordsIsoTestSelection" in report_h
            and "selectedIsoTestIds" in report_h,
            "PDF report ISO history-selection contract is missing")
    require("isoTestSummaries" in report_cpp
            and "isoTestById" in report_cpp
            and "Isochronism Analysis" in report_cpp
            and "Position Endpoints" in report_cpp
            and "ISO Characteristics" in report_cpp,
            "PDF report does not load and render stored ISO tests")
    require("renderIsochronismCurve" in report_charts_cpp
            and "buildPlotData" in report_charts_cpp,
            "PDF ISO graph does not use the shared plot-data contract")
    require("mHasStoredIsoData" in records_widget_cpp
            and "Selected Tests" in records_widget_cpp
            and "Mode::SelectForReport" in records_widget_cpp,
            "Watch Records does not expose ISO report selection")
    require("SelectForReport" in history_h
            and "Use Selected Tests" in history_cpp,
            "ISO history dialog cannot select a report subset")

    require("Witschi" in model_tests and "analysis.complete" in model_tests,
            "ISO calculation regression test does not cover the published example")
    require("TestState::Active" in persistence_tests
            and "durationMilliseconds" in persistence_tests
            and "curveSamples.size() == 36" in persistence_tests
            and "ContinuityRejected" in persistence_tests
            and "deleteIsoTests" in persistence_tests
            and "positionSummaries" in persistence_tests
            and "toInt() == 51" in persistence_tests,
            "ISO persistence regression coverage is incomplete")
    require("verifyLoneRateOutlierIsRejected" in aggregator_tests
            and "verifyAbsoluteRateIsNotCensored" in aggregator_tests,
            "robust ISO aggregation regression coverage is incomplete")

    require((ROOT / "Documents/SupportingDocuments/IsochronismTestDesignAndBehavior.md").is_file(),
            "ISO design documentation is missing")
    require((ROOT / "Documents/SupportingDocuments/ChronoPulse_v14.1_ISO_Curve_Robustness_ReleaseNotes.md").is_file(),
            "v14.1 ISO robustness release notes are missing")

    print("Isochronism source contract: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
