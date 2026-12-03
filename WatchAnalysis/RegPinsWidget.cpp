#include "RegPinsWidget.h"

#include "ChronoPulseThemeColors.h"
#include "RegPinsPlotWidget.h"
#include "PositionSetDefinition.h"
#include "WatchAnalysisCommon.h"

#include <QAbstractItemView>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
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

QLabel* createFieldLabel(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return label;
}

QLabel* createValueLabel(QWidget* parent)
{
    QLabel* label = new QLabel(QStringLiteral("—"), parent);
    label->setObjectName(QStringLiteral("WatchAnalysisToleranceValue"));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QString joinedMissingPositions(const QStringList& positions)
{
    return positions.isEmpty() ? QString() : positions.join(QStringLiteral(", "));
}
}

RegPinsWidget::RegPinsWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent)
    , mDatabase(database)
{
    setObjectName(QStringLiteral("RegPinsTab"));
    buildUi();
    updatePositionModeUi();
    clearDisplay(QStringLiteral("Select an active watch record in Watch Records."));
}

void RegPinsWidget::buildUi()
{
    QVBoxLayout* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    mExportContentWidget = new QWidget(this);
    mExportContentWidget->setObjectName(QStringLiteral("RegPinsExportContent"));
    QVBoxLayout* exportLayout = new QVBoxLayout(mExportContentWidget);
    exportLayout->setContentsMargins(0, 0, 0, 0);
    exportLayout->setSpacing(6);

    mActiveWatchLabel = new QLabel(QStringLiteral("No active watch record"),
                                   mExportContentWidget);
    mActiveWatchLabel->setObjectName(QStringLiteral("WatchAnalysisActiveRecord"));
    mActiveWatchLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    exportLayout->addWidget(mActiveWatchLabel);

    QHBoxLayout* contentLayout = new QHBoxLayout();
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(8);

    QFrame* plotPanel = createPanel(mExportContentWidget);
    QVBoxLayout* plotLayout = new QVBoxLayout(plotPanel);
    plotLayout->setContentsMargins(10, 8, 10, 10);
    plotLayout->setSpacing(5);
    plotLayout->addWidget(createTitle(QStringLiteral("Regulator Pins Grid"), plotPanel));

    mPlot = new RegPinsPlotWidget(plotPanel);
    plotLayout->addWidget(mPlot, 1);

    mPositionHintLabel = new QLabel(plotPanel);
    mPositionHintLabel->setObjectName(QStringLiteral("WatchAnalysisHint"));
    mPositionHintLabel->setAlignment(Qt::AlignCenter);
    mPositionHintLabel->setWordWrap(true);
    plotLayout->addWidget(mPositionHintLabel);

    QFrame* resultPanel = createPanel(mExportContentWidget);
    QVBoxLayout* resultLayout = new QVBoxLayout(resultPanel);
    resultLayout->setContentsMargins(10, 8, 10, 10);
    resultLayout->setSpacing(6);
    resultLayout->addWidget(createTitle(QStringLiteral("Adjustment Analysis"), resultPanel));

    mResultLabel = new QLabel(resultPanel);
    mResultLabel->setObjectName(QStringLiteral("WatchAnalysisSectionTitle"));
    mResultLabel->setWordWrap(true);
    mResultLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    resultLayout->addWidget(mResultLabel);

    mExplanationLabel = new QLabel(resultPanel);
    mExplanationLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    mExplanationLabel->setWordWrap(true);
    mExplanationLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    resultLayout->addWidget(mExplanationLabel);

    QFrame* metricsFrame = new QFrame(resultPanel);
    metricsFrame->setObjectName(QStringLiteral("WatchAnalysisTolerancePanel"));
    QGridLayout* metricsLayout = new QGridLayout(metricsFrame);
    metricsLayout->setContentsMargins(7, 5, 7, 5);
    metricsLayout->setHorizontalSpacing(7);
    metricsLayout->setVerticalSpacing(4);

    mDialRangeValueLabel = createValueLabel(metricsFrame);
    mVerticalRangeValueLabel = createValueLabel(metricsFrame);
    mDialAverageValueLabel = createValueLabel(metricsFrame);
    mVerticalAverageValueLabel = createValueLabel(metricsFrame);
    mGapValueLabel = createValueLabel(metricsFrame);
    mDeltaValueLabel = createValueLabel(metricsFrame);

    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Dial Range"), metricsFrame), 0, 0);
    metricsLayout->addWidget(mDialRangeValueLabel, 0, 1);
    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Vertical Range"), metricsFrame), 1, 0);
    metricsLayout->addWidget(mVerticalRangeValueLabel, 1, 1);
    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Dial Average"), metricsFrame), 2, 0);
    metricsLayout->addWidget(mDialAverageValueLabel, 2, 1);
    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Vertical Average"), metricsFrame), 3, 0);
    metricsLayout->addWidget(mVerticalAverageValueLabel, 3, 1);
    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Range Gap"), metricsFrame), 4, 0);
    metricsLayout->addWidget(mGapValueLabel, 4, 1);
    metricsLayout->addWidget(createFieldLabel(QStringLiteral("Overall Delta"), metricsFrame), 5, 0);
    metricsLayout->addWidget(mDeltaValueLabel, 5, 1);
    metricsLayout->setColumnStretch(1, 1);
    resultLayout->addWidget(metricsFrame);

    mPositionTable = new QTableWidget(resultPanel);
    mPositionTable->setObjectName(QStringLiteral("WatchAnalysisTable"));
    mPositionTable->setColumnCount(2);
    mPositionTable->setRowCount(currentPositions().size());
    mPositionTable->setHorizontalHeaderLabels({
        QStringLiteral("Position"),
        QStringLiteral("Average Rate (s/d)")
    });
    mPositionTable->verticalHeader()->setVisible(false);
    mPositionTable->verticalHeader()->setDefaultSectionSize(24);
    mPositionTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    mPositionTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    mPositionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mPositionTable->setSelectionMode(QAbstractItemView::NoSelection);
    mPositionTable->setAlternatingRowColors(true);
    mPositionTable->setFocusPolicy(Qt::NoFocus);
    mPositionTable->setShowGrid(true);
    mPositionTable->setMinimumHeight(190);
    resultLayout->addWidget(mPositionTable, 1);

    QLabel* caveatLabel = new QLabel(
        QStringLiteral("Assumption: the movement is properly serviced, the balance is properly "
                       "poised, and the collet is centered. If the ranges touch or overlap but "
                       "Delta remains large, the cause is likely somewhere other than the "
                       "regulator pins."),
        resultPanel);
    caveatLabel->setObjectName(QStringLiteral("WatchAnalysisHint"));
    caveatLabel->setWordWrap(true);
    resultLayout->addWidget(caveatLabel);

    mStatusLabel = new QLabel(resultPanel);
    mStatusLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    mStatusLabel->setWordWrap(true);
    resultLayout->addWidget(mStatusLabel);

    contentLayout->addWidget(plotPanel, 13);
    contentLayout->addWidget(resultPanel, 9);
    exportLayout->addLayout(contentLayout, 1);
    rootLayout->addWidget(mExportContentWidget, 1);

    QHBoxLayout* footerLayout = new QHBoxLayout();
    footerLayout->setContentsMargins(0, 0, 0, 0);
    footerLayout->addStretch(1);

    mExportButton = new QPushButton(QStringLiteral("Export Image"), this);
    mExportButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    footerLayout->addWidget(mExportButton);
    rootLayout->addLayout(footerLayout);

    connect(mExportButton, &QPushButton::clicked, this, [this]
    {
        exportImage();
    });
}

void RegPinsWidget::setActiveWatch(qint64 watchId, const QString& description)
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
        clearDisplay(mWatchId > 0
                         ? QStringLiteral("Open this tab to analyze the stored %1-position rates.")
                               .arg(mPositionMode)
                         : QStringLiteral("Select an active watch record in Watch Records."));
}

void RegPinsWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (mPositionNomenclature == nomenclature)
        return;
    mPositionNomenclature = nomenclature;
    updatePositionModeUi();
    if (isVisible() && mWatchId > 0)
        refresh();
}

void RegPinsWidget::setPositionMode(int positionMode)
{
    const int normalizedMode =
        WatchAnalysis::normalizePositionMode(positionMode, 6);
    if (mPositionMode == normalizedMode)
        return;

    mPositionMode = normalizedMode;
    updatePositionModeUi();

    if (isVisible() && mWatchId > 0)
    {
        refresh();
        return;
    }

    clearDisplay(
        mWatchId > 0
            ? QStringLiteral("Open this tab to analyze the stored %1-position rates.")
                  .arg(mPositionMode)
            : QStringLiteral("Select an active watch record in Watch Records."));
}

QStringList RegPinsWidget::currentPositions() const
{
    return WatchAnalysis::positionSetDefinition(mPositionMode).positions;
}

QStringList RegPinsWidget::dialPositions() const
{
    return WatchAnalysis::positionSetDefinition(mPositionMode).horizontalPositions;
}

QStringList RegPinsWidget::verticalPositions() const
{
    return WatchAnalysis::positionSetDefinition(mPositionMode).verticalPositions;
}

void RegPinsWidget::updatePositionModeUi()
{
    const WatchAnalysis::PositionSetDefinition& definition =
        WatchAnalysis::positionSetDefinition(mPositionMode);
    const QString dialText = WatchAnalysis::positionListText(
        definition.horizontalPositions, mPositionNomenclature);
    const QString verticalText = WatchAnalysis::positionListText(
        definition.verticalPositions, mPositionNomenclature);

    if (mPositionHintLabel)
    {
        QString hint = QStringLiteral(
            "%1-position mode. Dial input: %2. Vertical input: %3. "
            "The shaded green band marks a touching or overlapping range.")
                .arg(definition.mode)
                .arg(dialText)
                .arg(verticalText);
        if (!definition.supportsRegPinsRecommendation)
            hint += QStringLiteral(" %1").arg(definition.regPinsUnavailableReason);
        mPositionHintLabel->setText(hint);
    }

    if (mPlot)
        mPlot->setPositionLabels(dialText, verticalText);

    if (mPositionTable)
        populatePositionTable({});
}

RegPinsWidget::RangeSummary RegPinsWidget::summarize(const QVector<double>& values)
{
    RangeSummary result;
    if (values.isEmpty())
        return result;

    const auto bounds = std::minmax_element(values.cbegin(), values.cend());
    double sum = 0.0;
    for (double value : values)
        sum += value;

    result.valid = true;
    result.minimum = *bounds.first;
    result.maximum = *bounds.second;
    result.average = sum / static_cast<double>(values.size());
    return result;
}

QString RegPinsWidget::formatRate(double value, bool showPlus)
{
    const double normalized = qFuzzyIsNull(value) ? 0.0 : value;
    return QStringLiteral("%1%2 s/d")
        .arg(showPlus && normalized > 0.0 ? QStringLiteral("+") : QString())
        .arg(normalized, 0, 'f', 1);
}

QString RegPinsWidget::formatRange(const RangeSummary& range)
{
    if (!range.valid)
        return QStringLiteral("—");
    return QStringLiteral("%1 to %2")
        .arg(formatRate(range.minimum), formatRate(range.maximum));
}

void RegPinsWidget::setMetric(QLabel* label, const QString& text)
{
    if (label)
        label->setText(text.isEmpty() ? QStringLiteral("—") : text);
}

void RegPinsWidget::populatePositionTable(
    const QVector<WatchPositionStatistics>& statistics)
{
    const QStringList positions = currentPositions();
    QHash<QString, WatchPositionStatistics> byPosition;
    for (const WatchPositionStatistics& statistic : statistics)
    {
        const QString position = statistic.position.trimmed().toUpper();
        if (positions.contains(position))
            byPosition.insert(position, statistic);
    }
    mPositionTable->setRowCount(positions.size());
    for (int row = 0; row < positions.size(); ++row)
    {
        const QString position = positions.at(row);
        QTableWidgetItem* positionItem = new QTableWidgetItem(
            WatchAnalysis::shortPositionName(
                position, mPositionNomenclature));
        positionItem->setToolTip(WatchAnalysis::displayNameForPosition(
            position, mPositionNomenclature));
        positionItem->setTextAlignment(Qt::AlignCenter);
        mPositionTable->setItem(row, 0, positionItem);

        QTableWidgetItem* rateItem = new QTableWidgetItem(QStringLiteral("—"));
        rateItem->setTextAlignment(Qt::AlignCenter);
        const auto iterator = byPosition.constFind(position);
        if (iterator != byPosition.cend() && iterator->sampleCount > 0 &&
            std::isfinite(iterator->averageRateSecondsPerDay))
        {
            rateItem->setText(formatRate(iterator->averageRateSecondsPerDay));
            rateItem->setToolTip(
                QStringLiteral("Average of %1 stored samples")
                    .arg(iterator->sampleCount));
        }
        mPositionTable->setItem(row, 1, rateItem);
    }
}

void RegPinsWidget::setResult(AnalysisResult result,
                              const QString& heading,
                              const QString& explanation)
{
    mAnalysisResult = result;
    mResultLabel->setText(heading);
    mExplanationLabel->setText(explanation);
    applyThemeColors();
}

void RegPinsWidget::applyThemeColors()
{
    if (mPlot)
        mPlot->update();

    QColor resultColor = ChronoPulsePlotColors::TextPrimary;
    switch (mAnalysisResult)
    {
        case AnalysisResult::ProperlyAdjusted:
            resultColor = ChronoPulsePlotColors::Green;
            break;
        case AnalysisResult::OpenPins:
        case AnalysisResult::ClosePins:
            resultColor = ChronoPulsePlotColors::Amber;
            break;
        case AnalysisResult::WithinTwoSeconds:
            resultColor = ChronoPulsePlotColors::Cyan;
            break;
        case AnalysisResult::Incomplete:
        case AnalysisResult::NotComputed:
        case AnalysisResult::NoData:
            resultColor = ChronoPulsePlotColors::TextMuted;
            break;
    }

    if (mResultLabel)
    {
        // The application QSS assigns a default section-title color, so an
        // inline color is required for the result-specific status tint.
        mResultLabel->setStyleSheet(
            QStringLiteral("color: %1;").arg(resultColor.name()));
    }
}

void RegPinsWidget::clearDisplay(const QString& message)
{
    if (mPlot)
        mPlot->clear();
    if (mPositionTable)
        populatePositionTable({});

    setMetric(mDialRangeValueLabel, QStringLiteral("—"));
    setMetric(mVerticalRangeValueLabel, QStringLiteral("—"));
    setMetric(mDialAverageValueLabel, QStringLiteral("—"));
    setMetric(mVerticalAverageValueLabel, QStringLiteral("—"));
    setMetric(mGapValueLabel, QStringLiteral("—"));
    setMetric(mDeltaValueLabel, QStringLiteral("—"));
    setResult(AnalysisResult::NoData,
              QStringLiteral("No analysis available"),
              message);
    mStatusLabel->setText(message);
}

void RegPinsWidget::refresh()
{
    if (!mDatabase || !mDatabase->isOpen() || mWatchId <= 0)
    {
        clearDisplay(mWatchId <= 0
                         ? QStringLiteral("Select an active watch record in Watch Records.")
                         : QStringLiteral("The watch database is unavailable."));
        return;
    }

    QString error;
    const QVector<WatchPositionStatistics> statistics =
        mDatabase->positionStatistics(mWatchId, &error);
    if (!error.isEmpty())
    {
        clearDisplay(error);
        return;
    }

    populatePositionTable(statistics);

    // Use the one shared set definition for completeness checks and range
    // membership. This keeps 3/5/6/10-position behavior consistent with the
    // selector, Radar Display, traces, and spreadsheet export.
    const WatchAnalysis::PositionSetDefinition& definition =
        WatchAnalysis::positionSetDefinition(mPositionMode);
    const QStringList requiredPositions = definition.positions;
    const QStringList requiredDialPositions = definition.horizontalPositions;
    const QStringList requiredVerticalPositions = definition.verticalPositions;

    QHash<QString, WatchPositionStatistics> byPosition;
    for (const WatchPositionStatistics& statistic : statistics)
    {
        const QString position = statistic.position.trimmed().toUpper();
        if (requiredPositions.contains(position) &&
            statistic.sampleCount > 0 &&
            std::isfinite(statistic.averageRateSecondsPerDay))
        {
            byPosition.insert(position, statistic);
        }
    }

    QVector<double> dialRates;
    QVector<double> verticalRates;
    QVector<double> allRates;
    QStringList missingPositions;

    for (const QString& position : requiredDialPositions)
    {
        const auto iterator = byPosition.constFind(position);
        if (iterator == byPosition.cend())
            missingPositions.push_back(position);
        else
        {
            dialRates.push_back(iterator->averageRateSecondsPerDay);
            allRates.push_back(iterator->averageRateSecondsPerDay);
        }
    }
    for (const QString& position : requiredVerticalPositions)
    {
        const auto iterator = byPosition.constFind(position);
        if (iterator == byPosition.cend())
            missingPositions.push_back(position);
        else
        {
            verticalRates.push_back(iterator->averageRateSecondsPerDay);
            allRates.push_back(iterator->averageRateSecondsPerDay);
        }
    }

    const RangeSummary dial = summarize(dialRates);
    const RangeSummary vertical = summarize(verticalRates);
    const RangeSummary overall = summarize(allRates);

    if (allRates.isEmpty())
    {
        clearDisplay(
            QStringLiteral("No completed %1-position measurements are stored for this watch.")
                .arg(mPositionMode));
        return;
    }

    mPlot->setRanges(dial.valid, dial.minimum, dial.maximum,
                     vertical.valid, vertical.minimum, vertical.maximum);

    setMetric(mDialRangeValueLabel, formatRange(dial));
    setMetric(mVerticalRangeValueLabel, formatRange(vertical));
    setMetric(mDialAverageValueLabel,
              dial.valid ? formatRate(dial.average) : QStringLiteral("—"));
    setMetric(mVerticalAverageValueLabel,
              vertical.valid ? formatRate(vertical.average) : QStringLiteral("—"));
    setMetric(mDeltaValueLabel,
              overall.valid
                  ? QStringLiteral("%1 s/d")
                        .arg(overall.maximum - overall.minimum, 0, 'f', 1)
                  : QStringLiteral("—"));

    if (!missingPositions.isEmpty())
    {
        setMetric(mGapValueLabel, QStringLiteral("—"));
        const QString missing = joinedMissingPositions(
            WatchAnalysis::displayedPositionNames(
                missingPositions, mPositionNomenclature));
        setResult(
            AnalysisResult::Incomplete,
            QStringLiteral("Incomplete %1-position analysis").arg(mPositionMode),
            QStringLiteral("A regulator-pin recommendation in %1-position mode requires: %2. "
                           "Missing: %3.")
                .arg(mPositionMode)
                .arg(WatchAnalysis::positionListText(
                    requiredPositions, mPositionNomenclature))
                .arg(missing));
        mStatusLabel->setText(
            QStringLiteral("Available rates are shown provisionally; no open/close recommendation is made."));
        return;
    }

    if (!definition.supportsRegPinsRecommendation)
    {
        setMetric(mGapValueLabel, QStringLiteral("—"));
        setResult(
            AnalysisResult::NotComputed,
            QStringLiteral("Reg Pins not computed for the %1-position set")
                .arg(definition.mode),
            definition.regPinsUnavailableReason);
        mStatusLabel->setText(
            QStringLiteral("All %1 positions are present, but no regulator-pin recommendation is computed because a two-position Dial range is unavailable.")
                .arg(definition.mode));
        return;
    }

    const bool rangesOverlap =
        dial.minimum <= vertical.maximum && vertical.minimum <= dial.maximum;
    if (rangesOverlap)
    {
        setMetric(mGapValueLabel, QStringLiteral("0.0 s/d (overlap)"));
        setResult(
            AnalysisResult::ProperlyAdjusted,
            QStringLiteral("Regulator pins appear properly adjusted"),
            QStringLiteral("The Dial and Vertical rate ranges touch or overlap."));
        mStatusLabel->setText(QStringLiteral("Complete %1-position analysis.").arg(mPositionMode));
        return;
    }

    const bool dialAboveVertical = dial.minimum > vertical.maximum;
    const double gap = dialAboveVertical
        ? dial.minimum - vertical.maximum
        : vertical.minimum - dial.maximum;
    setMetric(mGapValueLabel, QStringLiteral("%1 s/d").arg(gap, 0, 'f', 1));

    if (gap <= 2.0)
    {
        setResult(
            AnalysisResult::WithinTwoSeconds,
            QStringLiteral("Within 2 s/day — no adjustment indicated"),
            dialAboveVertical
                ? QStringLiteral("The lowest Dial rate is %1 s/day above the highest Vertical rate, "
                                 "which does not exceed the adjustment threshold.").arg(gap, 0, 'f', 1)
                : QStringLiteral("The highest Dial rate is %1 s/day below the lowest Vertical rate, "
                                 "which does not exceed the adjustment threshold.").arg(gap, 0, 'f', 1));
        mStatusLabel->setText(QStringLiteral("Complete %1-position analysis.").arg(mPositionMode));
        return;
    }

    if (dialAboveVertical)
    {
        setResult(
            AnalysisResult::ClosePins,
            QStringLiteral("Regulator pins need to be closed"),
            QStringLiteral("The lowest Dial rate is %1 s/day above the highest Vertical rate.")
                .arg(gap, 0, 'f', 1));
    }
    else
    {
        setResult(
            AnalysisResult::OpenPins,
            QStringLiteral("Regulator pins need to be opened"),
            QStringLiteral("The highest Dial rate is %1 s/day below the lowest Vertical rate.")
                .arg(gap, 0, 'f', 1));
    }
    mStatusLabel->setText(QStringLiteral("Complete %1-position analysis.").arg(mPositionMode));
}

void RegPinsWidget::exportImage()
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Reg Pins Analysis"),
        QStringLiteral("Reg_Pins.png"),
        QStringLiteral("PNG Image (*.png)"));
    if (fileName.isEmpty())
        return;

    if (!mExportContentWidget || !mExportContentWidget->grab().save(fileName, "PNG"))
        mStatusLabel->setText(QStringLiteral("Unable to export the Reg Pins image."));
    else
        mStatusLabel->setText(QStringLiteral("Reg Pins image exported to %1").arg(fileName));
}
