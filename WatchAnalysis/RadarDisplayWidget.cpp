#include "RadarDisplayWidget.h"

#include "ChronoPulseTheme.h"
#include "ChronoPulseThemeColors.h"
#include "RadarRatePlotWidget.h"
#include "PositionCharacteristicCalculator.h"
#include "PositionSetDefinition.h"
#include "WatchAnalysisCommon.h"

#include <QAbstractItemView>
#include <QBrush>
#include <QFrame>
#include <QFileDialog>
#include <QFont>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace
{
constexpr double kFallbackMinimumRate = -20.0;
constexpr double kFallbackMaximumRate = 20.0;

struct SummaryRowIndexes
{
    int standardDeviation = 0;
    int overallAverage = 0;
    int averageHorizontal = 0;
    int averageVertical = 0;
    int deltaHorizontal = 0;
    int deltaVertical = 0;
    int deltaPeak = 0;
    int averageVerticalMinusHorizontal = 0;
    int deltaRateClMinusCu = 0;
    int dvmPhi = 0;
    int rowCount = 0;
};

SummaryRowIndexes summaryRows(int positionCount)
{
    SummaryRowIndexes rows;
    rows.standardDeviation = positionCount;
    rows.overallAverage = rows.standardDeviation + 1;
    rows.averageHorizontal = rows.overallAverage + 1;
    rows.averageVertical = rows.averageHorizontal + 1;
    rows.deltaHorizontal = rows.averageVertical + 1;
    rows.deltaVertical = rows.deltaHorizontal + 1;
    rows.deltaPeak = rows.deltaVertical + 1;
    rows.averageVerticalMinusHorizontal = rows.deltaPeak + 1;
    rows.deltaRateClMinusCu = rows.averageVerticalMinusHorizontal + 1;
    rows.dvmPhi = rows.deltaRateClMinusCu + 1;
    rows.rowCount = rows.dvmPhi + 1;
    return rows;
}

QFrame* createPanel(QWidget* parent)
{
    QFrame* panel = new QFrame(parent);
    panel->setObjectName(QStringLiteral("WatchAnalysisPanel"));
    panel->setFrameShape(QFrame::StyledPanel);
    return panel;
}

QLabel* createTitle(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchAnalysisSectionTitle"));
    return label;
}

QLabel* createSpecificationLabel(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return label;
}

QLabel* createSpecificationValue(QWidget* parent)
{
    QLabel* label = new QLabel(QStringLiteral("—"), parent);
    label->setObjectName(QStringLiteral("WatchAnalysisToleranceValue"));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}
}

RadarDisplayWidget::RadarDisplayWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent)
    , mDatabase(database)
{
    setObjectName(QStringLiteral("RadarDisplayTab"));
    buildUi();
    applyToleranceProfile({});
    clearTable();
}

void RadarDisplayWidget::buildUi()
{
    QVBoxLayout* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    // Keep all exportable Radar Display content in one container.  The footer
    // button is outside this widget so it is not captured in the PNG.
    mExportContentWidget = new QWidget(this);
    mExportContentWidget->setObjectName(QStringLiteral("RadarDisplayExportContent"));
    QHBoxLayout* contentLayout = new QHBoxLayout(mExportContentWidget);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(8);

    QFrame* tablePanel = createPanel(mExportContentWidget);
    QVBoxLayout* tableLayout = new QVBoxLayout(tablePanel);
    tableLayout->setContentsMargins(10, 8, 10, 10);
    tableLayout->setSpacing(5);

    tableLayout->addWidget(createTitle(QStringLiteral("Position Tolerance Summary"), tablePanel));

    mActiveWatchLabel = new QLabel(QStringLiteral("No active watch record"), tablePanel);
    mActiveWatchLabel->setObjectName(QStringLiteral("WatchAnalysisActiveRecord"));
    mActiveWatchLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    tableLayout->addWidget(mActiveWatchLabel);

    QFrame* specificationFrame = new QFrame(tablePanel);
    specificationFrame->setObjectName(QStringLiteral("WatchAnalysisTolerancePanel"));
    specificationFrame->setToolTip(
        QStringLiteral("Tolerance limits selected for this watch record. Custom limits are stored with the record."));
    QGridLayout* specificationLayout = new QGridLayout(specificationFrame);
    specificationLayout->setContentsMargins(7, 5, 7, 5);
    specificationLayout->setHorizontalSpacing(6);
    specificationLayout->setVerticalSpacing(3);

    mWatchTypeValueLabel = createSpecificationValue(specificationFrame);
    mRateToleranceValueLabel = createSpecificationValue(specificationFrame);
    mHorizontalAmplitudeValueLabel = createSpecificationValue(specificationFrame);
    mVerticalAmplitudeValueLabel = createSpecificationValue(specificationFrame);
    mBeatErrorValueLabel = createSpecificationValue(specificationFrame);

    specificationLayout->addWidget(createSpecificationLabel(
                                       QStringLiteral("Watch Type"), specificationFrame),
                                   0, 0);
    specificationLayout->addWidget(mWatchTypeValueLabel, 0, 1, 1, 3);
    specificationLayout->addWidget(createSpecificationLabel(
                                       QStringLiteral("Rate"), specificationFrame),
                                   1, 0);
    specificationLayout->addWidget(mRateToleranceValueLabel, 1, 1);
    specificationLayout->addWidget(createSpecificationLabel(
                                       QStringLiteral("Beat Error"), specificationFrame),
                                   1, 2);
    specificationLayout->addWidget(mBeatErrorValueLabel, 1, 3);
    specificationLayout->addWidget(createSpecificationLabel(
                                       QStringLiteral("Amplitude H"), specificationFrame),
                                   2, 0);
    specificationLayout->addWidget(mHorizontalAmplitudeValueLabel, 2, 1);
    specificationLayout->addWidget(createSpecificationLabel(
                                       QStringLiteral("Amplitude V"), specificationFrame),
                                   2, 2);
    specificationLayout->addWidget(mVerticalAmplitudeValueLabel, 2, 3);
    specificationLayout->setColumnStretch(1, 1);
    specificationLayout->setColumnStretch(3, 1);
    tableLayout->addWidget(specificationFrame);

    mTable = new QTableWidget(tablePanel);
    mTable->setObjectName(QStringLiteral("WatchAnalysisTable"));
    mTable->setColumnCount(4);
    mTable->setHorizontalHeaderLabels({
        QStringLiteral("Position"),
        QStringLiteral("Rate Error (s/d)"),
        QStringLiteral("Beat Error (ms)"),
        QStringLiteral("Amplitude (°)")
    });
    mTable->verticalHeader()->setVisible(false);
    mTable->verticalHeader()->setDefaultSectionSize(23);
    mTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    for (int column = 1; column < mTable->columnCount(); ++column)
        mTable->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mTable->setSelectionMode(QAbstractItemView::NoSelection);
    mTable->setAlternatingRowColors(true);
    mTable->setFocusPolicy(Qt::NoFocus);
    mTable->setShowGrid(true);
    mTable->setMinimumHeight(300);
    tableLayout->addWidget(mTable, 1);

    mNoteLabel = new QLabel(tablePanel);
    mNoteLabel->setObjectName(QStringLiteral("WatchAnalysisHint"));
    mNoteLabel->setWordWrap(true);
    tableLayout->addWidget(mNoteLabel);

    mStatusLabel = new QLabel(tablePanel);
    mStatusLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    mStatusLabel->setWordWrap(true);
    tableLayout->addWidget(mStatusLabel);

    QFrame* graphPanel = createPanel(mExportContentWidget);
    QVBoxLayout* graphLayout = new QVBoxLayout(graphPanel);
    graphLayout->setContentsMargins(10, 8, 10, 10);
    graphLayout->setSpacing(4);
    graphLayout->addWidget(createTitle(QStringLiteral("Radar Rate Display"), graphPanel));

    mRadarPlot = new RadarRatePlotWidget(graphPanel);
    graphLayout->addWidget(mRadarPlot, 1);

    QLabel* legend = new QLabel(
        QStringLiteral("Cyan: average rate by position     White: zero rate     Red: watch-type rate limits"),
        graphPanel);
    legend->setObjectName(QStringLiteral("WatchAnalysisHint"));
    legend->setAlignment(Qt::AlignCenter);
    graphLayout->addWidget(legend);

    contentLayout->addWidget(tablePanel, 10);
    contentLayout->addWidget(graphPanel, 11);
    rootLayout->addWidget(mExportContentWidget, 1);

    QHBoxLayout* footerLayout = new QHBoxLayout();
    footerLayout->setContentsMargins(0, 0, 0, 0);
    footerLayout->addStretch(1);

    mExportButton = new QPushButton(QStringLiteral("Export Image"), this);
    mExportButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    footerLayout->addWidget(mExportButton);
    rootLayout->addLayout(footerLayout);

    connect(mExportButton,
            &QPushButton::clicked,
            this,
            [this] { exportImage(); });
}

void RadarDisplayWidget::exportImage()
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Radar Display"),
        QStringLiteral("Radar_Display.png"),
        QStringLiteral("PNG Image (*.png)"));
    if (fileName.isEmpty())
        return;

    if (!mExportContentWidget || !mExportContentWidget->grab().save(fileName, "PNG"))
        mStatusLabel->setText(QStringLiteral("Unable to export the Radar Display image."));
    else
        mStatusLabel->setText(QStringLiteral("Radar Display image exported to %1").arg(fileName));
}

QStringList RadarDisplayWidget::currentPositions() const
{
    return WatchAnalysis::positionSetDefinition(mPositionMode).positions;
}

void RadarDisplayWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (mPositionNomenclature == nomenclature)
        return;
    mPositionNomenclature = nomenclature;
    if (mNoteLabel)
    {
        mNoteLabel->setText(
            QStringLiteral("A position row is highlighted when rate, position-specific amplitude, or beat error is outside the selected watch-type tolerance. Summary rows use only the measured positions in the active position set. DVm and Φ require %1.")
                .arg(WatchAnalysis::positionListText(
                    {QStringLiteral("CR"), QStringLiteral("CD"),
                     QStringLiteral("CL"), QStringLiteral("CU")},
                    mPositionNomenclature)));
    }
    if (isVisible() && mWatchId > 0)
        refresh();
    else
        clearTable();
}

void RadarDisplayWidget::setPositionMode(int positionMode)
{
    const int normalizedMode =
        WatchAnalysis::normalizePositionMode(positionMode, 6);
    if (mPositionMode == normalizedMode)
        return;

    mPositionMode = normalizedMode;
    if (isVisible() && mWatchId > 0)
        refresh();
    else
        clearTable();
}

void RadarDisplayWidget::setActiveWatch(qint64 watchId, const QString& description)
{
    mWatchId = watchId;
    mWatchDescription = description.trimmed();
    mActiveWatchLabel->setText(
        mWatchId > 0
            ? QStringLiteral("Active record: %1").arg(
                  mWatchDescription.isEmpty()
                      ? QStringLiteral("Record %1").arg(mWatchId)
                      : mWatchDescription)
            : QStringLiteral("No active watch record"));

    if (isVisible())
        refresh();
    else
    {
        applyToleranceProfile({});
        clearTable();
        mStatusLabel->setText(
            mWatchId > 0
                ? QStringLiteral("Open this tab to load the stored position summary.")
                : QStringLiteral("Select an active watch record in Watch Records."));
    }
}

void RadarDisplayWidget::refresh()
{
    if (!mDatabase || !mDatabase->isOpen() || mWatchId <= 0)
    {
        applyToleranceProfile({});
        clearTable();
        mStatusLabel->setText(
            mWatchId <= 0
                ? QStringLiteral("Select an active watch record in Watch Records.")
                : QStringLiteral("The watch database is unavailable."));
        return;
    }

    WatchRecord record;
    QString error;
    if (!mDatabase->watchById(mWatchId, &record, &error))
    {
        applyToleranceProfile({});
        clearTable();
        mStatusLabel->setText(error);
        return;
    }

    const WatchToleranceProfile profile = WatchTolerances::resolvedProfile(
        record.type, record.customToleranceProfile);
    applyToleranceProfile(profile);

    const QVector<WatchPositionStatistics> statistics =
        mDatabase->positionStatistics(mWatchId, &error);
    if (!error.isEmpty())
    {
        clearTable();
        mStatusLabel->setText(error);
        return;
    }

    populateTable(statistics, profile);
    if (!profile.valid)
    {
        mStatusLabel->setText(
            WatchTolerances::isCustomWatchType(record.type)
                ? QStringLiteral("This Custom watch record has missing or invalid Watch Parameters. Edit the record and define them before using tolerance analysis.")
                : QStringLiteral("This record has no supported Watch Type. Edit the record and select a standard profile or Custom."));
    }
    else if (statistics.isEmpty())
    {
        mStatusLabel->setText(
            QStringLiteral("No completed position measurements are stored for this watch."));
    }
    else
    {
        mStatusLabel->clear();
    }
}

void RadarDisplayWidget::applyToleranceProfile(
    const WatchToleranceProfile& profile)
{
    mToleranceProfile = profile;
    if (!profile.valid)
    {
        mWatchTypeValueLabel->setText(QStringLiteral("—"));
        mRateToleranceValueLabel->setText(QStringLiteral("—"));
        mHorizontalAmplitudeValueLabel->setText(QStringLiteral("—"));
        mVerticalAmplitudeValueLabel->setText(QStringLiteral("—"));
        mBeatErrorValueLabel->setText(QStringLiteral("—"));
        return;
    }

    mWatchTypeValueLabel->setText(profile.watchType);
    mRateToleranceValueLabel->setText(
        formatRange(profile.minimumRateSecondsPerDay,
                    profile.maximumRateSecondsPerDay,
                    QStringLiteral(" s/d"),
                    true));
    mHorizontalAmplitudeValueLabel->setText(
        formatRange(profile.minimumHorizontalAmplitudeDegrees,
                    profile.maximumHorizontalAmplitudeDegrees,
                    QStringLiteral("°")));
    mVerticalAmplitudeValueLabel->setText(
        formatRange(profile.minimumVerticalAmplitudeDegrees,
                    profile.maximumVerticalAmplitudeDegrees,
                    QStringLiteral("°")));
    mBeatErrorValueLabel->setText(
        QStringLiteral("%1 %2 ms")
            .arg(profile.beatErrorMaximumIsExclusive
                     ? QStringLiteral("<")
                     : QStringLiteral("≤"))
            .arg(profile.maximumBeatErrorMilliseconds, 0, 'f', 1));
}

void RadarDisplayWidget::clearTable()
{
    if (mNoteLabel)
    {
        mNoteLabel->setText(
            QStringLiteral("A position row is highlighted when rate, position-specific amplitude, or beat error is outside the selected watch-type tolerance. Summary rows use only the measured positions in the active position set. DVm and Φ require %1.")
                .arg(WatchAnalysis::positionListText(
                    {QStringLiteral("CR"), QStringLiteral("CD"),
                     QStringLiteral("CL"), QStringLiteral("CU")},
                    mPositionNomenclature)));
    }
    const QStringList positions = currentPositions();
    const SummaryRowIndexes rows = summaryRows(positions.size());
    mTable->setRowCount(rows.rowCount);

    for (int row = 0; row < positions.size(); ++row)
    {
        setTableItem(row, 0,
                     WatchAnalysis::shortPositionName(
                         positions.at(row), mPositionNomenclature),
                     QColor(), QColor(),
                     WatchAnalysis::longPositionName(
                         positions.at(row), mPositionNomenclature));
        for (int column = 1; column < 4; ++column)
            setTableItem(row, column, QStringLiteral("—"));
    }

    setTableItem(rows.standardDeviation, 0, QStringLiteral("StdDev"));
    setTableItem(rows.overallAverage, 0, QStringLiteral("Overall Average"));
    setTableItem(rows.averageHorizontal, 0, QStringLiteral("AvgH"));
    setTableItem(rows.averageVertical, 0, QStringLiteral("AvgV"));
    setTableItem(rows.deltaHorizontal, 0, QStringLiteral("DeltaH (MaxH - MinH)"));
    setTableItem(rows.deltaVertical, 0, QStringLiteral("DeltaV (MaxV - MinV)"));
    setTableItem(rows.deltaPeak, 0, QStringLiteral("DeltaPeak"));
    setTableItem(rows.averageVerticalMinusHorizontal, 0,
                 QStringLiteral("AvgV - AvgH"));
    setTableItem(rows.deltaRateClMinusCu, 0,
                 WatchAnalysis::deltaRateLabel(mPositionNomenclature));
    setTableItem(rows.dvmPhi, 0, QStringLiteral("DVm"));

    for (int row = rows.standardDeviation; row <= rows.dvmPhi; ++row)
    {
        for (int column = 1; column < 4; ++column)
            setTableItem(row, column, QStringLiteral("—"));
    }
    setTableItem(rows.dvmPhi, 2, QStringLiteral("Φ"));
    setTableItem(rows.dvmPhi, 3, QStringLiteral("—"));

    QVector<RadarRateValue> values;
    values.reserve(positions.size());
    for (const QString& position : positions)
        values.push_back({position,
                          WatchAnalysis::shortPositionName(
                              position, mPositionNomenclature),
                          0.0, false});

    const double minimumRate = mToleranceProfile.valid
        ? mToleranceProfile.minimumRateSecondsPerDay
        : kFallbackMinimumRate;
    const double maximumRate = mToleranceProfile.valid
        ? mToleranceProfile.maximumRateSecondsPerDay
        : kFallbackMaximumRate;
    mRadarPlot->setValues(values, minimumRate, maximumRate);
}

void RadarDisplayWidget::populateTable(
    const QVector<WatchPositionStatistics>& statistics,
    const WatchToleranceProfile& profile)
{
    const WatchAnalysis::PositionSetDefinition& positionSet =
        WatchAnalysis::positionSetDefinition(mPositionMode);
    const QStringList positions = positionSet.positions;
    const SummaryRowIndexes rows = summaryRows(positions.size());
    mTable->setRowCount(rows.rowCount);

    QVector<double> rates;
    QVector<double> amplitudes;
    QVector<double> beatErrors;
    QVector<double> horizontalRates;
    QVector<double> horizontalAmplitudes;
    QVector<double> horizontalBeatErrors;
    QVector<double> verticalRates;
    QVector<double> verticalAmplitudes;
    QVector<double> verticalBeatErrors;
    QVector<RadarRateValue> radarValues;
    radarValues.reserve(positions.size());

    const WatchPositionStatistics* clStatistics = nullptr;
    const WatchPositionStatistics* cuStatistics = nullptr;

    const QColor outOfRangeBackground = ChronoPulseTheme::isLight()
        ? QColor(255, 229, 233)
        : QColor(74, 29, 43);
    const QColor outOfRangeForeground = ChronoPulsePlotColors::Red;

    for (int row = 0; row < positions.size(); ++row)
    {
        const QString& position = positions.at(row);
        const auto it = std::find_if(
            statistics.cbegin(), statistics.cend(),
            [&position](const WatchPositionStatistics& value)
            {
                return value.position.compare(position, Qt::CaseInsensitive) == 0;
            });

        setTableItem(row, 0,
                     WatchAnalysis::shortPositionName(
                         position, mPositionNomenclature),
                     QColor(), QColor(),
                     WatchAnalysis::longPositionName(
                         position, mPositionNomenclature));
        if (it == statistics.cend() || it->sampleCount <= 0
            || !std::isfinite(it->averageRateSecondsPerDay)
            || !std::isfinite(it->averageAmplitudeDegrees)
            || !std::isfinite(it->averageBeatErrorMilliseconds))
        {
            for (int column = 1; column < 4; ++column)
                setTableItem(row, column, QStringLiteral("—"));
            radarValues.push_back({position,
                                   WatchAnalysis::shortPositionName(
                                       position, mPositionNomenclature),
                                   0.0, false});
            continue;
        }

        bool rateOutOfRange = false;
        bool amplitudeOutOfRange = false;
        bool beatErrorOutOfRange = false;
        double amplitudeMinimum = 0.0;
        double amplitudeMaximum = 0.0;

        const bool horizontal = WatchTolerances::isHorizontalPosition(position);
        if (profile.valid)
        {
            rateOutOfRange =
                it->averageRateSecondsPerDay < profile.minimumRateSecondsPerDay
                || it->averageRateSecondsPerDay > profile.maximumRateSecondsPerDay;

            amplitudeMinimum = horizontal
                ? profile.minimumHorizontalAmplitudeDegrees
                : profile.minimumVerticalAmplitudeDegrees;
            amplitudeMaximum = horizontal
                ? profile.maximumHorizontalAmplitudeDegrees
                : profile.maximumVerticalAmplitudeDegrees;
            amplitudeOutOfRange =
                it->averageAmplitudeDegrees < amplitudeMinimum
                || it->averageAmplitudeDegrees > amplitudeMaximum;

            beatErrorOutOfRange = profile.beatErrorMaximumIsExclusive
                ? it->averageBeatErrorMilliseconds
                      >= profile.maximumBeatErrorMilliseconds
                : it->averageBeatErrorMilliseconds
                      > profile.maximumBeatErrorMilliseconds;
        }

        const bool rowOutOfRange = rateOutOfRange
                                || amplitudeOutOfRange
                                || beatErrorOutOfRange;
        const QColor rowBackground = rowOutOfRange
            ? outOfRangeBackground
            : QColor();
        setTableItem(row,
                     0,
                     WatchAnalysis::shortPositionName(
                         position, mPositionNomenclature),
                     rowOutOfRange ? outOfRangeForeground : QColor(),
                     rowBackground,
                     QStringLiteral("%1 — %2")
                         .arg(WatchAnalysis::longPositionName(
                                  position, mPositionNomenclature),
                              horizontal
                                  ? QStringLiteral("Horizontal position")
                                  : QStringLiteral("Vertical position")));
        setTableItem(
            row, 1, formatRate(it->averageRateSecondsPerDay),
            rateOutOfRange ? outOfRangeForeground : QColor(),
            rowBackground,
            profile.valid
                ? QStringLiteral("Acceptable rate: %1")
                      .arg(formatRange(profile.minimumRateSecondsPerDay,
                                       profile.maximumRateSecondsPerDay,
                                       QStringLiteral(" s/d"), true))
                : QString());
        setTableItem(
            row, 2, formatBeatError(it->averageBeatErrorMilliseconds),
            beatErrorOutOfRange ? outOfRangeForeground : QColor(),
            rowBackground,
            profile.valid
                ? QStringLiteral("Acceptable beat error: %1 %2 ms")
                      .arg(profile.beatErrorMaximumIsExclusive
                               ? QStringLiteral("<")
                               : QStringLiteral("≤"))
                      .arg(profile.maximumBeatErrorMilliseconds, 0, 'f', 1)
                : QString());
        setTableItem(
            row, 3, formatAmplitude(it->averageAmplitudeDegrees),
            amplitudeOutOfRange ? outOfRangeForeground : QColor(),
            rowBackground,
            profile.valid
                ? QStringLiteral("Acceptable %1 amplitude: %2")
                      .arg(horizontal
                               ? QStringLiteral("horizontal")
                               : QStringLiteral("vertical"))
                      .arg(formatRange(amplitudeMinimum,
                                       amplitudeMaximum,
                                       QStringLiteral("°")))
                : QString());

        rates.push_back(it->averageRateSecondsPerDay);
        amplitudes.push_back(it->averageAmplitudeDegrees);
        beatErrors.push_back(it->averageBeatErrorMilliseconds);

        if (horizontal)
        {
            horizontalRates.push_back(it->averageRateSecondsPerDay);
            horizontalAmplitudes.push_back(it->averageAmplitudeDegrees);
            horizontalBeatErrors.push_back(it->averageBeatErrorMilliseconds);
        }
        else
        {
            verticalRates.push_back(it->averageRateSecondsPerDay);
            verticalAmplitudes.push_back(it->averageAmplitudeDegrees);
            verticalBeatErrors.push_back(it->averageBeatErrorMilliseconds);
        }

        if (position.compare(QStringLiteral("CL"), Qt::CaseInsensitive) == 0)
            clStatistics = &(*it);
        else if (position.compare(QStringLiteral("CU"), Qt::CaseInsensitive) == 0)
            cuStatistics = &(*it);

        radarValues.push_back({position,
                               WatchAnalysis::shortPositionName(
                                   position, mPositionNomenclature),
                               it->averageRateSecondsPerDay, true});
    }

    const SummaryValues rateSummary = summarize(rates);
    const SummaryValues amplitudeSummary = summarize(amplitudes);
    const SummaryValues beatSummary = summarize(beatErrors);
    const SummaryValues horizontalRateSummary = summarize(horizontalRates);
    const SummaryValues horizontalAmplitudeSummary = summarize(horizontalAmplitudes);
    const SummaryValues horizontalBeatSummary = summarize(horizontalBeatErrors);
    const SummaryValues verticalRateSummary = summarize(verticalRates);
    const SummaryValues verticalAmplitudeSummary = summarize(verticalAmplitudes);
    const SummaryValues verticalBeatSummary = summarize(verticalBeatErrors);

    const QString standardDeviationToolTip = QStringLiteral(
        "Population standard deviation of all measured positions shown in the active position mode.");
    const QString overallAverageToolTip = QStringLiteral(
        "Average of all measured positions shown in the active position mode.");
    const QString averageHorizontalToolTip = QStringLiteral(
        "AvgH is the average of the measured horizontal positions in the active set: %1.")
            .arg(WatchAnalysis::positionListText(positionSet.horizontalPositions, mPositionNomenclature));
    const QString averageVerticalToolTip = QStringLiteral(
        "AvgV is the average of the measured vertical positions in the active set: %1.")
            .arg(WatchAnalysis::positionListText(positionSet.verticalPositions, mPositionNomenclature));
    const QString deltaHorizontalToolTip = QStringLiteral(
        "DeltaH is MaxH - MinH: the largest measured horizontal-position value minus the smallest. At least two horizontal positions are required.");
    const QString deltaVerticalToolTip = QStringLiteral(
        "DeltaV is MaxV - MinV: the largest measured vertical-position value minus the smallest. At least two vertical positions are required.");
    const QString deltaPeakToolTip = QStringLiteral(
        "DeltaPeak is the largest measured value minus the smallest measured value across all individual test positions in the active position set. It provides a single measure of positional dependence. At least two measured positions are required.");
    const QString averageDifferenceToolTip = QStringLiteral(
        "AvgV - AvgH is the mean of all measured vertical positions minus the mean of all measured horizontal positions.");
    const bool activeSetSupportsClMinusCu =
        positionSet.positions.contains(QStringLiteral("CL"), Qt::CaseInsensitive)
        && positionSet.positions.contains(QStringLiteral("CU"), Qt::CaseInsensitive);
    const QString deltaRateToolTip = activeSetSupportsClMinusCu
        ? QStringLiteral(
              "%1 is the stored average rate in %2 minus the stored average rate in %3. It is calculated for rate only.")
              .arg(WatchAnalysis::deltaRateLabel(mPositionNomenclature),
                   WatchAnalysis::shortPositionName(
                       QStringLiteral("CL"), mPositionNomenclature),
                   WatchAnalysis::shortPositionName(
                       QStringLiteral("CU"), mPositionNomenclature))
        : QStringLiteral(
              "%1 is not computed for the %2-position set because %3 is not included in that set.")
              .arg(WatchAnalysis::deltaRateLabel(mPositionNomenclature))
              .arg(positionSet.mode)
              .arg(WatchAnalysis::shortPositionName(
                  QStringLiteral("CU"), mPositionNomenclature));

    setTableItem(rows.standardDeviation, 0, QStringLiteral("StdDev"),
                 QColor(), QColor(), standardDeviationToolTip);
    setTableItem(rows.overallAverage, 0, QStringLiteral("Overall Average"),
                 QColor(), QColor(), overallAverageToolTip);
    setTableItem(rows.averageHorizontal, 0, QStringLiteral("AvgH"),
                 QColor(), QColor(), averageHorizontalToolTip);
    setTableItem(rows.averageVertical, 0, QStringLiteral("AvgV"),
                 QColor(), QColor(), averageVerticalToolTip);
    setTableItem(rows.deltaHorizontal, 0, QStringLiteral("DeltaH (MaxH - MinH)"),
                 QColor(), QColor(), deltaHorizontalToolTip);
    setTableItem(rows.deltaVertical, 0, QStringLiteral("DeltaV (MaxV - MinV)"),
                 QColor(), QColor(), deltaVerticalToolTip);
    setTableItem(rows.deltaPeak, 0, QStringLiteral("DeltaPeak"),
                 QColor(), QColor(), deltaPeakToolTip);
    setTableItem(rows.averageVerticalMinusHorizontal, 0,
                 QStringLiteral("AvgV - AvgH"), QColor(), QColor(),
                 averageDifferenceToolTip);
    setTableItem(rows.deltaRateClMinusCu, 0,
                 WatchAnalysis::deltaRateLabel(mPositionNomenclature), QColor(), QColor(),
                 deltaRateToolTip);

    const auto setSummaryRow = [this](int row,
                                      const SummaryValues& rate,
                                      const SummaryValues& amplitude,
                                      const SummaryValues& beat,
                                      const QString& toolTip,
                                      bool rateShowPlus)
    {
        setTableItem(row, 1,
                     rate.valid ? formatRate(rate.average, rateShowPlus)
                                : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
        setTableItem(row, 2,
                     beat.valid ? formatBeatError(beat.average)
                                : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
        setTableItem(row, 3,
                     amplitude.valid ? formatAmplitude(amplitude.average)
                                     : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
    };

    if (rateSummary.valid)
    {
        setTableItem(rows.standardDeviation, 1,
                     formatRate(rateSummary.standardDeviation, false),
                     QColor(), QColor(), standardDeviationToolTip);
        setTableItem(rows.overallAverage, 1,
                     formatRate(rateSummary.average),
                     QColor(), QColor(), overallAverageToolTip);
    }
    else
    {
        setTableItem(rows.standardDeviation, 1, QStringLiteral("—"));
        setTableItem(rows.overallAverage, 1, QStringLiteral("—"));
    }

    if (beatSummary.valid)
    {
        setTableItem(rows.standardDeviation, 2,
                     formatBeatError(beatSummary.standardDeviation),
                     QColor(), QColor(), standardDeviationToolTip);
        setTableItem(rows.overallAverage, 2,
                     formatBeatError(beatSummary.average),
                     QColor(), QColor(), overallAverageToolTip);
    }
    else
    {
        setTableItem(rows.standardDeviation, 2, QStringLiteral("—"));
        setTableItem(rows.overallAverage, 2, QStringLiteral("—"));
    }

    if (amplitudeSummary.valid)
    {
        setTableItem(rows.standardDeviation, 3,
                     formatAmplitude(amplitudeSummary.standardDeviation),
                     QColor(), QColor(), standardDeviationToolTip);
        setTableItem(rows.overallAverage, 3,
                     formatAmplitude(amplitudeSummary.average),
                     QColor(), QColor(), overallAverageToolTip);
    }
    else
    {
        setTableItem(rows.standardDeviation, 3, QStringLiteral("—"));
        setTableItem(rows.overallAverage, 3, QStringLiteral("—"));
    }

    setSummaryRow(rows.averageHorizontal,
                  horizontalRateSummary,
                  horizontalAmplitudeSummary,
                  horizontalBeatSummary,
                  averageHorizontalToolTip,
                  true);
    setSummaryRow(rows.averageVertical,
                  verticalRateSummary,
                  verticalAmplitudeSummary,
                  verticalBeatSummary,
                  averageVerticalToolTip,
                  true);

    const auto setDeltaRow = [this](int row,
                                    const SummaryValues& rate,
                                    const SummaryValues& amplitude,
                                    const SummaryValues& beat,
                                    const QString& toolTip)
    {
        setTableItem(row, 1,
                     rate.valid && rate.count >= 2
                         ? formatRate(rate.delta, false)
                         : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
        setTableItem(row, 2,
                     beat.valid && beat.count >= 2
                         ? formatBeatError(beat.delta)
                         : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
        setTableItem(row, 3,
                     amplitude.valid && amplitude.count >= 2
                         ? formatAmplitude(amplitude.delta)
                         : QStringLiteral("—"),
                     QColor(), QColor(), toolTip);
    };

    setDeltaRow(rows.deltaHorizontal,
                horizontalRateSummary,
                horizontalAmplitudeSummary,
                horizontalBeatSummary,
                deltaHorizontalToolTip);
    setDeltaRow(rows.deltaVertical,
                verticalRateSummary,
                verticalAmplitudeSummary,
                verticalBeatSummary,
                deltaVerticalToolTip);
    // DeltaPeak uses the same max-minus-min range calculation as DeltaH/DeltaV,
    // but across every measured position in the active position set.
    setDeltaRow(rows.deltaPeak,
                rateSummary,
                amplitudeSummary,
                beatSummary,
                deltaPeakToolTip);

    const bool averageRateDifferenceValid =
        verticalRateSummary.valid && horizontalRateSummary.valid;
    const bool averageAmplitudeDifferenceValid =
        verticalAmplitudeSummary.valid && horizontalAmplitudeSummary.valid;
    const bool averageBeatDifferenceValid =
        verticalBeatSummary.valid && horizontalBeatSummary.valid;
    setTableItem(
        rows.averageVerticalMinusHorizontal, 1,
        averageRateDifferenceValid
            ? formatRate(verticalRateSummary.average
                         - horizontalRateSummary.average)
            : QStringLiteral("—"),
        QColor(), QColor(), averageDifferenceToolTip);
    setTableItem(
        rows.averageVerticalMinusHorizontal, 2,
        averageBeatDifferenceValid
            ? formatBeatError(verticalBeatSummary.average
                              - horizontalBeatSummary.average, true)
            : QStringLiteral("—"),
        QColor(), QColor(), averageDifferenceToolTip);
    setTableItem(
        rows.averageVerticalMinusHorizontal, 3,
        averageAmplitudeDifferenceValid
            ? formatAmplitude(verticalAmplitudeSummary.average
                              - horizontalAmplitudeSummary.average, true)
            : QStringLiteral("—"),
        QColor(), QColor(), averageDifferenceToolTip);

    const bool deltaRateValid =
        activeSetSupportsClMinusCu && clStatistics && cuStatistics;
    setTableItem(
        rows.deltaRateClMinusCu, 1,
        deltaRateValid
            ? formatRate(clStatistics->averageRateSecondsPerDay
                         - cuStatistics->averageRateSecondsPerDay)
            : QStringLiteral("—"),
        QColor(), QColor(), deltaRateToolTip);
    setTableItem(rows.deltaRateClMinusCu, 2, QStringLiteral("—"),
                 QColor(), QColor(), deltaRateToolTip);
    setTableItem(rows.deltaRateClMinusCu, 3, QStringLiteral("—"),
                 QColor(), QColor(), deltaRateToolTip);

    WatchAnalysis::DvmPhiResult dvmPhi;
    if (positionSet.supportsDvmPhi)
        dvmPhi = WatchAnalysis::calculateDvmPhi(statistics);

    const QString dvmToolTip = !positionSet.supportsDvmPhi
        ? QStringLiteral(
              "DVm and Φ are not computed for the %1-position set because the "
              "set does not contain all four required cardinal vertical positions: "
              "%2.")
              .arg(positionSet.mode)
              .arg(WatchAnalysis::positionListText(
                  {QStringLiteral("CR"), QStringLiteral("CD"),
                   QStringLiteral("CL"), QStringLiteral("CU")},
                  mPositionNomenclature))
        : (dvmPhi.valid
            ? QStringLiteral(
                  "DVm is the theoretical maximum peak-to-peak vertical rate difference "
                  "at 270° amplitude. It is calculated from %1, with Bessel-function amplitude correction.")
                  .arg(WatchAnalysis::positionListText(
                      {QStringLiteral("CR"), QStringLiteral("CD"),
                       QStringLiteral("CL"), QStringLiteral("CU")},
                      mPositionNomenclature))
            : QStringLiteral(
                  "DVm and Φ require valid stored rate and amplitude measurements in "
                  "all four cardinal vertical positions: %1. "
                  "The result is also undefined when the amplitude correction is too close "
                  "to its approximately 220° zero crossing.")
                  .arg(WatchAnalysis::positionListText(
                      {QStringLiteral("CR"), QStringLiteral("CD"),
                       QStringLiteral("CL"), QStringLiteral("CU")},
                      mPositionNomenclature)));
    setTableItem(rows.dvmPhi, 0, QStringLiteral("DVm"),
                 QColor(), QColor(), dvmToolTip);
    setTableItem(rows.dvmPhi, 1,
                 dvmPhi.valid
                     ? formatRate(dvmPhi.dvmSecondsPerDay, false)
                     : QStringLiteral("—"),
                 QColor(), QColor(), dvmToolTip);
    setTableItem(rows.dvmPhi, 2,
                 QStringLiteral("Φ"),
                 QColor(), QColor(),
                 positionSet.supportsDvmPhi
                     ? QStringLiteral(
                           "Φ is the crown angle measured clockwise from %1 at which "
                           "the fitted centre-of-gravity rate contribution is lowest.")
                           .arg(WatchAnalysis::longPositionName(
                               QStringLiteral("CR"), mPositionNomenclature))
                     : dvmToolTip);
    setTableItem(rows.dvmPhi, 3,
                 dvmPhi.phiValid
                     ? QStringLiteral("%1°").arg(qRound(dvmPhi.phiDegrees))
                     : QStringLiteral("—"),
                 QColor(), QColor(), dvmToolTip);

    const double minimumRate = profile.valid
        ? profile.minimumRateSecondsPerDay
        : kFallbackMinimumRate;
    const double maximumRate = profile.valid
        ? profile.maximumRateSecondsPerDay
        : kFallbackMaximumRate;
    mRadarPlot->setValues(radarValues, minimumRate, maximumRate);
}

RadarDisplayWidget::SummaryValues RadarDisplayWidget::summarize(
    const QVector<double>& values)
{
    SummaryValues result;

    QVector<double> finiteValues;
    finiteValues.reserve(values.size());
    for (double value : values)
    {
        if (std::isfinite(value))
            finiteValues.push_back(value);
    }

    if (finiteValues.isEmpty())
        return result;

    result.count = finiteValues.size();
    double sum = 0.0;
    for (double value : finiteValues)
        sum += value;
    result.average = sum / static_cast<double>(result.count);

    double squaredDifferenceSum = 0.0;
    for (double value : finiteValues)
    {
        const double difference = value - result.average;
        squaredDifferenceSum += difference * difference;
    }
    result.standardDeviation = std::sqrt(
        squaredDifferenceSum / static_cast<double>(result.count));

    const auto bounds = std::minmax_element(
        finiteValues.cbegin(), finiteValues.cend());
    result.delta = *bounds.second - *bounds.first;
    result.valid = true;
    return result;
}

QString RadarDisplayWidget::formatRate(double value, bool showPlus)
{
    return QStringLiteral("%1%2")
        .arg(showPlus && value > 0.0 ? QStringLiteral("+") : QString())
        .arg(value, 0, 'f', 1);
}

QString RadarDisplayWidget::formatAmplitude(double value, bool showPlus)
{
    return QStringLiteral("%1%2")
        .arg(showPlus && value > 0.0 ? QStringLiteral("+") : QString())
        .arg(value, 0, 'f', 1);
}

QString RadarDisplayWidget::formatBeatError(double value, bool showPlus)
{
    return QStringLiteral("%1%2")
        .arg(showPlus && value > 0.0 ? QStringLiteral("+") : QString())
        .arg(value, 0, 'f', 2);
}

QString RadarDisplayWidget::formatRange(double minimum,
                                        double maximum,
                                        const QString& suffix,
                                        bool showPlus)
{
    const auto formatValue = [showPlus](double value)
    {
        const QString prefix = showPlus && value > 0.0
            ? QStringLiteral("+")
            : QString();
        const int decimals = qAbs(value - std::round(value)) < 0.001 ? 0 : 1;
        return prefix + QString::number(value, 'f', decimals);
    };
    return QStringLiteral("%1 to %2%3")
        .arg(formatValue(minimum))
        .arg(formatValue(maximum))
        .arg(suffix);
}

void RadarDisplayWidget::setTableItem(int row,
                                      int column,
                                      const QString& text,
                                      const QColor& foreground,
                                      const QColor& background,
                                      const QString& toolTip)
{
    QTableWidgetItem* item = mTable->item(row, column);
    if (!item)
    {
        item = new QTableWidgetItem;
        mTable->setItem(row, column, item);
    }
    item->setText(text);
    item->setToolTip(toolTip);
    item->setTextAlignment(Qt::AlignCenter);
    item->setForeground(foreground.isValid()
                            ? QBrush(foreground)
                            : QBrush(ChronoPulsePlotColors::TextPrimary));
    item->setBackground(background.isValid()
                            ? QBrush(background)
                            : QBrush(Qt::NoBrush));

    const int summaryStartRow = currentPositions().size();
    QFont tableFont = item->font();
    tableFont.setBold(row >= summaryStartRow);
    item->setFont(tableFont);
}
