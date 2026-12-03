#include "TotalTraceWidget.h"
#include "StyledTrace.h"

#include "WatchAnalysisCommon.h"
#include "TraceNavigationWidget.h"
#include "qcustomplot.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPen>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QTimer>
#include <QShowEvent>
#include <QHideEvent>
#include <QResizeEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
// A visible live trace requests at most one prepared frame per second.
constexpr int kLivePlotRefreshMilliseconds = 1000;

enum ValueSelector
{
    SelectRate = 0,
    SelectAmplitude = 1,
    SelectBeatError = 2
};

QFrame* createPanel(QWidget* parent)
{
    QFrame* panel = new QFrame(parent);
    panel->setObjectName(QStringLiteral("WatchAnalysisPanel"));
    panel->setFrameShape(QFrame::StyledPanel);
    return panel;
}

QLabel* createPlotTitle(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchAnalysisPlotTitle"));
    return label;
}

QFrame* createPlotPanel(const QString& title,
                        const QString& yLabel,
                        QCustomPlot** plot,
                        QWidget* parent)
{
    QFrame* panel = createPanel(parent);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 3, 8, 4);
    layout->setSpacing(1);
    layout->addWidget(createPlotTitle(title, panel));
    *plot = new QCustomPlot(panel);
    WatchAnalysis::configureTracePlot(*plot, yLabel);
    layout->addWidget(*plot, 1);
    return panel;
}
}

TotalTraceWidget::TotalTraceWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent)
    , mDatabase(database)
{
    setObjectName(QStringLiteral("TotalTraceTab"));
    buildUi();
    mLoader = new WatchAnalysis::TraceLoader(
        [this](WatchAnalysis::TraceResult result) { acceptTrace(std::move(result)); }, this);
    mNavigation->setViewInvalidated([this] { cancelTrace(); });
    mResizeTimer = new QTimer(this);
    mResizeTimer->setSingleShot(true);
    mResizeTimer->setInterval(150);
    connect(mResizeTimer, &QTimer::timeout, this, [this] { refresh(); });
    setProperty("traceLoading", false);
    clearPlots(QStringLiteral("Select an active watch record in Watch Records."));
}

void TotalTraceWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (mPositionNomenclature == nomenclature)
        return;
    mPositionNomenclature = nomenclature;
    updatePositionLabels();
}

void TotalTraceWidget::buildUi()
{
    QVBoxLayout* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(4);

    QFrame* controlPanel = createPanel(this);
    QHBoxLayout* controls = new QHBoxLayout(controlPanel);
    controls->setContentsMargins(10, 4, 10, 4);
    controls->setSpacing(7);

    mActiveWatchLabel = new QLabel(QStringLiteral("No active watch record"), controlPanel);
    mActiveWatchLabel->setObjectName(QStringLiteral("WatchAnalysisActiveRecord"));
    mActiveWatchLabel->setMinimumWidth(330);
    mActiveWatchLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    controls->addWidget(mActiveWatchLabel, 1);

    QLabel* rangeLabel = new QLabel(QStringLiteral("Time Range"), controlPanel);
    rangeLabel->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    controls->addWidget(rangeLabel);

    mTimeRangeComboBox = new QComboBox(controlPanel);
    WatchAnalysis::addTraceTimeRangeOptions(mTimeRangeComboBox);
    mTimeRangeComboBox->setMinimumWidth(125);
    controls->addWidget(mTimeRangeComboBox);

    mSmoothingCheckBox = new QCheckBox(QStringLiteral("Smoothing"), controlPanel);
    mSmoothingCheckBox->setChecked(true);
    controls->addWidget(mSmoothingCheckBox);

    mExportButton = new QPushButton(QStringLiteral("Export Image"), controlPanel);
    mExportButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    controls->addWidget(mExportButton);
    rootLayout->addWidget(controlPanel);

    QHBoxLayout* informationLayout = new QHBoxLayout;
    informationLayout->setContentsMargins(4, 0, 4, 0);
    informationLayout->setSpacing(10);

    mStatusLabel = new QLabel(this);
    mStatusLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    informationLayout->addWidget(mStatusLabel, 1);

    for (const WatchAnalysis::PositionStyle& style : WatchAnalysis::positionStyles())
    {
        QLabel* label = new QLabel(
            QStringLiteral("<span style='color:%1'>■</span>&nbsp;%2")
                .arg(style.color.name(),
                     WatchAnalysis::shortPositionName(
                         style.position, mPositionNomenclature)),
            this);
        label->setObjectName(QStringLiteral("WatchAnalysisLegendItem"));
        label->setTextFormat(Qt::RichText);
        label->setToolTip(WatchAnalysis::longPositionName(
            style.position, mPositionNomenclature));
        label->setVisible(false);
        mLegendLabels.insert(style.position, label);
        informationLayout->addWidget(label);
    }
    rootLayout->addLayout(informationLayout);

    QFrame* ratePanel = createPlotPanel(
        QStringLiteral("Rate Error"), QStringLiteral("Rate Error (s/d)"),
        &mRatePlot, this);
    QFrame* amplitudePanel = createPlotPanel(
        QStringLiteral("Amplitude"), QStringLiteral("Amplitude (°)"),
        &mAmplitudePlot, this);
    QFrame* beatPanel = createPlotPanel(
        QStringLiteral("Beat Error"), QStringLiteral("Beat Error (ms)"),
        &mBeatErrorPlot, this);

    const QStringList positions = WatchAnalysis::allPositions();
    for (const QString& position : positions)
    {
        const QPen pen(WatchAnalysis::colorForPosition(position), 2.0);
        for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
        {
            QCPGraph* graph = plot->addGraph();
            // Use the worker's bounded frame unchanged, including its NaN gaps.
            graph->setAdaptiveSampling(false);
            graph->setName(WatchAnalysis::shortPositionName(
                position, mPositionNomenclature));
            graph->setPen(pen);
            graph->setLineStyle(QCPGraph::lsLine);
        }
    }

    for (const QString& position : positions)
        for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
            WatchAnalysis::configureProvisionalGraph(plot->addGraph(), WatchAnalysis::colorForPosition(position));
    for (const QString& position : positions)
        for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
            WatchAnalysis::configureProvisionalMarkers(plot->addGraph(), WatchAnalysis::colorForPosition(position));
    rootLayout->addWidget(new QLabel(WatchAnalysis::traceStyleLegend(), this));
    rootLayout->addWidget(ratePanel, 1);
    rootLayout->addWidget(amplitudePanel, 1);
    rootLayout->addWidget(beatPanel, 1);

    mNavigation = new WatchAnalysis::TraceNavigationWidget(
        {mRatePlot, mAmplitudePlot, mBeatErrorPlot}, [this] { refresh(); }, this);
    rootLayout->addWidget(mNavigation);

    connect(mTimeRangeComboBox,
            qOverload<int>(&QComboBox::activated),
            this,
            [this](int)
            { mNavigation->selectDuration(mTimeRangeComboBox->currentData().toInt()); });
    connect(mSmoothingCheckBox,
            &QCheckBox::toggled,
            this,
            [this](bool) { refresh(); });
    connect(mExportButton,
            &QPushButton::clicked,
            this,
            [this] { exportImage(); });

}

void TotalTraceWidget::setActiveWatch(qint64 watchId,
                                      const QString& description)
{
    const bool changedWatch = mWatchId != watchId;
    if (changedWatch)
        clearPlots(QStringLiteral("Loading trace…"));
    cancelTrace();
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
    else if (changedWatch || mWatchId <= 0)
        clearPlots(mWatchId > 0
                       ? QStringLiteral("Open this tab to load all stored position traces.")
                       : QStringLiteral("Select an active watch record in Watch Records."));
}

void TotalTraceWidget::beginLiveCapture(qint64 watchId,
                                        const QString& description,
                                        const QString& position)
{
    const QString normalizedPosition = position.trimmed().toUpper();
    if (watchId <= 0 || normalizedPosition.isEmpty())
        return;

    mNavigation->reset();
    cancelTrace();
    mLiveCaptureId = -1;
    mUncommittedLiveTail.clear();
    mLiveCaptureActive = true;
    mLiveCapturePendingCommit = false;
    mLiveWatchId = watchId;
    mLivePosition = normalizedPosition;
    mLiveFirst = mLiveLast = -1;
    mLivePlotThrottle.invalidate();

    // Set the live replacement state before changing the active watch.
    // setActiveWatch() may refresh visible plots, and the old trace for this
    // position must already be filtered out by that refresh.
    setActiveWatch(watchId, description);
}

void TotalTraceWidget::appendLiveSample(qint64 watchId,
                                        const QString& position,
                                        const WatchMeasurementSample& sample)
{
    const QString normalizedPosition = position.trimmed().toUpper();
    if (!mLiveCaptureActive
        || watchId != mLiveWatchId
        || normalizedPosition != mLivePosition)
    {
        return;
    }

    mUncommittedLiveTail.push_back(sample);
    if (mLiveFirst < 0) mLiveFirst = sample.elapsedMilliseconds;
    mLiveLast = sample.elapsedMilliseconds;
    updateLivePlotsIfDue(false);
}

void TotalTraceWidget::samplesStaged(qint64 captureId)
{
    if ((!mLiveCaptureActive && !mLiveCapturePendingCommit) || captureId <= 0)
        return;
    mLiveCaptureId = captureId;
    mUncommittedLiveTail.clear();
}

void TotalTraceWidget::finishLiveCapture()
{
    if (!mLiveCaptureActive && !mLiveCapturePendingCommit)
        return;

    mLiveCaptureActive = false;
    mLiveCapturePendingCommit = true;
    updateLivePlotsIfDue(true);
}

void TotalTraceWidget::clearLiveCapture()
{
    const bool hadLiveCapture = mLiveCaptureActive || mLiveCapturePendingCommit;
    mLiveCaptureActive = false;
    mLiveCapturePendingCommit = false;
    mLiveWatchId = -1;
    mLiveCaptureId = -1;
    mUncommittedLiveTail.clear();
    cancelTrace();
    mLivePosition.clear();
    mLiveFirst = mLiveLast = -1;
    mLivePlotThrottle.invalidate();
    // Ending/discarding a live replacement changes record-wide membership.
    // Reload saved sources so the curve and legend cannot retain a stale live frame.
    if (hadLiveCapture && isVisible())
        refresh();
}

void TotalTraceWidget::refresh()
{
    if (!isVisible()) { cancelTrace(); return; }
    if (!mDatabase || !mDatabase->isOpen() || mWatchId <= 0)
    {
        cancelTrace();
        clearPlots(mWatchId <= 0
            ? QStringLiteral("Select an active watch record in Watch Records.")
            : QStringLiteral("The watch database is unavailable."));
        return;
    }
    WatchAnalysis::TraceRequest request;
    request.databasePath = mDatabase->databaseFilePath();
    request.access = mDatabase->traceReadAccess();
    request.watchId = mWatchId;
    request.viewport = mNavigation->viewport();
    request.smoothing = mSmoothingCheckBox->isChecked();
    request.pixelWidth = std::max(128, mRatePlot->axisRect()->width());
    request.live = (mLiveCaptureActive || mLiveCapturePendingCommit) && mWatchId == mLiveWatchId;
    request.livePosition = mLivePosition;
    request.captureId = mLiveCaptureId;
    request.liveFirst = mLiveFirst;
    request.liveLast = mLiveLast;
    request.tail = mUncommittedLiveTail;
    setProperty("traceLoading", true);
    mStatusLabel->setText(QStringLiteral("Preparing trace…"));
    mExportButton->setEnabled(false);
    mLoader->request(std::move(request));
}

void TotalTraceWidget::updateLivePlotsIfDue(bool force)
{
    if (!isVisible()
        || (!mLiveCaptureActive && !mLiveCapturePendingCommit)
        || mWatchId != mLiveWatchId)
    {
        return;
    }

    // Let a cold history build finish; a new live frame must not repeatedly
    // cancel it. Explicit navigation still supersedes an in-flight request.
    if (!force && mLoader->busy()) return;

    if (!force)
    {
        if (mLivePlotThrottle.isValid()
            && mLivePlotThrottle.elapsed() < kLivePlotRefreshMilliseconds)
        {
            return;
        }
    }

    if (!mLivePlotThrottle.isValid())
        mLivePlotThrottle.start();
    else
        mLivePlotThrottle.restart();

    refresh();
}

void TotalTraceWidget::clearPlots(const QString& message)
{
    mNavigation->reset();
    for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
    {
        if (!plot)
            continue;
        for (int graphIndex = 0; graphIndex < plot->graphCount(); ++graphIndex)
            plot->graph(graphIndex)->data()->clear();
    }
    if (mRatePlot)
        mRatePlot->yAxis->setRange(-10.0, 10.0);
    if (mAmplitudePlot)
        mAmplitudePlot->yAxis->setRange(180.0, 320.0);
    if (mBeatErrorPlot)
        mBeatErrorPlot->yAxis->setRange(0.0, 1.0);
    for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
    {
        if (plot)
            WatchAnalysis::replotWhenReady(plot);
    }

    for (QLabel* label : mLegendLabels)
        label->setVisible(false);
    mStatusLabel->setText(message);
}

void TotalTraceWidget::updatePlots(const QHash<QString, PositionSeries>& series)
{
    const auto& displayedSeries = series;
    qsizetype displayedSampleCount = 0;
    for (const auto& values : displayedSeries) displayedSampleCount += values.x.size();

    setGraphData(mRatePlot, displayedSeries, SelectRate);
    setGraphData(mAmplitudePlot, displayedSeries, SelectAmplitude);
    setGraphData(mBeatErrorPlot, displayedSeries, SelectBeatError);

    QVector<double> allRates;
    QVector<double> allAmplitudes;
    QVector<double> allBeatErrors;
    for (auto it = displayedSeries.cbegin(); it != displayedSeries.cend(); ++it)
    {
        allRates += it.value().rate;
        allAmplitudes += it.value().amplitude;
        allBeatErrors += it.value().beatError;
    }

    WatchAnalysis::setUsefulYRange(mRatePlot, allRates, 10.0);
    WatchAnalysis::setUsefulYRange(mAmplitudePlot, allAmplitudes, 40.0);
    WatchAnalysis::setUsefulYRange(mBeatErrorPlot, allBeatErrors, 0.5);

    for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
        WatchAnalysis::replotWhenReady(plot);

    const QString sourceText = mLiveCaptureActive
        ? QStringLiteral(" • LIVE")
        : (mLiveCapturePendingCommit ? QStringLiteral(" • pending database save")
                                     : QString());

    mStatusLabel->setText(
        QStringLiteral("%1 plotted samples across %2 positions • record %3 • viewing %6–%7%4%5")
            .arg(static_cast<qlonglong>(displayedSampleCount))
            .arg(displayedSeries.size())
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().extent()))
            .arg(mSmoothingCheckBox->isChecked()
                     ? QStringLiteral(" • smoothed")
                     : QString())
            .arg(sourceText)
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().lower()))
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().upper())));
}

void TotalTraceWidget::setGraphData(
    QCustomPlot* plot,
    const QHash<QString, PositionSeries>& seriesByPosition,
    int valueSelector)
{
    const QStringList positions = WatchAnalysis::allPositions();
    for (int graphIndex = 0; graphIndex < positions.size(); ++graphIndex)
    {
        QCPGraph* graph = plot->graph(graphIndex);
        const QString& position = positions.at(graphIndex);
        auto seriesIt = seriesByPosition.constFind(position);
        if (seriesIt == seriesByPosition.cend())
        {
            graph->data()->clear();
            plot->graph(graphIndex + positions.size())->data()->clear();
            plot->graph(graphIndex + 2 * positions.size())->data()->clear();
            continue;
        }

        const QVector<double>& x = seriesIt.value().x;
        const QVector<double>* y = nullptr;
        if (valueSelector == SelectRate)
            y = &seriesIt.value().rate;
        else if (valueSelector == SelectAmplitude)
            y = &seriesIt.value().amplitude;
        else
            y = &seriesIt.value().beatError;

        WatchAnalysis::setStyledTrace(graph, plot->graph(graphIndex + positions.size()),
            x, *y, seriesIt.value().provisional, plot->graph(graphIndex + 2 * positions.size()));
    }
}

void TotalTraceWidget::updatePositionLabels()
{
    const QStringList positions = WatchAnalysis::allPositions();
    for (auto it = mLegendLabels.begin(); it != mLegendLabels.end(); ++it)
    {
        const QColor color = WatchAnalysis::colorForPosition(it.key());
        it.value()->setText(
            QStringLiteral("<span style='color:%1'>■</span>&nbsp;%2")
                .arg(color.name(),
                     WatchAnalysis::shortPositionName(
                         it.key(), mPositionNomenclature)));
        it.value()->setToolTip(WatchAnalysis::longPositionName(
            it.key(), mPositionNomenclature));
    }

    for (int graphIndex = 0; graphIndex < positions.size(); ++graphIndex)
    {
        const QString label = WatchAnalysis::shortPositionName(
            positions.at(graphIndex), mPositionNomenclature);
        for (QCustomPlot* plot : {mRatePlot, mAmplitudePlot, mBeatErrorPlot})
        {
            if (plot && graphIndex < plot->graphCount())
                plot->graph(graphIndex)->setName(label);
        }
    }
}

void TotalTraceWidget::updateLegendVisibility(
    const QStringList& positionsWithData)
{
    // The legend describes this record's data, not just the current viewport.
    for (auto it = mLegendLabels.begin(); it != mLegendLabels.end(); ++it)
        it.value()->setVisible(positionsWithData.contains(it.key()));
}

void TotalTraceWidget::exportImage()
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Total Trace"),
        QStringLiteral("Total_Trace.png"),
        QStringLiteral("PNG Image (*.png)"));
    if (fileName.isEmpty())
        return;

    if (!grab().save(fileName, "PNG"))
        mStatusLabel->setText(QStringLiteral("Unable to export the total trace image."));
    else
        mStatusLabel->setText(QStringLiteral("Total trace image exported to %1").arg(fileName));
}


TotalTraceWidget::~TotalTraceWidget()
{
    // Invalidate callbacks before the widget's members are destroyed.
    delete mLoader;
}

void TotalTraceWidget::acceptTrace(WatchAnalysis::TraceResult result)
{
    setProperty("traceLoading", false);
    if (!isVisible()) return;
    if (!result.error.isEmpty())
    {
        mStatusLabel->setText(QStringLiteral("Unable to load trace: %1").arg(result.error));
        return;
    }
    if (!result.hasSources)
    {
        const bool live = (mLiveCaptureActive || mLiveCapturePendingCommit)
            && mWatchId == mLiveWatchId;
        clearPlots(live ? QStringLiteral("Waiting for live trace samples.")
                        : QStringLiteral("No trace samples are available for this selection."));
        updateLegendVisibility(result.positionsWithData);
        return;
    }
    mNavigation->setExtent(result.extentSeconds);
    mExportButton->setEnabled(true);
    updatePlots(result.series);
    updateLegendVisibility(result.positionsWithData);
}

void TotalTraceWidget::cancelTrace()
{
    if (mLoader) mLoader->cancel();
    setProperty("traceLoading", false);
}

void TotalTraceWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
}

void TotalTraceWidget::hideEvent(QHideEvent* event)
{
    cancelTrace();
    mResizeTimer->stop();
    QWidget::hideEvent(event);
}

void TotalTraceWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (mResizeTimer && isVisible()) mResizeTimer->start();
}
