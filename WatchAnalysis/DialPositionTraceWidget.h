#ifndef DIALPOSITIONTRACEWIDGET_H
#define DIALPOSITIONTRACEWIDGET_H

#include <QWidget>
#include <QElapsedTimer>
#include <QStringList>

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

class DialPositionTraceWidget : public QWidget
{
public:
    explicit DialPositionTraceWidget(WatchDatabase* database, QWidget* parent = nullptr);
    ~DialPositionTraceWidget() override;

    void setActiveWatch(qint64 watchId, const QString& description);
    void setPositionMode(int positionMode);
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void setPreferredPosition(const QString& position);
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
    void applyThemeColors();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void acceptTrace(WatchAnalysis::TraceResult result);
    void cancelTrace();
    void buildUi();
    void rebuildPositionComboBox();
    QStringList currentPositionSet() const;
    void clearPlots(const QString& message);
    void updateTracePensForSelectedPosition();
    void updatePlots(const WatchAnalysis::TraceSeries& samples,
                     bool liveCapture, bool pendingCommit);
    bool liveCaptureMatchesCurrentSelection() const;
    void updateLivePlotsIfDue(bool force = false);
    void exportImage();

    WatchDatabase* mDatabase = nullptr;
    qint64 mWatchId = -1;
    QString mWatchDescription;
    int mPositionMode = 10;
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
    bool mAllowPositionFallback = false;
    WatchAnalysis::TraceNavigationWidget* mNavigation = nullptr;
    QElapsedTimer mLivePlotThrottle;

    QLabel* mActiveWatchLabel = nullptr;
    QLabel* mStatusLabel = nullptr;
    QComboBox* mPositionComboBox = nullptr;
    QComboBox* mTimeRangeComboBox = nullptr;
    QCheckBox* mSmoothingCheckBox = nullptr;
    QPushButton* mExportButton = nullptr;
    QCustomPlot* mRatePlot = nullptr;
    QCustomPlot* mAmplitudePlot = nullptr;
};

#endif // DIALPOSITIONTRACEWIDGET_H
