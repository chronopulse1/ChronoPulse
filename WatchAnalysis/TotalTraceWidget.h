#ifndef TOTALTRACEWIDGET_H
#define TOTALTRACEWIDGET_H

#include <QHash>
#include <QWidget>
#include <QElapsedTimer>

#include "WatchDatabase.h"
#include "PositionPresentation.h"
#include "TraceLoader.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QCustomPlot;
class QTimer;
namespace WatchAnalysis { class TraceNavigationWidget; }

class TotalTraceWidget : public QWidget
{
public:
    explicit TotalTraceWidget(WatchDatabase* database, QWidget* parent = nullptr);
    ~TotalTraceWidget() override;

    void setActiveWatch(qint64 watchId, const QString& description);
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void beginLiveCapture(qint64 watchId,
                          const QString& description,
                          const QString& position);
    void appendLiveSample(qint64 watchId,
                          const QString& position,
                          const WatchMeasurementSample& sample);
    // Called only after the capture owner successfully stages its batch.
    void samplesStaged(qint64 captureId);
    void finishLiveCapture();
    void clearLiveCapture();
    void refresh();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void acceptTrace(WatchAnalysis::TraceResult result);
    void cancelTrace();
    using PositionSeries = WatchAnalysis::TraceSeries;

    void buildUi();
    void clearPlots(const QString& message);
    void updatePlots(const QHash<QString, PositionSeries>& series);
    void updateLivePlotsIfDue(bool force = false);
    void setGraphData(QCustomPlot* plot,
                      const QHash<QString, PositionSeries>& seriesByPosition,
                      int valueSelector);
    void updateLegendVisibility(const QStringList& positionsWithData);
    void updatePositionLabels();
    void exportImage();

    WatchDatabase* mDatabase = nullptr;
    qint64 mWatchId = -1;
    QString mWatchDescription;
    WatchAnalysis::PositionNomenclature mPositionNomenclature = WatchAnalysis::PositionNomenclature::Crown;

    bool mLiveCaptureActive = false;
    bool mLiveCapturePendingCommit = false;
    qint64 mLiveWatchId = -1;
    QString mLivePosition;
    qint64 mLiveCaptureId = -1;
    QVector<WatchMeasurementSample> mUncommittedLiveTail;
    // Only the current unstaged batch remains on the GUI thread. Full history
    // and disposable summary levels belong to the shared background loader.
    qint64 mLiveFirst = -1, mLiveLast = -1;
    WatchAnalysis::TraceLoader* mLoader = nullptr;
    QTimer* mResizeTimer = nullptr;
    WatchAnalysis::TraceNavigationWidget* mNavigation = nullptr;
    QElapsedTimer mLivePlotThrottle;

    QLabel* mActiveWatchLabel = nullptr;
    QLabel* mStatusLabel = nullptr;
    QComboBox* mTimeRangeComboBox = nullptr;
    QCheckBox* mSmoothingCheckBox = nullptr;
    QPushButton* mExportButton = nullptr;
    QHash<QString, QLabel*> mLegendLabels;
    QCustomPlot* mRatePlot = nullptr;
    QCustomPlot* mAmplitudePlot = nullptr;
    QCustomPlot* mBeatErrorPlot = nullptr;
};

#endif // TOTALTRACEWIDGET_H
