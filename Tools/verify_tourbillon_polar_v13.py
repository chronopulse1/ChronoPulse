#!/usr/bin/env python3
"""Static source-contract checks for the ChronoPulse v13.0 Polar feature."""

from pathlib import Path
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]


def text(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        print(f"FAIL: {message}", file=sys.stderr)
        raise SystemExit(1)


def main() -> None:
    main_cpp = text("MainWindow.cpp")
    main_h = text("MainWindow.h")
    config_policy = text("TourbillonPolar/TourbillonPolarConfigPolicy.h")
    model_h = text("TourbillonPolar/TourbillonPolarModel.h")
    model_cpp = text("TourbillonPolar/TourbillonPolarModel.cpp")
    widget_h = text("TourbillonPolar/TourbillonPolarWidget.h")
    widget_cpp = text("TourbillonPolar/TourbillonPolarWidget.cpp")
    history_h = text("TourbillonPolar/TourbillonRunHistoryDialog.h")
    history_cpp = text("TourbillonPolar/TourbillonRunHistoryDialog.cpp")
    plot_h = text("TourbillonPolar/TourbillonPolarPlotWidget.h")
    plot_cpp = text("TourbillonPolar/TourbillonPolarPlotWidget.cpp")
    renderer_h = text("TourbillonPolar/TourbillonPolarPlotRenderer.h")
    renderer_cpp = text("TourbillonPolar/TourbillonPolarPlotRenderer.cpp")
    positions_h = text("TourbillonPolar/TourbillonPolarPositions.h")
    movement_h = text("MovementType.h")
    database_h = text("WatchRecords/WatchDatabase.h")
    database_cpp = text("WatchRecords/WatchDatabase.cpp")
    pdf_exporter_h = text("WatchRecords/WatchRecordsPdfReportExporter.h")
    pdf_exporter = text("WatchRecords/WatchRecordsPdfReportExporter.cpp")
    records_widget_h = text("WatchRecords/WatchRecordsWidget.h")
    records_widget = text("WatchRecords/WatchRecordsWidget.cpp")
    persistence_tests = text("Tests/TourbillonPersistenceTests.cpp")
    design_doc = text("Documents/SupportingDocuments/TourbillonPolarDesignAndBehavior.md")
    cmake = text("CMakeLists.txt")

    checks = [
        (text("ChronoPulseVersion").strip() == "13.0", "ChronoPulseVersion is not 13.0"),
        ("TourbillonPolar" in model_h and "class Model" in model_h,
         "Qt-independent Polar model is missing"),
        ("#include <Q" not in model_h and "#include <Q" not in model_cpp,
         "Polar numerical model unexpectedly depends on Qt"),
        ("kMaximumMeasurementSeconds = 60 * 60" in config_policy
         and "maximumRotationsForPeriod" in config_policy
         and "isValidRotationCount" in config_policy
         and "isValidRotationDirection" in config_policy,
         "shared one-hour Tourbillon rotation-count policy is missing"),
        ("maximumRotationsForPeriod" in widget_cpp
         and "updateRotationCountRange" in widget_cpp,
         "Polar rotation-count UI does not follow the selected cage period"),
        ("beatsPerRevolution" in model_cpp and "referenceBph_" in model_cpp,
         "beat-derived cage phase is missing"),
        ("RotationDirection::CounterClockwise" in model_cpp,
         "CCW phase handling is missing"),
        ("24, 30, 60, 120, 180, 240" in config_policy,
         "supported Witschi cage periods are missing"),
        ("supportedRotationTimes()" in model_h
         and "Model::supportedRotationTimes()" in widget_cpp
         and "kSupportedRotationTimes" in config_policy,
         "rotation-period list is not centralized in the shared Polar policy"),
        ("binWidthDegrees = 5.0" in model_h,
         "5-degree default angular bins are missing"),
        ("p000" in model_h and "p090" in model_h and "p180" in model_h
         and "p270" in model_h and "xv" in model_h and "xp" in model_h,
         "Polar summary contract is incomplete"),
        ("enum class PlotMode" in model_h and "CurrentWithHistory" in model_h,
         "dual Polar plot modes are missing"),
        ("struct HistoryPoint" in model_h and "history_.push_back" in model_cpp,
         "chronological unaveraged Polar history is missing"),
        ("terminal P000" in model_cpp and "return IngestStatus::Completed" in model_cpp,
         "terminal P000 double-count protection is missing"),
        ("MeasurementRunType" in main_h and "TourbillonPolar" in main_h,
         "latched Polar run type is missing"),
        ("enum class MovementType" in movement_h
         and "movementTypeFromStorageValue" in movement_h
         and "ChronoPulse::MovementType" in database_h
         and "ChronoPulse::MovementType::Tourbillon" in main_cpp,
         "shared typed Movement Type contract is missing"),
        ("movementType == 1" not in main_cpp
         and "movementType == 1" not in database_cpp
         and "movementType == 0" not in main_cpp
         and "movementType == 0" not in database_cpp,
         "raw Movement Type magic-value comparisons remain"),
        ("mRequestedMeasurementRunType = IsTourbillonPolarTabActive()" in main_cpp,
         "Run is not selected from the active Polar tab"),
        ("mActiveMeasurementRunType = mRequestedMeasurementRunType" in main_cpp,
         "requested run type is not latched"),
        ("beginPhaseAtBeatIndex" in main_cpp and "mAnalytics.lastBeatIndex()" in main_cpp,
         "P000 is not anchored to the ChronoAnalytics beat ordinal"),
        ("latestCompletedBeatIndex" in main_cpp,
         "completed beat ordinal is not used for Polar samples"),
        ("CaptureTourbillonPolarMeasurement" in main_cpp,
         "Polar result integration point is missing"),
        ("MeasurementDataCollectionActive" in main_cpp
         and "mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar" in main_cpp,
         "Polar wall-time collection override is missing"),
        ("mActiveMeasurementRunType != MeasurementRunType::TourbillonPolar\n        && elapsedMs >= mOverallMeasurementDurationMs" in main_cpp,
         "normal wall-clock deadline still stops Polar runs"),
        ("Reset is disabled during a Tourbillon Polar run" in main_cpp,
         "Polar Reset protection is missing"),
        ("Tourbillon Polar phase cannot be re-anchored" in main_cpp,
         "epoch-restart fail-closed protection is missing"),
        ("BeginPositionCaptureIfNeeded" in main_cpp
         and "if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)\n        return true;" in main_cpp,
         "normal position capture is not bypassed for Polar"),
        ("mFormPanel->setEnabled(!running)" in records_widget
         and "WatchRecordsMovementTypeCombo" in records_widget,
         "per-record Movement Type is not locked with Watch Records during a run"),
        ("CU", "internal verifier sanity"),
        ("kVerticalCardinalPositions" in positions_h
         and '"CU", "CR", "CD", "CL"' in positions_h
         and "TourbillonPolar::kVerticalCardinalPositions" in widget_cpp,
         "Polar start-position contract is not shared from one definition"),
        ("TourbillonPolar::isVerticalCardinalPosition" in main_cpp
         and "polarPositionContext" in main_cpp
         and "IsTourbillonPolarCardinalPosition" not in main_cpp,
         "common position rail is not using the shared Polar cardinal validator"),
        ("SynchronizeTourbillonPolarSetupPosition" in main_h
         and "SynchronizeTourbillonPolarSetupPosition();" in main_cpp,
         "Polar start position is not synchronized with the common position state"),
        ("startPositionChanged" in widget_h
         and "emit startPositionChanged(startPosition())" in widget_cpp,
         "Polar start-position combo does not notify the host position rail"),
        ("activePosition == configuredPosition" in main_cpp,
         "Run-time Polar validation does not verify the physical position selector"),
        ("radio selection while configuring Polar" in main_cpp,
         "Polar right-rail position can still be deselected"),
        ("rotationsSpin_->setValue(5)" in widget_cpp,
         "five-rotation default is missing"),
        ("Current + History" in widget_cpp
         and "PlotMode::CurrentWithHistory" in renderer_cpp,
         "Current + History plot mode is not wired into the UI/renderer"),
        ("TourbillonPolarRender::paint" in plot_cpp
         and "painter.drawPolyline" in renderer_cpp,
         "live widget does not delegate history rendering to the shared renderer"),
        ("overallAverageForMetric" in renderer_cpp
         and 'QStringLiteral("   Xp: %1   Max: %2")' in renderer_cpp,
         "plot footer does not report true Xp"),
        ("kBottomReserve" in renderer_cpp and "kFooterHeight" in renderer_cpp,
         "dedicated single-line P180/footer layout protection is missing"),
        ("kScaleRadii" in renderer_cpp and "scaleValue" in renderer_cpp
         and "metricUnit(" in renderer_cpp,
         "Polar radial metric scale is missing"),
        ("const QSize pixelSize" in renderer_cpp
         and "std::lround" in renderer_cpp,
         "shared Polar image renderer does not allocate device pixels explicitly"),
        ("displayControls->addRow(QStringLiteral(\"Metric\")" in widget_cpp
         and "displayControls->addRow(QStringLiteral(\"Plot Mode\")" in widget_cpp,
         "Plot Mode is not stacked below Metric"),
        ("clearDisplayData()" in widget_h
         and "mTourbillonPolarWidget->clearDisplayData();" in main_cpp,
         "new runs do not clear retained Polar display data"),
        ("ChronoPulseTheme::plotBackground()" in plot_cpp
         and "TourbillonPolarRender::Palette" in plot_cpp
         and "mTourbillonPolarWidget->applyThemeColors();" in main_cpp,
         "Polar display does not participate in runtime theme changes"),
        ("setObjectName(QStringLiteral(\"WatchAnalysisTable\"))" in widget_cpp
         and "setAlternatingRowColors(true)" in widget_cpp,
         "Polar summary table is not using the shared dark/light table theme contract"),
        ("statusGroup->setMaximumHeight(62)" in widget_cpp
         and "configurationLayout->addWidget" in widget_cpp,
         "Polar controls/status layout is not compact"),
        ("summaryTable_->setMaximumWidth(420)" in widget_cpp
         and "contentRow->addWidget(plot_, 1)" in widget_cpp,
         "Polar plot is not prioritized over the summary table"),
        ("actionRow->addStretch(1)" in widget_cpp
         and "actionRow->addWidget(exportButton_)" in widget_cpp,
         "Export Image is not anchored at the bottom-right"),
        ("Normal run active" in widget_cpp,
         "Polar tab does not explain normal-run viewing behavior"),
        ("Polar result retained" in widget_cpp,
         "completed Polar result is not retained in the UI"),
        ("Export Tourbillon Polar Image" in widget_cpp,
         "Polar PNG export is missing"),
        ("tourbillon_polar_plot_mode" in main_cpp
         and "displayPreferenceChanged" in main_cpp,
         "Polar plot-mode persistence is missing"),
        ("resetRun" not in widget_h and "runComplete" not in widget_h
         and "configuredRotations" not in widget_h,
         "unused Tourbillon widget public API was not cleaned up"),
        ("startPositionChanged` signal is intentionally retained" in design_doc
         and "unused `startPositionChanged` signal were removed" not in design_doc,
         "Polar design documentation still misstates startPositionChanged cleanup"),

        ("tourbillon_runs" in database_cpp
         and "tourbillon_samples" in database_cpp
         and "saveTourbillonRun" in database_cpp,
         "Tourbillon database persistence is missing"),
        ("movement_type" in database_cpp
         and "movementTypeStorageValue" in database_cpp
         and "record.movementType" in records_widget,
         "watch-specific typed Movement Type persistence is missing"),
        ("activeMovementType() const" in records_widget_h
         and "mActiveMovementType" in records_widget_h
         and "current.movementType != mFormBaseline.movementType" in records_widget
         and "loadWatch(watchId);" in records_widget,
         "Movement Type is not treated as saved Watch Record metadata"),
        ("WatchRecordsMovementTypeCombo" in records_widget
         and "formButtons->addWidget(mDeleteButton)" in records_widget
         and "formButtons->addWidget(mMovementTypeEdit)" in records_widget
         and "MovementTypeComboBox" not in main_cpp,
         "Movement Type was not moved from Watch Settings to the Watch Record action row"),
        ("setTabVisible(polarIndex, shouldShow)" in main_cpp
         and "const bool shouldShow = IsTourbillonMovement()" in main_cpp
         and "UpdateTourbillonPolarTabVisibility" in main_h,
         "Polar tab visibility does not follow the active saved Watch Record Movement Type"),
        ("Changing Movement Type to Standard will hide the Polar Display" in records_widget
         and "hasTourbillonData(record.id" in records_widget,
         "Tourbillon-to-Standard history-preservation warning is missing"),
        ("Tourbillon Watch Record Required" in main_cpp
         and "activeWatchId() <= 0" in main_cpp,
         "Polar start is not defensively restricted to an active saved Tourbillon record"),
        ("PersistTourbillonPolarRun" in main_cpp,
         "Tourbillon run is not persisted when acquisition stops"),
        ("Tourbillon Polar Analysis" in pdf_exporter
         and "renderTourbillonPolarRate" in pdf_exporter
         and "tourbillonImageUrl" in pdf_exporter,
         "PDF report does not include stored Tourbillon runs and graph"),
        ("Model::analyzeHistory" in model_cpp
         and "Model::analyzeHistory" in pdf_exporter
         and "Model::analyzeHistory" in plot_cpp,
         "live UI and PDF do not share the canonical Polar analyzer"),
        ("tourbillonOnly" in pdf_exporter
         and "if (!model.positions.isEmpty())" in pdf_exporter
         and "Tourbillon Polar" in pdf_exporter,
         "Tourbillon-only PDF does not suppress inapplicable standard-position sections"),
        ("verifySchema46Migration" in persistence_tests
         and "verifyMovementSwitchPreservesPolarHistoryAndCascadeDelete" in persistence_tests
         and "MovementType::Standard" in persistence_tests
         and "MovementType::Tourbillon" in persistence_tests,
         "Tourbillon persistence transition regression tests are missing"),
        ("ChronoPulseTourbillonPersistenceTests" in cmake,
         "Tourbillon persistence CTest target is missing"),
        ("TourbillonPolar/TourbillonPolarConfigPolicy.h" in cmake
         and "TourbillonPolar/TourbillonPolarModel.cpp" in cmake
         and "TourbillonPolar/TourbillonPolarPositions.h" in cmake
         and "TourbillonPolar/TourbillonPolarPlotRenderer.cpp" in cmake
         and "TourbillonPolar/TourbillonPolarWidget.cpp" in cmake
         and "MovementType.h" in cmake,
         "Polar/shared Movement Type sources are not in the application target"),
        ("ChronoPulseTourbillonPolarModelTests" in cmake,
         "Polar model CTest target is missing"),
        ((ROOT / "Tests/TourbillonPolarModelTests.cpp").exists(),
         "Polar numerical test source is missing"),
        ((ROOT / "Documents/SupportingDocuments/TourbillonPolarDesignAndBehavior.md").exists(),
         "Polar design documentation is missing"),
        ((ROOT / "Documents/ChronoPulse_v13.0_Release_Notes.md").exists(),
         "v13.0 release notes are missing"),
        ("loadHistorical" in model_h and "Stored history is display-only" in model_cpp,
         "read-only historical Polar model loading is missing"),
        ("Run History" in widget_cpp and "runHistoryRequested" in widget_h
         and "Return to Live Setup" in widget_cpp,
         "Polar run-history entry/return controls are missing"),
        ("class TourbillonRunHistoryDialog" in history_h
         and "QAbstractItemView::ExtendedSelection" in history_cpp
         and "View Selected" in history_cpp
         and "Delete Selected" in history_cpp,
         "Tourbillon run-history multi-selection dialog is incomplete"),
        ("WatchTourbillonRunSummary" in database_h
         and "tourbillonRunSummaries" in database_h
         and "tourbillonRunById" in database_h
         and "tourbillonRunsByIds" in database_h
         and "COUNT(s.id)" in database_cpp,
         "Tourbillon history does not use metadata-only lazy sample loading"),
        ("validateTourbillonRunPayload" in database_cpp
         and "isValidRotationCount" in database_cpp
         and "isVerticalCardinalPosition" in database_cpp
         and "strictly increasing beat indexes" in database_cpp,
         "Tourbillon persistence boundary validation is incomplete"),
        ("A stored Tourbillon Polar run is currently displayed" in main_cpp
         and "Return to Live Setup before starting" in main_cpp,
         "Run is not guarded while a historical Polar snapshot is displayed"),
        ("deleteTourbillonRuns" in database_h
         and "DELETE FROM tourbillon_runs WHERE id=:run_id AND watch_id=:watch_id" in database_cpp
         and "QSet<qint64> processedIds" in database_cpp,
         "scoped multi-run Tourbillon deletion API is missing"),
        ("DisplayStoredTourbillonRun" in main_cpp
         and "ManageTourbillonRunHistory" in main_cpp
         and "isShowingHistoricalRun" in main_cpp,
         "MainWindow historical view/delete coordination is missing"),
        ("WatchRecordsTourbillonRunSelection" in pdf_exporter_h
         and "LatestRun" in pdf_exporter_h
         and "SelectedRuns" in pdf_exporter
         and "Selected Runs…" in records_widget,
         "PDF Tourbillon latest/all/selected run selection is missing"),
        ("WatchTourbillonTimebaseContext" in database_h
         and "provenanceAvailable" in database_h
         and "effectiveSampleRateHz" in database_h
         and "correctionApplied" in database_h,
         "Tourbillon timebase provenance contract is missing"),
        ("CaptureTourbillonTimebaseContext" in main_h
         and "mTourbillonRunTimebaseContext" in main_h
         and "AudioCalibrationUnits::sampleRateErrorPpm" in main_cpp,
         "Polar runs do not snapshot the corrected Live timebase"),
        ("RecordingCalibrationLoadStatus::ValidCalibrated" in main_cpp
         and "calibration.calibrationMethod" in main_cpp
         and "calibration.calibrationDateUtc" in main_cpp,
         "Polar playback timebase does not preserve recording-sidecar provenance"),
        ("constexpr int kSchemaVersion = 50" in database_cpp
         and "migrateSchema47To48" in database_cpp
         and "timebase_provenance_available" in database_cpp
         and "effective_sample_rate_hz" in database_cpp
         and "timebase_correction_applied" in database_cpp,
         "schema-48 Tourbillon timebase migration is missing"),
        ("tourbillonTimebaseHtml" in pdf_exporter
         and "Effective %2" in pdf_exporter
         and "Clock error" in pdf_exporter
         and "provenance unavailable" in pdf_exporter,
         "PDF does not report stored Tourbillon timebase provenance"),
        ("verifySchema47TimebaseMigration" in persistence_tests
         and "polar-timebase-test" in persistence_tests
         and "calibration provenance" in persistence_tests,
         "Tourbillon timebase migration/persistence regression coverage is missing"),
        ("deleteTourbillonRuns" in persistence_tests
         and "deletedCount == 2" in persistence_tests,
         "explicit multi-run deletion regression coverage is missing"),
        ("tourbillonRunSummaries" in persistence_tests
         and "tourbillonRunsByIds" in persistence_tests
         and "one-hour" in persistence_tests,
         "lazy-history/database-validation regression coverage is missing"),
        ("TourbillonPolar/TourbillonRunHistoryDialog.cpp" in cmake,
         "Tourbillon run-history dialog is not in the application target"),
        (not any(ROOT.rglob("*.pyc")),
         "generated Python bytecode is present in the source tree"),
    ]

    for ok, message in checks:
        require(bool(ok), message)

    # Parsing the Designer file catches malformed XML and also enforces that
    # Movement Type no longer exists in global Watch Settings. The replacement
    # control is intentionally constructed by WatchRecordsWidget because it is
    # part of the record action row beside Delete Record.
    ui_root = ET.parse(ROOT / "MainWindow.ui").getroot()
    names = {node.attrib.get("name") for node in ui_root.iter("widget")}
    require("MovementTypeComboBox" not in names,
            "legacy global Movement Type combo still exists in MainWindow.ui")
    require("MovementTypeLabel" not in names,
            "legacy global Movement Type label still exists in MainWindow.ui")

    print(f"Tourbillon Polar v13.0 verification: PASS ({len(checks) + 2} checks)")


if __name__ == "__main__":
    main()
