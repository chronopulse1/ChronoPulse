#ifndef TRACENAVIGATIONWIDGET_H
#define TRACENAVIGATIONWIDGET_H
#include "TraceViewport.h"
#include <QVector>
#include <QWidget>
#include <functional>
#include <utility>

class QCustomPlot;
class QPushButton;
class QScrollBar;
class QTimer;
namespace WatchAnalysis
{
// Owns navigation and axis synchronization only. The parent supplies data for
// the viewport; source/record changes explicitly reset this navigation state.
class TraceNavigationWidget final : public QWidget
{
public:
    TraceNavigationWidget(const QVector<QCustomPlot*>& plots,
                          std::function<void()> refreshWindow, QWidget* parent);
    // Cancel an old data request as soon as a gesture changes the viewport;
    // fetching its replacement remains coalesced by the navigation timer.
    void setViewInvalidated(std::function<void()> callback) { mViewInvalidated = std::move(callback); }
    void reset();
    void selectDuration(int seconds);
    void setExtent(double seconds);
    void setXAxisLabel(const QString& label) { mXAxisLabel = label; applyRange(); }
    const TraceViewport& viewport() const { return mViewport; }
private:
    void applyRange();
    void requestRefresh();
    TraceViewport mViewport;
    QVector<QCustomPlot*> mPlots;
    std::function<void()> mRefreshWindow;
    std::function<void()> mViewInvalidated;
    QScrollBar* mScrollBar = nullptr;
    QPushButton* mLatestButton = nullptr;
    QTimer* mRefreshTimer = nullptr;
    QString mXAxisLabel;
};
} // namespace WatchAnalysis
#endif // TRACENAVIGATIONWIDGET_H
