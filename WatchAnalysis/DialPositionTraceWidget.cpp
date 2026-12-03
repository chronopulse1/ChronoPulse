#include "DialPositionTraceWidget.h"
#include "StyledTrace.h"

#include "ChronoPulseThemeColors.h"
#include "WatchAnalysisCommon.h"
#include "PositionSetDefinition.h"
#include "TraceNavigationWidget.h"
#include "qcustomplot.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QTimer>
#include <QShowEvent>
#include <QHideEvent>
#include <QResizeEvent>
#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
// A visible live trace requests at most one prepared frame per second.
constexpr int kLivePlotRefreshMilliseconds = 1000;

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
}

DialPositionTraceWidget::DialPositionTraceWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent)
    , mDatabase(database)
{
    setObjectName(QStringLiteral("DialPositionTraceTab"));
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

void DialPositionTraceWidget::buildUi()
{
    QVBoxLayout* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    QFrame* controlPanel = createPanel(this);
    QHBoxLayout* controls = new QHBoxLayout(controlPanel);
    controls->setContentsMargins(10, 5, 10, 5);
    controls->setSpacing(7);

    mActiveWatchLabel = new QLabel(QStringLiteral("No active watch record"), controlPanel);
    mActiveWatchLabel->setObjectName(QStringLiteral("WatchAnalysisActiveRecord"));
    mActiveWatchLabel->setMinimumWidth(240);
    mActiveWatchLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    controls->addWidget(mActiveWatchLabel, 1);

    QLabel* positionLabel = new QLabel(QStringLiteral("Position"), controlPanel);
    positionLabel->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    controls->addWidget(positionLabel);

    mPositionComboBox = new QComboBox(controlPanel);
    mPositionComboBox->setMinimumWidth(145);
    rebuildPositionComboBox();
    controls->addWidget(mPositionComboBox);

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

    mStatusLabel = new QLabel(this);
    mStatusLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    mStatusLabel->setMinimumHeight(18);
    rootLayout->addWidget(mStatusLabel);

    QFrame* ratePanel = createPanel(this);
    QVBoxLayout* rateLayout = new QVBoxLayout(ratePanel);
    rateLayout->setContentsMargins(8, 5, 8, 6);
    rateLayout->setSpacing(2);
    rateLayout->addWidget(createPlotTitle(QStringLiteral("Rate Error"), ratePanel));
    mRatePlot = new QCustomPlot(ratePanel);
    WatchAnalysis::configureTracePlot(mRatePlot, QStringLiteral("Rate Error (s/d)"));
    QCPGraph* rateGraph = mRatePlot->addGraph();
    // Prepared frames are already bounded. QCustomPlot's second reduction can
    // move timestamps and swallow NaN gap separators within one screen pixel.
    rateGraph->setAdaptiveSampling(false);
    rateGraph->setPen(QPen(WatchAnalysis::colorForPosition(mPositionComboBox->currentData().toString()), 2.0));
    rateGraph->setName(mPositionComboBox->currentData().toString());
    rateGraph->setLineStyle(QCPGraph::lsLine);
    WatchAnalysis::configureProvisionalGraph(mRatePlot->addGraph(), rateGraph->pen().color());
    WatchAnalysis::configureProvisionalMarkers(mRatePlot->addGraph(), rateGraph->pen().color());
    rateLayout->addWidget(mRatePlot, 1);

    QFrame* amplitudePanel = createPanel(this);
    QVBoxLayout* amplitudeLayout = new QVBoxLayout(amplitudePanel);
    amplitudeLayout->setContentsMargins(8, 5, 8, 6);
    amplitudeLayout->setSpacing(2);
    amplitudeLayout->addWidget(createPlotTitle(QStringLiteral("Amplitude"), amplitudePanel));
    mAmplitudePlot = new QCustomPlot(amplitudePanel);
    WatchAnalysis::configureTracePlot(mAmplitudePlot, QStringLiteral("Amplitude (°)"));
    QCPGraph* amplitudeGraph = mAmplitudePlot->addGraph();
    amplitudeGraph->setAdaptiveSampling(false);
    amplitudeGraph->setPen(QPen(WatchAnalysis::colorForPosition(mPositionComboBox->currentData().toString()), 2.0));
    amplitudeGraph->setName(mPositionComboBox->currentData().toString());
    amplitudeGraph->setLineStyle(QCPGraph::lsLine);
    WatchAnalysis::configureProvisionalGraph(mAmplitudePlot->addGraph(), amplitudeGraph->pen().color());
    WatchAnalysis::configureProvisionalMarkers(mAmplitudePlot->addGraph(), amplitudeGraph->pen().color());
    amplitudeLayout->addWidget(mAmplitudePlot, 1);

    rootLayout->addWidget(ratePanel, 1);
    rootLayout->addWidget(amplitudePanel, 1);

    mNavigation = new WatchAnalysis::TraceNavigationWidget(
        {mRatePlot, mAmplitudePlot}, [this] { refresh(); }, this);
    rootLayout->addWidget(mNavigation);

    rootLayout->addWidget(new QLabel(WatchAnalysis::traceStyleLegend(), this));

    connect(mPositionComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this](int)
            {
                mAllowPositionFallback = false;
                clearPlots(QStringLiteral("Loading position trace…"));
                cancelTrace();
                refresh();
            });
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

QStringList DialPositionTraceWidget::currentPositionSet() const
{
    return WatchAnalysis::positionSetDefinition(mPositionMode).positions;
}

void DialPositionTraceWidget::rebuildPositionComboBox()
{
    if (!mPositionComboBox)
        return;

    QString preferred = mPositionComboBox->currentData().toString().trimmed().toUpper();
    if (preferred.isEmpty())
        preferred = mLivePosition.trimmed().toUpper();

    const QSignalBlocker blocker(mPositionComboBox);
    mPositionComboBox->clear();
    const QStringList positions = currentPositionSet();
    for (const QString& position : positions)
    {
        mPositionComboBox->addItem(
            WatchAnalysis::displayNameForPosition(position, mPositionNomenclature), position);
    }

    int index = preferred.isEmpty() ? -1 : mPositionComboBox->findData(preferred);
    if (index < 0 && !positions.isEmpty())
        index = 0;
    if (index >= 0)
        mPositionComboBox->setCurrentIndex(index);
}

void DialPositionTraceWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (mPositionNomenclature == nomenclature)
        return;
    mPositionNomenclature = nomenclature;
    rebuildPositionComboBox();
    updateTracePensForSelectedPosition();
    if (isVisible())
        refresh();
}

void DialPositionTraceWidget::setPositionMode(int positionMode)
{
    const int normalizedMode =
        WatchAnalysis::normalizePositionMode(positionMode, 6);
    if (mPositionMode == normalizedMode)
        return;

    const QString previousPosition = mPositionComboBox->currentData().toString();
    mPositionMode = normalizedMode;
    rebuildPositionComboBox();
    if (mPositionComboBox->currentData().toString() != previousPosition)
    {
        mNavigation->reset();
        cancelTrace();
    }
    updateTracePensForSelectedPosition();
    if (isVisible())
        refresh();
}

void DialPositionTraceWidget::setActiveWatch(qint64 watchId,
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

    mAllowPositionFallback = changedWatch;
    if (isVisible())
        refresh();
    else if (changedWatch || mWatchId <= 0)
        clearPlots(mWatchId > 0
                       ? QStringLiteral("Open this tab to load the selected position trace.")
                       : QStringLiteral("Select an active watch record in Watch Records."));
}

void DialPositionTraceWidget::setPreferredPosition(const QString& position)
{
    mAllowPositionFallback = false;
    const int index = mPositionComboBox->findData(position.trimmed().toUpper());
    if (index < 0 || index == mPositionComboBox->currentIndex())
        return;

    const QSignalBlocker blocker(mPositionComboBox);
    mPositionComboBox->setCurrentIndex(index);
    clearPlots(QStringLiteral("Loading position trace…"));
    cancelTrace();
    updateTracePensForSelectedPosition();
    if (isVisible())
        refresh();
}

void DialPositionTraceWidget::beginLiveCapture(qint64 watchId,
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
    setActiveWatch(watchId, description);
    setPreferredPosition(normalizedPosition);
    mAllowPositionFallback = false;

    if (isVisible())
        clearPlots(QStringLiteral("Live capture waiting for %1 samples.")
                       .arg(WatchAnalysis::shortPositionName(
                               mLivePosition, mPositionNomenclature)));
}

void DialPositionTraceWidget::appendLiveSample(qint64 watchId,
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

void DialPositionTraceWidget::samplesStaged(qint64 captureId)
{
    if ((!mLiveCaptureActive && !mLiveCapturePendingCommit) || captureId <= 0)
        return;
    mLiveCaptureId = captureId;
    mUncommittedLiveTail.clear();
}

void DialPositionTraceWidget::finishLiveCapture()
{
    if (!mLiveCaptureActive && !mLiveCapturePendingCommit)
        return;

    mLiveCaptureActive = false;
    mLiveCapturePendingCommit = true;
    updateLivePlotsIfDue(true);
}

void DialPositionTraceWidget::clearLiveCapture()
{
    mLiveCaptureActive = false;
    mLiveCapturePendingCommit = false;
    mLiveWatchId = -1;
    mLiveCaptureId = -1;
    mUncommittedLiveTail.clear();
    cancelTrace();
    mLivePosition.clear();
    mLiveFirst = mLiveLast = -1;
    mLivePlotThrottle.invalidate();
}

void DialPositionTraceWidget::refresh()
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
    request.position = mPositionComboBox->currentData().toString();
    request.allowPositionFallback = mAllowPositionFallback && !request.live;
    request.allowedPositions = currentPositionSet();
    setProperty("traceLoading", true);
    mStatusLabel->setText(QStringLiteral("Preparing trace…"));
    mExportButton->setEnabled(false);
    mLoader->request(std::move(request));
}

void DialPositionTraceWidget::clearPlots(const QString& message)
{
    mNavigation->reset();
    updateTracePensForSelectedPosition();
    if (mRatePlot && mRatePlot->graphCount() > 0)
        for (int i = 0; i < mRatePlot->graphCount(); ++i) mRatePlot->graph(i)->data()->clear();
    if (mAmplitudePlot && mAmplitudePlot->graphCount() > 0)
        for (int i = 0; i < mAmplitudePlot->graphCount(); ++i) mAmplitudePlot->graph(i)->data()->clear();

    if (mRatePlot)
    {
        mRatePlot->yAxis->setRange(-10.0, 10.0);
        WatchAnalysis::replotWhenReady(mRatePlot);
    }
    if (mAmplitudePlot)
    {
        mAmplitudePlot->yAxis->setRange(180.0, 320.0);
        WatchAnalysis::replotWhenReady(mAmplitudePlot);
    }
    mStatusLabel->setText(message);
}


void DialPositionTraceWidget::updateTracePensForSelectedPosition()
{
    const QString position = mPositionComboBox
        ? mPositionComboBox->currentData().toString().trimmed().toUpper()
        : QString();
    const QColor color = WatchAnalysis::colorForPosition(position);
    const QPen pen(color, 2.0);

    if (mRatePlot && mRatePlot->graphCount() > 0)
    {
        mRatePlot->graph(0)->setPen(pen);
        WatchAnalysis::configureProvisionalGraph(mRatePlot->graph(1), color);
        WatchAnalysis::configureProvisionalMarkers(mRatePlot->graph(2), color);
        mRatePlot->graph(0)->setName(
            WatchAnalysis::shortPositionName(position, mPositionNomenclature));
    }
    if (mAmplitudePlot && mAmplitudePlot->graphCount() > 0)
    {
        mAmplitudePlot->graph(0)->setPen(pen);
        WatchAnalysis::configureProvisionalGraph(mAmplitudePlot->graph(1), color);
        WatchAnalysis::configureProvisionalMarkers(mAmplitudePlot->graph(2), color);
        mAmplitudePlot->graph(0)->setName(
            WatchAnalysis::shortPositionName(position, mPositionNomenclature));
    }
}

void DialPositionTraceWidget::applyThemeColors()
{
    updateTracePensForSelectedPosition();
    WatchAnalysis::replotWhenReady(mRatePlot);
    WatchAnalysis::replotWhenReady(mAmplitudePlot);
}

void DialPositionTraceWidget::updatePlots(
    const WatchAnalysis::TraceSeries& samples, bool liveCapture, bool pendingCommit)
{
    // The worker has already prepared a screen-sized, aligned frame.
    updateTracePensForSelectedPosition();
    const auto& x = samples.x;
    const auto& rate = samples.rate;
    const auto& amplitude = samples.amplitude;

    WatchAnalysis::setStyledTrace(mRatePlot->graph(0), mRatePlot->graph(1), x, rate, samples.provisional, mRatePlot->graph(2));
    WatchAnalysis::setStyledTrace(mAmplitudePlot->graph(0), mAmplitudePlot->graph(1), x, amplitude, samples.provisional, mAmplitudePlot->graph(2));

    WatchAnalysis::setUsefulYRange(mRatePlot, rate, 10.0);
    WatchAnalysis::setUsefulYRange(mAmplitudePlot, amplitude, 40.0);
    WatchAnalysis::replotWhenReady(mRatePlot);
    WatchAnalysis::replotWhenReady(mAmplitudePlot);

    const QString sourceText = liveCapture
        ? QStringLiteral(" • LIVE")
        : (pendingCommit ? QStringLiteral(" • pending database save")
                         : QString());

    mStatusLabel->setText(
        QStringLiteral("%1 plotted samples for %2 • record %3 • viewing %6–%7%4%5")
            .arg(static_cast<qlonglong>(x.size()))
            .arg(WatchAnalysis::shortPositionName(
                mPositionComboBox->currentData().toString(),
                mPositionNomenclature))
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().extent()))
            .arg(mSmoothingCheckBox->isChecked()
                     ? QStringLiteral(" • smoothed")
                     : QString())
            .arg(sourceText)
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().lower()))
            .arg(WatchAnalysis::formatElapsedSeconds(mNavigation->viewport().upper())));
}

bool DialPositionTraceWidget::liveCaptureMatchesCurrentSelection() const
{
    return (mLiveCaptureActive || mLiveCapturePendingCommit)
        && mWatchId == mLiveWatchId
        && mPositionComboBox
        && mPositionComboBox->currentData().toString() == mLivePosition;
}

void DialPositionTraceWidget::updateLivePlotsIfDue(bool force)
{
    if (!isVisible() || !liveCaptureMatchesCurrentSelection())
        return;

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

void DialPositionTraceWidget::exportImage()
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Position Trace"),
        QStringLiteral("Position_Trace.png"),
        QStringLiteral("PNG Image (*.png)"));
    if (fileName.isEmpty())
        return;

    if (!grab().save(fileName, "PNG"))
        mStatusLabel->setText(QStringLiteral("Unable to export the trace image."));
    else
        mStatusLabel->setText(QStringLiteral("Trace image exported to %1").arg(fileName));
}


DialPositionTraceWidget::~DialPositionTraceWidget()
{
    // Invalidate callbacks before the widget's members are destroyed.
    delete mLoader;
}

void DialPositionTraceWidget::acceptTrace(WatchAnalysis::TraceResult result)
{
    setProperty("traceLoading", false);
    if (!isVisible()) return;
    if (!result.error.isEmpty())
    {
        mStatusLabel->setText(QStringLiteral("Unable to load trace: %1").arg(result.error));
        return;
    }
    if (result.position != mPositionComboBox->currentData().toString())
    {
        const QSignalBlocker blocker(mPositionComboBox);
        const int index = mPositionComboBox->findData(result.position);
        if (index >= 0) mPositionComboBox->setCurrentIndex(index);
    }
    mAllowPositionFallback = false;
    if (!result.hasSources)
    {
        clearPlots(QStringLiteral("No trace samples are available for this selection."));
        return;
    }
    mNavigation->setExtent(result.extentSeconds);
    mExportButton->setEnabled(true);
    updatePlots(result.series.value(result.position),
        liveCaptureMatchesCurrentSelection() && mLiveCaptureActive,
        liveCaptureMatchesCurrentSelection() && mLiveCapturePendingCommit);
}

void DialPositionTraceWidget::cancelTrace()
{
    if (mLoader) mLoader->cancel();
    setProperty("traceLoading", false);
}

void DialPositionTraceWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
}

void DialPositionTraceWidget::hideEvent(QHideEvent* event)
{
    cancelTrace();
    mResizeTimer->stop();
    QWidget::hideEvent(event);
}

void DialPositionTraceWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (mResizeTimer && isVisible()) mResizeTimer->start();
}
