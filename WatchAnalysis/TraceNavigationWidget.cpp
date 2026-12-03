#include "TraceNavigationWidget.h"
#include "WatchAnalysisCommon.h"
#include "qcustomplot.h"
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <cmath>
#include <utility>

namespace WatchAnalysis
{
namespace
{
// Normalize scrollbar coordinates to avoid millisecond/int overflow on long runs.
constexpr int kScrollResolution = 1000000;
}
TraceNavigationWidget::TraceNavigationWidget(const QVector<QCustomPlot*>& plots,
    std::function<void()> refreshWindow, QWidget* parent)
    : QWidget(parent), mPlots(plots), mRefreshWindow(std::move(refreshWindow))
{
    setObjectName(QStringLiteral("TraceNavigation"));
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    mScrollBar = new QScrollBar(Qt::Horizontal, this);
    mScrollBar->setObjectName(QStringLiteral("TraceHistoryScrollBar"));
    mScrollBar->setToolTip(QStringLiteral("Scroll through the entire recording. You can also drag a plot horizontally."));
    mLatestButton = new QPushButton(QStringLiteral("Latest"), this);
    mLatestButton->setObjectName(QStringLiteral("TraceLatestButton"));
    mLatestButton->setToolTip(QStringLiteral("Return to the newest measurements and follow incoming data."));
    layout->addWidget(mScrollBar, 1);
    layout->addWidget(mLatestButton);
    mRefreshTimer = new QTimer(this);
    mRefreshTimer->setSingleShot(true);
    mRefreshTimer->setInterval(75);
    connect(mRefreshTimer, &QTimer::timeout, this, [this] { mRefreshWindow(); });
    connect(mLatestButton, &QPushButton::clicked, this, [this]
    {
        mViewport.latest();
        applyRange();
        requestRefresh();
    });
    connect(mScrollBar, &QScrollBar::valueChanged, this, [this](int value)
    {
        const double lower = (mViewport.extent() - mViewport.width())
            * value / kScrollResolution;
        mViewport.navigate(lower, lower + mViewport.width());
        applyRange();
        requestRefresh();
    });
    for (QCustomPlot* plot : mPlots)
    {
        connect(plot->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged),
                this, [this](const QCPRange& range)
        {
            mViewport.navigate(range.lower, range.upper);
            applyRange();
            requestRefresh();
        });
    }
    applyRange();
}
void TraceNavigationWidget::reset()
{
    mRefreshTimer->stop();
    mViewport.reset();
    applyRange();
}
void TraceNavigationWidget::selectDuration(int seconds)
{
    mRefreshTimer->stop();
    mViewport.selectDuration(seconds);
    applyRange();
    mRefreshWindow();
}
void TraceNavigationWidget::setExtent(double seconds)
{
    mViewport.setExtent(seconds);
    applyRange();
}
void TraceNavigationWidget::applyRange()
{
    // Block EVERY axis, including the interaction source, so programmatic
    // synchronization cannot masquerade as a fresh user gesture.
    for (QCustomPlot* plot : mPlots)
    {
        const QSignalBlocker blocker(plot->xAxis);
        plot->xAxis->setRange(mViewport.lower(), mViewport.upper());
        plot->xAxis->setLabel(!mXAxisLabel.isEmpty() ? mXAxisLabel : mViewport.upper() >= 3600.0
            ? QStringLiteral("Elapsed Time (h:mm:ss)")
            : QStringLiteral("Elapsed Time (m:ss)"));
        replotWhenReady(plot);
    }
    const QSignalBlocker blocker(mScrollBar);
    const double travel = mViewport.extent() - mViewport.width();
    mScrollBar->setRange(0, travel > 1e-6 ? kScrollResolution : 0);
    mScrollBar->setEnabled(travel > 1e-6);
    mScrollBar->setPageStep(travel > 1e-6
        ? static_cast<int>(std::clamp(mViewport.width() / travel * kScrollResolution,
              1.0, static_cast<double>(kScrollResolution))) : kScrollResolution);
    mScrollBar->setSingleStep(std::max(1, mScrollBar->pageStep() / 10));
    mScrollBar->setValue(travel > 1e-6
        ? static_cast<int>(std::llround(mViewport.lower() / travel * kScrollResolution)) : 0);
    mLatestButton->setEnabled(!mViewport.followsLatest());
}
void TraceNavigationWidget::requestRefresh()
{
    if (mViewInvalidated) mViewInvalidated();
    // Coalesce gestures at a bounded cadence. Queries never run inside the
    // plot's drag/zoom signal stack; continuous gestures still refresh.
    if (!mRefreshTimer->isActive())
        mRefreshTimer->start();
}
} // namespace WatchAnalysis
