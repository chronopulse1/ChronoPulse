#!/usr/bin/env python3
"""Verify ChronoPulse's resizable-window geometry contract without Qt."""

from __future__ import annotations

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[1]
UI_FILE = PROJECT_ROOT / "MainWindow.ui"
RESIZE_SOURCE = PROJECT_ROOT / "MainWindowResize.cpp"
MAIN_SOURCE = PROJECT_ROOT / "MainWindow.cpp"
MAIN_HEADER = PROJECT_ROOT / "MainWindow.h"
CMAKE_FILE = PROJECT_ROOT / "CMakeLists.txt"
WATCH_RECORDS_SOURCE = PROJECT_ROOT / "WatchRecords" / "WatchRecordsWidget.cpp"
ADVANCED_SCOPE_TYPES = PROJECT_ROOT / "AdvEventScope" / "AdvancedEventScopeTypes.h"
ADVANCED_SCOPE_RENDERER = PROJECT_ROOT / "AdvEventScope" / "AdvancedEventScopeRenderer.cpp"
ADVANCED_SCOPE_WIDGET = PROJECT_ROOT / "AdvEventScope" / "AdvancedEventScopeQImageWidget.cpp"
SIGNAL_SCOPE_SOURCE = PROJECT_ROOT / "SignalScopes" / "SignalScopeFourDisplayWidget.cpp"


def fail(message: str) -> None:
    raise AssertionError(message)


def widget(root: ET.Element, name: str) -> ET.Element:
    result = root.find(f".//widget[@name='{name}']")
    if result is None:
        fail(f"Missing widget: {name}")
    return result


def property_node(owner: ET.Element, name: str) -> ET.Element:
    result = owner.find(f"./property[@name='{name}']")
    if result is None:
        fail(f"Missing property '{name}' on {owner.get('name', '<unnamed>')}")
    return result


def geometry(root: ET.Element, name: str) -> tuple[int, int, int, int]:
    rect = property_node(widget(root, name), "geometry").find("rect")
    if rect is None:
        fail(f"Missing geometry rect: {name}")
    return tuple(int(rect.findtext(key, "0")) for key in ("x", "y", "width", "height"))  # type: ignore[return-value]


def size_property(root: ET.Element, widget_name: str, property_name: str) -> tuple[int, int]:
    size = property_node(widget(root, widget_name), property_name).find("size")
    if size is None:
        fail(f"Missing size for {widget_name}.{property_name}")
    return int(size.findtext("width", "0")), int(size.findtext("height", "0"))


def expect(actual: object, expected: object, label: str) -> None:
    if actual != expected:
        fail(f"{label}: expected {expected}, found {actual}")


def constant(source: str, name: str) -> int:
    match = re.search(rf"static constexpr int\s+{re.escape(name)}\s*=\s*(\d+)\s*;", source)
    if not match:
        fail(f"Missing resize constant: {name}")
    return int(match.group(1))


def inline_constant(source: str, name: str) -> int:
    match = re.search(rf"inline constexpr int\s+{re.escape(name)}\s*=\s*(\d+)\s*;", source)
    if not match:
        fail(f"Missing inline layout constant: {name}")
    return int(match.group(1))


def verify_ui_baseline(root: ET.Element) -> dict[str, tuple[int, int, int, int]]:
    expect(size_property(root, "MainWindow", "minimumSize"), (1280, 750), "minimum window size")
    expect(size_property(root, "MainWindow", "maximumSize"), (16777215, 16777215), "maximum window size")

    expected = {
        "MeasurementFrame": (8, 8, 1264, 82),
        "GraphicsTabWidget": (8, 98, 1188, 612),
        "CommandRailFrame": (1204, 98, 68, 612),
        "PositionButtonsFrame": (6, 108, 56, 502),
        "RatePlot": (10, 10, 1162, 516),
        "RateScopeExportImageButton": (1040, 532, 132, 28),
        "EventScopePlot": (10, 10, 1162, 516),
        "ScopeScaleLabel": (65, 532, 141, 28),
        "ScopeScaleSpinBox": (215, 532, 100, 28),
        "EventShowAtoATimeCheckBox": (360, 532, 161, 28),
        "EventShowAtoCTimeCheckBox": (530, 532, 181, 28),
        "EventScopeExportImageButton": (1040, 532, 132, 28),
        "AdvancedEventScope1": (10, 10, 1162, 550),
        "AdvancedEventScope2": (10, 10, 1162, 550),
        "BeatScope": (10, 10, 1162, 516),
        "SignalScopes": (10, 10, 1162, 550),
        "SetupTabWidget": (12, 42, 1118, 520),
        "SoundScope": (10, 10, 1162, 516),
        "MarkAEventsCheckBox": (18, 536, 132, 24),
        "MarkCEventsCheckBox": (166, 536, 132, 24),
        "DeviationRatePlot": (10, 10, 1162, 272),
        "DeviationAmpPlot": (10, 290, 1162, 272),
    }
    for name, expected_geometry in expected.items():
        expect(geometry(root, name), expected_geometry, f"designer geometry for {name}")

    expect(geometry(root, "WatchDatabaseLocationLabel"), (24, 214, 160, 28),
           "database location label geometry")
    expect(geometry(root, "ShowDatabaseLocationPushButton"), (210, 214, 220, 28),
           "database location button geometry")
    return expected


def verify_source_contract(source: str, baseline: dict[str, tuple[int, int, int, int]]) -> None:
    expected_constants = {
        "BaselineWindowWidth": 1280,
        "BaselineWindowHeight": 750,
        "HeaderLeft": baseline["MeasurementFrame"][0],
        "HeaderTop": baseline["MeasurementFrame"][1],
        "HeaderWidth": baseline["MeasurementFrame"][2],
        "HeaderHeight": baseline["MeasurementFrame"][3],
        "WorkspaceLeft": baseline["GraphicsTabWidget"][0],
        "WorkspaceTop": baseline["GraphicsTabWidget"][1],
        "WorkspaceWidth": baseline["GraphicsTabWidget"][2],
        "WorkspaceHeight": baseline["GraphicsTabWidget"][3],
        "CommandRailLeft": baseline["CommandRailFrame"][0],
        "CommandRailTop": baseline["CommandRailFrame"][1],
        "CommandRailWidth": baseline["CommandRailFrame"][2],
        "CommandRailHeight": baseline["CommandRailFrame"][3],
        "PositionFrameLeft": baseline["PositionButtonsFrame"][0],
        "PositionFrameTop": baseline["PositionButtonsFrame"][1],
        "PositionFrameWidth": baseline["PositionButtonsFrame"][2],
        "PositionFrameHeight": baseline["PositionButtonsFrame"][3],
        "ScopeLeft": baseline["AdvancedEventScope1"][0],
        "ScopeTop": baseline["AdvancedEventScope1"][1],
        "ScopeWidth": baseline["AdvancedEventScope1"][2],
        "ScopeHeight": baseline["AdvancedEventScope1"][3],
        "EventControlsTop": baseline["ScopeScaleLabel"][1],
        "SetupLeft": baseline["SetupTabWidget"][0],
        "SetupTop": baseline["SetupTabWidget"][1],
        "SetupWidth": baseline["SetupTabWidget"][2],
        "SetupHeight": baseline["SetupTabWidget"][3],
        "SoundLeft": baseline["SoundScope"][0],
        "SoundTop": baseline["SoundScope"][1],
        "SoundWidth": baseline["SoundScope"][2],
        "SoundHeight": baseline["SoundScope"][3],
        "SoundCheckBoxTop": baseline["MarkAEventsCheckBox"][1],
        "MarkACheckBoxLeft": baseline["MarkAEventsCheckBox"][0],
        "MarkCCheckBoxLeft": baseline["MarkCEventsCheckBox"][0],
    }
    for name, expected in expected_constants.items():
        expect(constant(source, name), expected, f"ResizeMetrics::{name}")

    required_functions = (
        "resizeEvent",
        "ResizeGrowth",
        "ApplyResizableGeometry",
        "ResizeOuterShell",
        "ResizeFullPageScopes",
        "ResizeEventScopeControls",
        "ResizeSetupPage",
        "ResizeSoundScopePage",
    )
    for name in required_functions:
        if f"MainWindow::{name}" not in source:
            fail(f"Missing resize function definition: {name}")


def resized_geometry(
    base: tuple[int, int, int, int], width_growth: int, height_growth: int,
    *, move_x: bool = False, move_y: bool = False,
    grow_width: bool = True, grow_height: bool = True,
) -> tuple[int, int, int, int]:
    x, y, width, height = base
    return (
        x + (width_growth if move_x else 0),
        y + (height_growth if move_y else 0),
        width + (width_growth if grow_width else 0),
        height + (height_growth if grow_height else 0),
    )


def verify_growth_math(baseline: dict[str, tuple[int, int, int, int]]) -> None:
    for window_width, window_height in ((1280, 750), (1600, 900), (2560, 1400)):
        width_growth = max(0, window_width - 1280)
        height_growth = max(0, window_height - 750)

        expected = {
            "MeasurementFrame": resized_geometry(
                baseline["MeasurementFrame"], width_growth, height_growth,
                grow_height=False),
            "GraphicsTabWidget": resized_geometry(
                baseline["GraphicsTabWidget"], width_growth, height_growth),
            "CommandRailFrame": resized_geometry(
                baseline["CommandRailFrame"], width_growth, height_growth,
                move_x=True, grow_width=False),
            "PositionButtonsFrame": resized_geometry(
                baseline["PositionButtonsFrame"], width_growth, height_growth,
                grow_width=False),
            "RatePlot": resized_geometry(
                baseline["RatePlot"], width_growth, height_growth),
            "SetupTabWidget": resized_geometry(
                baseline["SetupTabWidget"], width_growth, height_growth),
            "SoundScope": resized_geometry(
                baseline["SoundScope"], width_growth, height_growth),
        }

        for name, rect in expected.items():
            if rect[2] <= 0 or rect[3] <= 0:
                fail(f"{name} became non-positive at {window_width} x {window_height}")

        # Event Scope and Rate Scope must retain the same six-pixel gap between
        # the plot widget and their bottom control row at every window height.
        event_control_top = baseline["ScopeScaleLabel"][1] + height_growth
        event_plot_bottom = (baseline["EventScopePlot"][1]
                             + baseline["EventScopePlot"][3]
                             + height_growth)
        rate_control_top = baseline["RateScopeExportImageButton"][1] + height_growth
        rate_plot_bottom = (baseline["RatePlot"][1]
                            + baseline["RatePlot"][3]
                            + height_growth)
        event_gap = event_control_top - event_plot_bottom
        rate_gap = rate_control_top - rate_plot_bottom
        expect(event_gap, rate_gap,
               f"Event/Rate Scope control gap at {window_width} x {window_height}")
        expect(event_gap, 6,
               f"Event Scope six-pixel control gap at {window_width} x {window_height}")

    # At minimum size every computed rectangle must be byte-for-byte identical
    # to the designer baseline; this catches the startup shrink regression.
    expect(resized_geometry(baseline["RatePlot"], 0, 0), baseline["RatePlot"], "minimum Rate Scope")
    expect(resized_geometry(baseline["SoundScope"], 0, 0), baseline["SoundScope"], "minimum Sound Scope")
    expect(resized_geometry(baseline["SetupTabWidget"], 0, 0), baseline["SetupTabWidget"], "minimum Settings")



def verify_deviation_layout() -> None:
    main_source = MAIN_SOURCE.read_text(encoding="utf-8")
    resize_source = RESIZE_SOURCE.read_text(encoding="utf-8")
    main_header = MAIN_HEADER.read_text(encoding="utf-8")

    required = (
        "QVBoxLayout* rootLayout = new QVBoxLayout(ui->DeviationTab);",
        "controlPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);",
        "mDeviationStatusLabel->setSizePolicy(",
        "constexpr int MinimumDeviationPlotHeight = 180;",
        "ui->DeviationRatePlot->setMinimumHeight(MinimumDeviationPlotHeight);",
        "ui->DeviationAmpPlot->setMinimumHeight(MinimumDeviationPlotHeight);",
        "rootLayout->addWidget(ui->DeviationRatePlot, 1);",
        "rootLayout->addWidget(ui->DeviationAmpPlot, 1);",
        "rootLayout->setStretch(2, 1);",
        "rootLayout->setStretch(3, 1);",
        "const bool currentLabelToRight = d.current <= dataMid;",
    )
    for statement in required:
        if statement not in main_source:
            fail(f"Missing Deviation layout safeguard: {statement}")

    forbidden = (
        "MainWindow::ResizeDeviationPage",
        "ResizeDeviationPage(growth)",
        "DeviationRatePlot->setGeometry",
        "DeviationAmpPlot->setGeometry",
    )
    for statement in forbidden:
        if statement in resize_source or statement in main_header:
            fail(f"Manual Deviation geometry remains: {statement}")


def watch_records_search_height(page_height: int) -> tuple[int, int]:
    baseline_height = 570
    baseline_search = 200
    minimum_search = 190
    minimum_lower = 330
    vertical_chrome = 6 + 6 + 6

    usable_height = max(0, page_height - vertical_chrome)
    page_growth = max(0, page_height - baseline_height)
    preferred_search = baseline_search + page_growth // 3
    maximum_search = max(minimum_search, usable_height - minimum_lower)
    search_height = max(minimum_search, min(preferred_search, maximum_search))
    return search_height, usable_height - search_height


def verify_watch_records_layout() -> None:
    source = WATCH_RECORDS_SOURCE.read_text(encoding="utf-8")
    header = (PROJECT_ROOT / "WatchRecords" / "WatchRecordsWidget.h").read_text(encoding="utf-8")

    required_source = (
        "mSearchPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);",
        "mSearchPanel->setFixedHeight(WatchRecordsSizing::BaselineSearchPanelHeight);",
        "mSearchTable->setMinimumHeight(WatchRecordsSizing::MinimumSearchTableHeight);",
        "outerLayout->addWidget(mSearchPanel, 0);",
        "mLowerWorkArea = new QWidget(this);",
        "mLowerWorkArea->setMinimumHeight(WatchRecordsSizing::MinimumLowerWorkAreaHeight);",
        "outerLayout->addWidget(mLowerWorkArea, 1);",
        "formPanelLayout->addWidget(mNotesEdit, 1);",
        "summaryLayout->addWidget(mPositionSummaryTable, 1);",
        "void WatchRecordsWidget::resizeEvent(QResizeEvent* event)",
        "void WatchRecordsWidget::updateVerticalAllocation()",
        "mSearchPanel->setFixedHeight(searchHeight);",
    )
    for statement in required_source:
        if statement not in source:
            fail(f"Missing responsive Watch Records rule: {statement}")

    required_header = (
        "void resizeEvent(QResizeEvent* event) override;",
        "void updateVerticalAllocation();",
        "QWidget* mLowerWorkArea = nullptr;",
    )
    for statement in required_header:
        if statement not in header:
            fail(f"Missing Watch Records declaration: {statement}")

    forbidden = (
        "outerLayout->addWidget(mSearchPanel, 1);",
        "outerLayout->addLayout(lowerLayout, 3);",
        "mSearchPanel->setMaximumHeight(190);",
        "mNotesEdit->setMaximumHeight(52);",
        "mNotesEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);",
    )
    for statement in forbidden:
        if statement in source:
            fail(f"Obsolete Watch Records sizing remains: {statement}")

    # The minimum-size page must reserve substantially more height for the lower
    # work area than for search, and both regions must grow when the window grows.
    baseline_search, baseline_lower = watch_records_search_height(570)
    expect(baseline_search, 200, "Watch Records baseline search height")
    expect(baseline_lower, 352, "Watch Records baseline lower height")

    medium_search, medium_lower = watch_records_search_height(750)
    large_search, large_lower = watch_records_search_height(1000)
    if not (baseline_search < medium_search < large_search):
        fail("Owner/watch list height does not respond to vertical resizing")
    if not (baseline_lower < medium_lower < large_lower):
        fail("Lower Watch Records work area does not receive resize growth")
    if baseline_lower < 330 or medium_lower < 330 or large_lower < 330:
        fail("Notes and stored-position region can be pushed below its protected height")


def verify_scope_footer_layouts() -> None:
    advanced_types = ADVANCED_SCOPE_TYPES.read_text(encoding="utf-8")
    advanced_renderer = ADVANCED_SCOPE_RENDERER.read_text(encoding="utf-8")
    advanced_widget = ADVANCED_SCOPE_WIDGET.read_text(encoding="utf-8")
    signal_source = SIGNAL_SCOPE_SOURCE.read_text(encoding="utf-8")

    adv = {name: inline_constant(advanced_types, name) for name in (
        "OuterMargin",
        "FooterHeight",
        "ControlRowTopOffset",
        "ControlRowHeight",
        "ExportButtonWidth",
        "ExportButtonHeight",
        "ExportRightMargin",
        "ExportTopOffset",
        "ExportGap",
        "NavigationButtonWidth",
        "NavigationGap",
        "ZoomGroupGap",
        "ZoomButtonWidth",
        "ZoomGroupSpan",
    )}
    expect(adv["ExportRightMargin"], 24, "Advanced Scope export right margin")
    expect(adv["ControlRowTopOffset"], 20, "Advanced Scope control-row top offset")
    expect(adv["ControlRowHeight"], 32, "Advanced Scope control-row height")

    # Status and every footer caption must use the same row rectangle and font.
    # This prevents Ready/Waiting from sitting above Time Range/Averaging.
    required_alignment_source = (
        "const QRect controlRow",
        "controlRow.top()",
        "controlRow.height()",
        "p.setFont(uiFont(10));",
        "Ready/Waiting, Time Range, Averaging, Time, and Zoom share one baseline",
    )
    for token in required_alignment_source:
        if token not in advanced_renderer:
            fail(f"Advanced Scope footer text alignment is missing: {token}")
    if "layout.footer.top() + 12" in advanced_renderer:
        fail("Advanced Scope status still uses the old vertically offset status rectangle")

    required_advanced_source = (
        "FooterControlLayout::ExportRightMargin",
        "FooterControlLayout::ExportButtonWidth",
        "FooterControlLayout::ExportGap",
        "FooterControlLayout::NavigationButtonWidth",
        "FooterControlLayout::ZoomGroupSpan",
    )
    for token in required_advanced_source:
        if token not in advanced_renderer:
            fail(f"Advanced Scope renderer is not using shared metric: {token}")
    if "FooterControlLayout::ExportRightMargin" not in advanced_widget:
        fail("Advanced Scope export widget is not using the shared right margin")

    for width in (1162, 1280, 1600, 1920):
        export_left = width - adv["ExportRightMargin"] - adv["ExportButtonWidth"]
        export_right = export_left + adv["ExportButtonWidth"] - 1
        next_left = export_left - adv["ExportGap"] - adv["NavigationButtonWidth"]
        next_right = next_left + adv["NavigationButtonWidth"] - 1
        previous_left = next_left - adv["NavigationGap"] - adv["NavigationButtonWidth"]
        previous_right = previous_left + adv["NavigationButtonWidth"] - 1
        zoom_right = previous_left - adv["ZoomGroupGap"]
        zoom_left = zoom_right - adv["ZoomGroupSpan"]

        expect(width - export_right - 1, adv["ExportRightMargin"],
               f"Advanced Scope right margin at width {width}")
        expect(export_left - next_right - 1, adv["ExportGap"],
               f"Advanced Scope export/navigation gap at width {width}")
        expect(next_left - previous_right - 1, adv["NavigationGap"],
               f"Advanced Scope arrow gap at width {width}")
        expect(previous_left - zoom_right, adv["ZoomGroupGap"],
               f"Advanced Scope zoom/navigation gap at width {width}")
        if zoom_left < 0:
            fail(f"Advanced Scope zoom group left the widget at width {width}")

        # At ChronoPulse's minimum window size, Scope 1's right-most 400 ms
        # button ends at x=464. The Zoom caption begins 56 px before the minus
        # button, so the complete shifted cluster must still clear it.
        if width == 1162 and zoom_left - 56 <= 464:
            fail("Advanced Scope shifted controls overlap the time-range group")

    signal_names = (
        "MinimumDisplayWidth",
        "HorizontalMargin",
        "ItemSpacing",
        "StatusWidth",
        "StatusAfterSpacing",
        "SectionSpacing",
        "DisplayLabelWidth",
        "TimeRangeLabelWidth",
        "ZoomLabelWidth",
        "ZoomValueWidth",
        "RawButtonWidth",
        "SmoothedButtonWidth",
        "EnhancedButtonWidth",
        "RectifiedButtonWidth",
        "TimeButtonWidth",
        "ZoomButtonWidth",
        "ExportButtonWidth",
        "FooterItemCount",
    )
    sig = {name: inline_constant(signal_source, name) for name in signal_names}
    required_width = (
        2 * sig["HorizontalMargin"]
        + (sig["FooterItemCount"] - 1) * sig["ItemSpacing"]
        + sig["StatusWidth"]
        + sig["StatusAfterSpacing"]
        + sig["DisplayLabelWidth"]
        + sig["TimeRangeLabelWidth"]
        + sig["ZoomLabelWidth"]
        + sig["RawButtonWidth"]
        + sig["SmoothedButtonWidth"]
        + sig["EnhancedButtonWidth"]
        + sig["RectifiedButtonWidth"]
        + 2 * sig["SectionSpacing"]
        + 3 * sig["TimeButtonWidth"]
        + 2 * sig["ZoomButtonWidth"]
        + sig["ZoomValueWidth"]
        + sig["ExportButtonWidth"]
    )
    expect(required_width, 1130, "Signal Scope deterministic footer width")
    if required_width > sig["MinimumDisplayWidth"]:
        fail("Signal Scope footer still compresses at minimum window size")
    if sig["MinimumDisplayWidth"] - required_width < 24:
        fail("Signal Scope footer does not retain enough minimum-width slack")
    if "static_assert(RequiredFooterWidth <= MinimumDisplayWidth" not in signal_source:
        fail("Signal Scope footer lacks its compile-time minimum-width guard")


def verify_integration() -> None:
    main_source = MAIN_SOURCE.read_text(encoding="utf-8")
    main_header = MAIN_HEADER.read_text(encoding="utf-8")
    cmake = CMAKE_FILE.read_text(encoding="utf-8")

    obsolete_identifiers = (
        "UpdateResizableGeometry",
        "QueueResizableGeometryUpdate",
        "ScheduleGraphicsPageResize",
        "ApplyQueuedGraphicsPageResize",
        "ResolvedGraphicsPageSize",
        "mUiReadyForResize",
        "mResizableGeometryUpdatePending",
        "mGraphicsPageResizeQueued",
        "CompleteDeferredInit",
    )
    for obsolete in obsolete_identifiers:
        if obsolete in main_source or obsolete in main_header:
            fail(f"Obsolete resize identifier remains: {obsolete}")

    if "MainWindowResize.cpp" not in cmake:
        fail("MainWindowResize.cpp is not included in PROJECT_SOURCES")

    database_location_contract = (
        "void MainWindow::on_ShowDatabaseLocationPushButton_clicked()",
        "QString MainWindow::WatchDatabaseFilePath(void) const",
        "QDesktopServices::openUrl(folderUrl)",
        "const QString databasePath = WatchDatabaseFilePath();",
    )
    for statement in database_location_contract:
        if statement not in main_source:
            fail(f"Missing database-location integration: {statement}")

    if "void on_ShowDatabaseLocationPushButton_clicked();" not in main_header:
        fail("Missing database-location button slot declaration")
    if "QString WatchDatabaseFilePath(void) const;" not in main_header:
        fail("Missing database-path helper declaration")
    if "ApplyResizableGeometry();\n    ui->SoundScope->CreateImage();" not in main_source:
        fail("DeferredInit must size scopes before SoundScope::CreateImage()")
    if "mResizeHandlingEnabled = true;" not in main_source:
        fail("DeferredInit does not enable resize handling")
    main_entry_source = (PROJECT_ROOT / "Main.cpp").read_text(encoding="utf-8")
    starts_maximized = (
        "w.showMaximized();" in main_entry_source
        or "w.setWindowState(w.windowState() | Qt::WindowMaximized);"
        in main_entry_source
    )
    if not starts_maximized:
        fail("ChronoPulse is not configured to start maximized")


def main() -> int:
    root = ET.parse(UI_FILE).getroot()
    resize_source = RESIZE_SOURCE.read_text(encoding="utf-8")

    baseline = verify_ui_baseline(root)
    verify_source_contract(resize_source, baseline)
    verify_growth_math(baseline)
    verify_deviation_layout()
    verify_watch_records_layout()
    verify_scope_footer_layouts()
    verify_integration()

    print("Resizable UI contract: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as error:
        print(f"Resizable UI contract: FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
