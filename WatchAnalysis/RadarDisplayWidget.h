#ifndef RADARDISPLAYWIDGET_H
#define RADARDISPLAYWIDGET_H

#include <QColor>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "WatchDatabase.h"
#include "PositionPresentation.h"
#include "WatchToleranceProfile.h"

class QLabel;
class QPushButton;
class QTableWidget;
class RadarRatePlotWidget;

class RadarDisplayWidget : public QWidget
{
public:
    explicit RadarDisplayWidget(WatchDatabase* database, QWidget* parent = nullptr);

    void setActiveWatch(qint64 watchId, const QString& description);
    void setPositionMode(int positionMode);
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void refresh();

private:
    struct SummaryValues
    {
        double average = 0.0;
        double standardDeviation = 0.0;
        double delta = 0.0;
        int count = 0;
        bool valid = false;
    };

    void buildUi();
    void exportImage();
    QStringList currentPositions() const;
    void applyToleranceProfile(const WatchToleranceProfile& profile);
    void populateTable(const QVector<WatchPositionStatistics>& statistics,
                       const WatchToleranceProfile& profile);
    void clearTable();
    static SummaryValues summarize(const QVector<double>& values);
    static QString formatRate(double value, bool showPlus = true);
    static QString formatAmplitude(double value, bool showPlus = false);
    static QString formatBeatError(double value, bool showPlus = false);
    static QString formatRange(double minimum,
                               double maximum,
                               const QString& suffix,
                               bool showPlus = false);
    void setTableItem(int row,
                      int column,
                      const QString& text,
                      const QColor& foreground = QColor(),
                      const QColor& background = QColor(),
                      const QString& toolTip = QString());

    WatchDatabase* mDatabase = nullptr;
    qint64 mWatchId = -1;
    QString mWatchDescription;
    int mPositionMode = 6;
    WatchAnalysis::PositionNomenclature mPositionNomenclature = WatchAnalysis::PositionNomenclature::Crown;
    WatchToleranceProfile mToleranceProfile;

    QLabel* mActiveWatchLabel = nullptr;
    QLabel* mStatusLabel = nullptr;
    QLabel* mNoteLabel = nullptr;
    QLabel* mWatchTypeValueLabel = nullptr;
    QLabel* mRateToleranceValueLabel = nullptr;
    QLabel* mHorizontalAmplitudeValueLabel = nullptr;
    QLabel* mVerticalAmplitudeValueLabel = nullptr;
    QLabel* mBeatErrorValueLabel = nullptr;
    QWidget* mExportContentWidget = nullptr;
    QPushButton* mExportButton = nullptr;
    QTableWidget* mTable = nullptr;
    RadarRatePlotWidget* mRadarPlot = nullptr;
};

#endif // RADARDISPLAYWIDGET_H
