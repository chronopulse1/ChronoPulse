#ifndef REGPINSWIDGET_H
#define REGPINSWIDGET_H

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "WatchDatabase.h"
#include "PositionPresentation.h"

class QLabel;
class QPushButton;
class QTableWidget;
class RegPinsPlotWidget;

class RegPinsWidget : public QWidget
{
public:
    explicit RegPinsWidget(WatchDatabase* database, QWidget* parent = nullptr);

    void setActiveWatch(qint64 watchId, const QString& description);
    void setPositionMode(int positionMode);
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void refresh();
    void applyThemeColors();

private:
    enum class AnalysisResult
    {
        NoData,
        Incomplete,
        NotComputed,
        ProperlyAdjusted,
        WithinTwoSeconds,
        OpenPins,
        ClosePins
    };

    struct RangeSummary
    {
        bool valid = false;
        double minimum = 0.0;
        double maximum = 0.0;
        double average = 0.0;
    };

    void buildUi();
    void exportImage();
    void clearDisplay(const QString& message);
    void populatePositionTable(const QVector<WatchPositionStatistics>& statistics);
    void updatePositionModeUi();
    QStringList currentPositions() const;
    QStringList dialPositions() const;
    QStringList verticalPositions() const;
    void setResult(AnalysisResult result,
                   const QString& heading,
                   const QString& explanation);
    void setMetric(QLabel* label, const QString& text);
    static RangeSummary summarize(const QVector<double>& values);
    static QString formatRate(double value, bool showPlus = true);
    static QString formatRange(const RangeSummary& range);

    WatchDatabase* mDatabase = nullptr;
    qint64 mWatchId = -1;
    QString mWatchDescription;
    int mPositionMode = 6;
    WatchAnalysis::PositionNomenclature mPositionNomenclature = WatchAnalysis::PositionNomenclature::Crown;
    AnalysisResult mAnalysisResult = AnalysisResult::NoData;

    QWidget* mExportContentWidget = nullptr;
    QLabel* mActiveWatchLabel = nullptr;
    RegPinsPlotWidget* mPlot = nullptr;
    QLabel* mPositionHintLabel = nullptr;
    QLabel* mResultLabel = nullptr;
    QLabel* mExplanationLabel = nullptr;
    QLabel* mDialRangeValueLabel = nullptr;
    QLabel* mVerticalRangeValueLabel = nullptr;
    QLabel* mDialAverageValueLabel = nullptr;
    QLabel* mVerticalAverageValueLabel = nullptr;
    QLabel* mGapValueLabel = nullptr;
    QLabel* mDeltaValueLabel = nullptr;
    QTableWidget* mPositionTable = nullptr;
    QLabel* mStatusLabel = nullptr;
    QPushButton* mExportButton = nullptr;
};

#endif // REGPINSWIDGET_H
