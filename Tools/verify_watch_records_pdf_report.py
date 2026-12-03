#!/usr/bin/env python3
"""Static contract checks for Watch Records PDF reporting and action layout."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def between(text: str, start: str, end: str) -> str:
    start_index = text.find(start)
    end_index = text.find(end, start_index + len(start))
    require(start_index >= 0 and end_index > start_index,
            f"Unable to inspect source section: {start} ... {end}")
    return text[start_index:end_index]


def main() -> int:
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    widget_h = (ROOT / "WatchRecords/WatchRecordsWidget.h").read_text(encoding="utf-8")
    widget_cpp = (ROOT / "WatchRecords/WatchRecordsWidget.cpp").read_text(encoding="utf-8")
    exporter_h = (ROOT / "WatchRecords/WatchRecordsPdfReportExporter.h").read_text(
        encoding="utf-8")
    exporter_cpp = (ROOT / "WatchRecords/WatchRecordsPdfReportExporter.cpp").read_text(
        encoding="utf-8")
    model_cpp = (ROOT / "WatchRecords/WatchRecordsPdfReportModel.cpp").read_text(
        encoding="utf-8")
    charts_cpp = (ROOT / "WatchRecords/WatchRecordsPdfReportCharts.cpp").read_text(
        encoding="utf-8")
    radar_geometry_cpp = (ROOT / "WatchAnalysis/RadarRatePlotGeometry.cpp").read_text(
        encoding="utf-8")
    radar_widget_cpp = (ROOT / "WatchAnalysis/RadarRatePlotWidget.cpp").read_text(
        encoding="utf-8")
    chart_tests = (ROOT / "Tests/PdfReportChartsTests.cpp").read_text(
        encoding="utf-8")
    model_tests = (ROOT / "Tests/PdfReportModelTests.cpp").read_text(
        encoding="utf-8")
    database_h = (ROOT / "WatchRecords/WatchDatabase.h").read_text(encoding="utf-8")
    database_cpp = (ROOT / "WatchRecords/WatchDatabase.cpp").read_text(encoding="utf-8")
    polar_model_cpp = (ROOT / "TourbillonPolar/TourbillonPolarModel.cpp").read_text(encoding="utf-8")
    polar_renderer_cpp = (ROOT / "TourbillonPolar/TourbillonPolarPlotRenderer.cpp").read_text(encoding="utf-8")
    persistence_tests = (ROOT / "Tests/TourbillonPersistenceTests.cpp").read_text(encoding="utf-8")
    main_cpp = (ROOT / "Main.cpp").read_text(encoding="utf-8")
    icons_qrc = (ROOT / "Icons.qrc").read_text(encoding="utf-8")
    design = (ROOT / "Documents/SupportingDocuments/WatchRecordsPdfReportDesignAndBehavior.md").read_text(
        encoding="utf-8")
    release_notes_path = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.0_PDF_Report_And_Export_Actions_ReleaseNotes.md"
    )
    release_notes = release_notes_path.read_text(encoding="utf-8")

    for source in (
        "WatchRecords/WatchRecordsPdfReportExporter.h",
        "WatchRecords/WatchRecordsPdfReportExporter.cpp",
        "WatchRecords/WatchRecordsPdfReportModel.h",
        "WatchRecords/WatchRecordsPdfReportModel.cpp",
        "WatchRecords/WatchRecordsPdfReportCharts.h",
        "WatchRecords/WatchRecordsPdfReportCharts.cpp",
        "WatchAnalysis/RadarRatePlotGeometry.h",
        "WatchAnalysis/RadarRatePlotGeometry.cpp",
    ):
        require(source in cmake, f"PDF report source is missing from CMake: {source}")

    require("mExportPdfReportButton" in widget_h,
            "PDF report button member is missing")
    require("void exportPdfReport();" in widget_h,
            "PDF report action is missing")
    require("void updateExportActionStates();" in widget_h,
            "Central file-action enablement helper is missing")
    require("&WatchRecordsWidget::exportPdfReport" in widget_cpp,
            "PDF report button is not connected")
    require("PDF Document (*.pdf)" in widget_cpp,
            "PDF save dialog does not enforce the .pdf extension")
    require("includeIndividualPositionTraces" in widget_cpp
            and "QMessageBox::Cancel" in widget_cpp,
            "Optional individual trace choice or cancellation is missing")

    heading = between(widget_cpp,
                      "QHBoxLayout* searchHeadingLayout",
                      "searchPanelLayout->addLayout(searchHeadingLayout)")
    expected_order = (
        "searchHeadingLayout->addWidget(mExportDatabaseButton",
        "searchHeadingLayout->addWidget(mImportDatabaseButton",
        "searchHeadingLayout->addWidget(mExportSpreadsheetButton",
        "searchHeadingLayout->addWidget(mExportPdfReportButton",
    )
    positions = [heading.find(statement) for statement in expected_order]
    require(all(position >= 0 for position in positions),
            "One or more file actions are missing from the top heading row")
    require(positions == sorted(positions),
            "Top file actions are not in the documented order")

    summary_heading = between(widget_cpp,
                              "QHBoxLayout* summaryHeadingLayout",
                              "summaryLayout->addLayout(summaryHeadingLayout)")
    require("mExportSpreadsheetButton" not in summary_heading
            and "mExportPdfReportButton" not in summary_heading,
            "Export actions remain in the Stored Test Data heading")

    state_helper = between(widget_cpp,
                           "void WatchRecordsWidget::updateExportActionStates()",
                           "void WatchRecordsWidget::exportSpreadsheet()")
    for requirement in (
        "mTestRunning",
        "mExportActionInProgress",
        "mActiveWatchId > 0",
        "mHasStoredPositionData",
        "mHasStoredTourbillonData",
        "mHasStoredIsoData",
        "mExportPdfReportButton->setEnabled",
    ):
        require(requirement in state_helper,
                f"PDF enablement contract is missing: {requirement}")

    require("exportActiveWatch" in exporter_h,
            "PDF exporter public entry point is missing")
    for requirement in (
        "watchById",
        "positionSummaries",
        "positionStatistics",
        "allMeasurementSamples",
        "positionTestContexts",
        "buildReportModel",
        "renderRadarDisplay",
        "renderDeviationDisplay",
        "renderTraceDisplay",
        "QSaveFile",
        "QPdfWriter",
        "QTextDocument",
        "kMaximumChartSamplesPerPositionTest",
        "complete stored sample set",
    ):
        require(requirement in exporter_cpp,
                f"PDF report contract is missing: {requirement}")

    for requirement in (
        "tourbillonRuns",
        "Tourbillon Polar Analysis",
        "renderTourbillonPolarRate",
        "tourbillonImageUrl",
        "Model::analyzeHistory",
        "TourbillonPolarPlotRenderer",
        "tourbillonOnly",
        "Current movement type",
        "if (!model.positions.isEmpty())",
    ):
        require(requirement in exporter_cpp,
                f"Tourbillon PDF/report integration is missing: {requirement}")
    for requirement in (
        "WatchRecordsTourbillonRunSelection",
        "LatestRun",
        "AllRuns",
        "SelectedRuns",
    ):
        require(requirement in exporter_h or requirement in exporter_cpp,
                f"Tourbillon PDF run-selection contract is missing: {requirement}")
    require("Selected Runs…" in widget_cpp,
            "Watch Records PDF UI does not expose explicit Tourbillon run selection")

    require("Analysis Model::analyzeHistory" in polar_model_cpp,
            "Canonical Polar history analyzer is missing")
    require("void paint(QPainter& painter" in polar_renderer_cpp,
            "Shared Polar renderer implementation is missing")
    for test_contract in (
        "verifySchema46Migration",
        "verifyMovementSwitchPreservesPolarHistoryAndCascadeDelete",
        "MovementType::Standard",
        "MovementType::Tourbillon",
    ):
        require(test_contract in persistence_tests,
                f"Tourbillon persistence regression coverage is missing: {test_contract}")

    for statistic in (
        "Overall Average", "StdDev of all combined positions", "AvgH", "AvgV", "DeltaH", "DeltaV",
        "DeltaPeak", "AvgV − AvgH", "DVm", "Φ (crown angle)",
    ):
        require(statistic in exporter_cpp,
                f"Required overall statistic is missing: {statistic}")

    for section in (
        "Watch and Owner Information", "Recorded Run Settings",
        "All-Position Results", "Notes and Warnings", "Radar Display",
        "Deviation", "Total Trace",
    ):
        require(section in exporter_cpp, f"Required report section is missing: {section}")

    for cover_contract in (
        "coverHtml",
        "WATCH ANALYSIS REPORT",
        "Precision timing and positional analysis",
        "OVERALL RATE",
        "STDDEV OF ALL COMBINED POSITIONS",
        "DELTAPEAK",
        "positionCompletenessText",
        "combinedMeasurementDateRange",
        "Warnings present",
        "Review the Notes and Warnings",
        ".cover { text-align: center; }",
        ".report-start { page-break-before: always; }",
        "<h1 class='report-start'>ChronoPulse Watch Report</h1>",
        "kCoverLogoImageUrl",
        'QStringLiteral(\":/icons/ChronoPulse.png\")',
        "coverLogoAvailable",
        "reportGeneratedAt",
    ):
        require(cover_contract in exporter_cpp,
                f"PDF cover-page contract is missing: {cover_contract}")
    require(".cover { page-break-after: always;" not in exporter_cpp,
            "The cover still uses Qt's unreliable nested-container page break")
    require('alias="ChronoPulse.png"' in icons_qrc,
            "The PDF cover logo is missing from the application resources")
    require(exporter_cpp.find("html += coverHtml")
            < exporter_cpp.find("<h1 class='report-start'>ChronoPulse Watch Report</h1>"),
            "The PDF cover is not emitted before the detailed report")

    for requirement in (
        "WatchRecordsIsoTestSelection",
        "LatestTest",
        "AllTests",
        "SelectedTests",
        "selectedIsoTestIds",
    ):
        require(requirement in exporter_h or requirement in exporter_cpp,
                f"ISO PDF test-selection contract is missing: {requirement}")
    for requirement in (
        "isoTestSummaries",
        "isoTestById",
        "Isochronism Analysis",
        "Position Endpoints",
        "ISO Characteristics",
        "renderIsochronismCurve",
        "Partial ISO test",
    ):
        require(requirement in exporter_cpp or requirement in charts_cpp,
                f"ISO PDF/report integration is missing: {requirement}")
    require("Selected Tests…" in widget_cpp,
            "Watch Records PDF UI does not expose explicit ISO test selection")
    for requirement in (
        "verifyIsochronismCurveRenderer",
        "Isochronism::buildPlotData",
        "renderIsochronismCurve",
    ):
        require(requirement in chart_tests,
                f"PDF ISO chart regression coverage is missing: {requirement}")

    for rule in (
        "Missing expected positions", "incomplete", "no stabilization delay",
        "rate uncertainty", "amplitude scatter",
        "legacy position tests predate run-metadata storage",
        "Run settings differ",
    ):
        require(rule in model_cpp, f"Report warning rule is missing: {rule}")

    for removed_warning in (
        "had up to %2 off-grid noise events in an integration window",
        "rejected up to %2 events in an integration window",
    ):
        require(removed_warning not in model_cpp,
                f"Peak-only quality diagnostic still creates a report warning: {removed_warning}")
    for diagnostic in (
        "context.maximumNoiseEventCount",
        "context.maximumRejectedEventCount",
        "noise/rejected max (diagnostic only)",
    ):
        require(diagnostic in exporter_cpp,
                f"Per-position quality table lost diagnostic: {diagnostic}")
    for test_contract in (
        "du.maximumNoiseEventCount = 20",
        "du.maximumRejectedEventCount = 8",
        "!model.warnings.join",
        "off-grid noise",
        "rejected up to",
    ):
        require(test_contract in model_tests,
                f"Peak-only warning suppression lacks regression coverage: {test_contract}")

    require("calculateDvmPhi" in model_cpp,
            "DVm/Phi calculation is not owned by the report model")
    require("renderRadarDisplay" in charts_cpp
            and "renderDeviationDisplay" in charts_cpp
            and "renderTraceDisplay" in charts_cpp,
            "Dedicated report graph renderers are incomplete")

    radar_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_PDF_Radar_Display_Parity_Fix_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    for contract in (
        "WatchTolerances::resolvedProfile", "record.type",
        "record.customToleranceProfile", "model.expectedPositions",
        "kRadarFallbackMinimumRate", "kRadarFallbackMaximumRate",
    ):
        require(contract in exporter_cpp,
                f"PDF Radar exporter parity contract is missing: {contract}")
    for contract in (
        "radarRateRadiusForValue", "radarRateGridValues",
        "buildRadarRateTraceGeometry",
    ):
        require(contract in charts_cpp and contract in radar_widget_cpp,
                f"Radar renderers do not share geometry: {contract}")
        require(contract in radar_geometry_cpp,
                f"Shared Radar geometry implementation is missing: {contract}")
    radar_section = between(
        charts_cpp, "QImage renderRadarDisplay(",
        "} // namespace WatchRecordsPdf")
    for obsolete in (
        "maximumDeviation", "Center reference: overall mean", "0.58 + 0.36",
    ):
        require(obsolete not in radar_section,
                f"Obsolete mean-normalized Radar calculation remains: {obsolete}")
    for contract in (
        "Absolute rate scale", "watch-type rate limits", "Acceptable range",
    ):
        require(contract in radar_section,
                f"PDF Radar legend contract is missing: {contract}")
    for contract in (
        "verifySharedRadarGeometry",
        "verifyPdfRadarUsesAbsoluteWatchToleranceScale",
        "QVector<WatchRecordsPdf::PositionResult>",
        "WatchRecordsPdf::PositionResult result",
        "duMarkerPresent", "limitPixels", "tracePixels",
    ):
        require(contract in chart_tests,
                f"PDF Radar regression coverage is missing: {contract}")
    for contract in (
        "same absolute position rates", "overall mean", "shared",
    ):
        require(contract.lower() in radar_release_notes.lower(),
                f"PDF Radar release notes are incomplete: {contract}")
    for contract in (
        "same absolute rate", "expected-position order", "print palette",
    ):
        require(contract.lower() in design.lower(),
                f"PDF Radar design documentation is incomplete: {contract}")

    for deviation_contract in (
        "deviationImageUrl",
        "database->measurementSamples",
        "deviationSamples",
        "&error, 0",
        "complete Deviation samples",
    ):
        require(deviation_contract in exporter_cpp,
                f"Per-position full-data Deviation contract is missing: {deviation_contract}")
    for chart_contract in (
        "ScopedPainterState",
        "painter->setBrush(Qt::NoBrush)",
        "chrono::addDeviationSample",
        "chrono::buildDeviationDisplayBars",
        "\\u03c3 %1",
        "WatchMeasurementSample",
    ):
        require(chart_contract in charts_cpp,
                f"Deviation renderer contract is missing: {chart_contract}")
    require("ChronoPulsePdfReportChartsTests" in cmake
            and "PdfReportChartsTests" in cmake,
            "PDF report chart regression test is missing from CMake")
    for metric in ("rate", "beatError", "amplitude"):
        require(f"model.{metric}.standardDeviation" in model_tests,
                f"Overall {metric} standard deviation lacks an exact model test")

    require("constexpr int kSchemaVersion = 51" in database_cpp,
            "Report metadata schema is not version 51")
    require("migrateSchema45To46" in database_h and "migrateSchema45To46" in database_cpp,
            "Schema 45-to-46 migration is missing")
    require("PRAGMA table_info(position_tests)" in database_cpp,
            "Schema-46 completeness validation is missing")
    for field in (
        "run_metadata_json", "quality_rate_sigma_sum",
        "quality_amplitude_sigma_sum", "quality_residual_rms_sum",
        "quality_noise_max", "quality_rejected_max", "quality_window_min",
    ):
        require(field in database_cpp, f"Stored run/quality field is missing: {field}")
    require("setApplicationVersion" in main_cpp,
            "The report cannot obtain the configured ChronoPulse version")
    require('QStringLiteral("12.0")' not in exporter_cpp,
            "The PDF exporter still contains a hard-coded version fallback")

    require("atomic" in design.lower(),
            "Design document does not explain atomic output")
    require("decimat" in design.lower(),
            "Design document does not explain trace decimation")
    complete_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.2_Complete_PDF_Report_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    layout_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_PDF_Pagination_And_Graph_Layout_Fix_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    require("Export PDF Report" in release_notes,
            "Original release notes do not describe the report action")
    require("Radar Display" in complete_release_notes
            and "schema 46" in complete_release_notes.lower(),
            "v12.2 completion release notes are incomplete")

    for layout_contract in (
        "pdfPageGeometry",
        "fitChartToPdfPage",
        "kChartWidthFraction",
        "scaledToWidth",
        "Qt::SmoothTransformation",
        "graph-image",
        "align='center'",
        "renderDocumentWithPageNumbers",
        "document->pageCount()",
        "writer->newPage()",
        "painter.setClipRect",
        'QStringLiteral("Page %1 of %2")',
        "output.cancelWriting()",
    ):
        require(layout_contract in exporter_cpp,
                f"PDF page-layout contract is missing: {layout_contract}")
    require(".graph img { width: 100%; }" not in exporter_cpp,
            "PDF charts still rely on unsupported percentage image sizing")
    require("document.print(&writer)" not in exporter_cpp,
            "The old unnumbered QTextDocument print path is still active")
    require(exporter_cpp.count("addChartResource(") >= 4,
            "Not every report chart uses the shared page-fitting resource path")
    for documentation_contract in (
        "96%", "intrinsic size", "centered", "Page X of Y", "8 mm footer",
    ):
        require(documentation_contract.lower() in design.lower(),
                f"PDF layout design documentation is missing: {documentation_contract}")
    require("page numbers" in layout_release_notes.lower()
            and "center" in layout_release_notes.lower()
            and "clip" in layout_release_notes.lower(),
            "v12.3 PDF layout release notes are incomplete")

    deviation_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_Per_Position_PDF_Deviation_And_Sigma_Fix_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    for documentation_contract in (
        "one page per recorded watch", "complete stored sample set",
        "population-sigma", "painter state", "StdDev of all combined positions",
    ):
        require(documentation_contract.lower() in deviation_release_notes.lower(),
                f"PDF Deviation release notes are missing: {documentation_contract}")

    cover_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_PDF_Cover_Page_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    cover_pagination_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.3_PDF_Cover_Pagination_Fix_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    for documentation_contract in (
        "dedicated", "overall rate", "warnings present", "page 2",
        "page x of y", "missing logo resource", "page break before",
    ):
        require(documentation_contract.lower() in cover_release_notes.lower(),
                f"PDF cover-page release notes are missing: {documentation_contract}")
    for documentation_contract in (
        "only the ChronoPulse logo", "page-break-after", "page-break-before",
        "first heading", "remain together on page 1",
    ):
        require(documentation_contract.lower()
                in cover_pagination_release_notes.lower(),
                f"PDF cover-pagination release notes are missing: "
                f"{documentation_contract}")
    for design_contract in (
        "cover page", "headline metrics", "warnings present", "page 2",
        "logo resource", "captured once", "page-break-before", "first heading",
    ):
        require(design_contract.lower() in design.lower(),
                f"PDF cover-page design documentation is missing: {design_contract}")

    quality_policy_release_notes = (
        ROOT / "Documents/SupportingDocuments"
        / "ChronoPulse_v12.6_PDF_Quality_Warnings_And_Event_Timing_Defaults_ReleaseNotes.md"
    ).read_text(encoding="utf-8")
    for documentation_contract in (
        "absolute peak count", "diagnostics", "denominator", "persistence",
        "Show A to A Times", "Show A to C Times", "Existing saved choices",
    ):
        require(documentation_contract.lower() in quality_policy_release_notes.lower(),
                f"v12.6 quality/default release notes are missing: "
                f"{documentation_contract}")
    for design_contract in (
        "peak counts are diagnostics", "neither whole-run totals nor percentages",
        "do not affect the cover-page warning status",
    ):
        require(design_contract.lower() in design.lower(),
                f"PDF quality-warning policy documentation is missing: "
                f"{design_contract}")

    print("Watch Records PDF report and action layout contract: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"Watch Records PDF report and action layout contract: FAIL: {exc}",
              file=sys.stderr)
        raise SystemExit(1)
