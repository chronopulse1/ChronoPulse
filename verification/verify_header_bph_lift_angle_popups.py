#!/usr/bin/env python3
"""Static verification for the main-header BPH/lift-angle popup feature."""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
CPP = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HDR = (ROOT / "MainWindow.h").read_text(encoding="utf-8")
UI = (ROOT / "MainWindow.ui").read_text(encoding="utf-8")

checks = {
    "header setting enum": "enum class HeaderMeasurementSetting" in HDR,
    "popup method declaration": "ShowHeaderMeasurementSettingPopup" in HDR,
    "apply method declaration": "ApplyHeaderMeasurementSetting" in HDR,
    "popup tracked safely": "QPointer<QWidget>" in HDR and "mHeaderMeasurementSettingPopup" in HDR,
    "BPH label is clickable": "ui->BPHValueLabel->installEventFilter(this);" in CPP,
    "lift-angle label is clickable": "ui->LiftAngleValueLabel->installEventFilter(this);" in CPP,
    "BPH click routed to popup": "HeaderMeasurementSetting::Bph" in CPP,
    "lift-angle click routed to popup": "HeaderMeasurementSetting::LiftAngle" in CPP,
    "BPH choices sourced from settings combo": "ui->BPHComboBox->itemData(i).toInt()" in CPP,
    "lift-angle choices use full spin-box range": all(
        token in CPP
        for token in (
            "ui->LiftAngleSpinBox->minimum()",
            "ui->LiftAngleSpinBox->maximum()",
        )
    ),
    "current choice highlighted": "button->setChecked(value == currentValue);" in CPP,
    "paged selector uses stacked pages": "QStackedWidget* pageStack" in CPP,
    "BPH uses two compact manual pages": all(
        token in CPP
        for token in (
            "columns = 4;",
            "pageSize = 28;",
            "56 manual values = two pages",
        )
    ),
    "Auto stays above BPH pages": all(
        token in CPP
        for token in (
            'QStringLiteral("Auto"), popup',
            "popupLayout->addWidget(autoButton);",
            "popupLayout->addWidget(pageStack);",
        )
    ) and CPP.find("popupLayout->addWidget(autoButton);") < CPP.find("popupLayout->addWidget(pageStack);"),
    "lift angle uses three compact pages": all(
        token in CPP
        for token in (
            "columns = 5;",
            "pageSize = 30;",
            "1-90 degrees = three pages",
        )
    ),
    "larger selection text": "font-size: 12pt; font-weight: 700;" in CPP,
    "paging arrows present": all(
        token in CPP for token in ('QStringLiteral("◀")', 'QStringLiteral("▶")')
    ),
    "page indicator present": 'QStringLiteral("%1 / %2")' in CPP,
    "paging ends are disabled": all(
        token in CPP
        for token in (
            "previousButton->setEnabled(pageIndex > 0);",
            "nextButton->setEnabled(pageIndex + 1 < pages);",
        )
    ),
    "selector opens on current page": "initialPage = pageIndex;" in CPP and "pageStack->setCurrentIndex(initialPage);" in CPP,
    "keyboard arrows page selector": all(
        token in CPP
        for token in (
            "QKeySequence(Qt::Key_Left)",
            "QKeySequence(Qt::Key_Right)",
            "Qt::WidgetWithChildrenShortcut",
        )
    ),
    "BPH 17786 correction applied": all(
        token in CPP
        for token in (
            "17280, 17786, 17897",
            "storedBph = 17786;",
        )
    ) and "17280, 17186, 17897" not in CPP,
    "legacy 17186 setting migrates": all(
        token in CPP
        for token in (
            "if (storedBph == 17186)",
            "migratedLegacyBph = true;",
            'QStringLiteral("watch_bph"), QStringLiteral("17786")',
        )
    ),
    "BPH popup updates existing combo": "ui->BPHComboBox->setCurrentIndex(index);" in CPP,
    "lift popup updates existing spin box": "ui->LiftAngleSpinBox->setValue(boundedValue);" in CPP,
    "active run uses existing reset path": "ResetRunningMeasurement();" in CPP,
    "stabilization detector is refreshed": re.search(
        r"MeasurementTimingPhase::Stabilizing[\s\S]{0,900}?Reset\(\);", CPP
    ) is not None,
    "BPH is persisted": 'QStringLiteral("watch_bph")' in CPP,
    "lift angle is persisted": 'QStringLiteral("watch_lift_angle")' in CPP,
    "detector reads BPH item data": "const int selectedBph = ui->BPHComboBox->currentData().toInt();" in CPP,
    "lift angle updates analytics": "mAnalytics.setLiftAngle(mLiftAngle);" in CPP,
    "BPH header helper declared": "void    UpdateHeaderBphDisplay(void);" in HDR,
    "BPH header helper defined": "void MainWindow::UpdateHeaderBphDisplay(void)" in CPP,
    "Auto mode title is explicit": 'QStringLiteral("BPH-Auto")' in CPP,
    "Manual mode title is explicit": 'QStringLiteral("BPH-Manual")' in CPP,
    "last automatic BPH retained": "mLastAutoDetectedBph" in HDR and "mLastAutoDetectedBph = mRateErrorEvents.BPH;" in CPP,
    "last automatic BPH is not reset with detector": "mLastAutoDetectedBph=0" in HDR and "mLastAutoDetectedBph = 0" not in CPP,
    "manual header uses configured BPH": 'QStringLiteral("%1 bph").arg(configuredBph)' in CPP,
    "Auto is blank before first detection": 'QStringLiteral("-----")' in CPP,
    "BPH mode changes refresh header": re.search(
        r'connect\(ui->BPHComboBox[\s\S]{0,500}?UpdateHeaderBphDisplay\(\);', CPP
    ) is not None,
    "persistent restore refreshes header": re.search(
        r'mRestoringPersistentUiSettings = false;[\s\S]{0,400}?UpdateHeaderBphDisplay\(\);', CPP
    ) is not None,
    "designer starts in Auto mode": "<string>BPH-Auto</string>" in UI,
}

# The supported choices must be populated before persistent settings are loaded.
deferred = re.search(
    r"void MainWindow::DeferredInit\(void\)([\s\S]*?)MainWindow::~MainWindow",
    CPP,
)
if deferred:
    body = deferred.group(1)
    checks["BPH populated before persistence restore"] = (
        body.find("LoadBPH();") >= 0
        and body.find("LoadPersistentUiSettings();") >= 0
        and body.find("LoadBPH();") < body.find("LoadPersistentUiSettings();")
    )
else:
    checks["BPH populated before persistence restore"] = False

failed = [name for name, passed in checks.items() if not passed]
for name, passed in checks.items():
    print(f"{'PASS' if passed else 'FAIL'}: {name}")

if failed:
    print("\nVerification failed:")
    for name in failed:
        print(f" - {name}")
    sys.exit(1)

print(f"\nAll {len(checks)} header-popup checks passed.")
