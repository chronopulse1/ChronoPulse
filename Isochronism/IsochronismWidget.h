#ifndef ISOCHRONISMWIDGET_H
#define ISOCHRONISMWIDGET_H

#include <QWidget>

#include "IsochronismCurveAggregator.h"
#include "IsochronismModel.h"
#include "WatchAnalysis/PositionPresentation.h"
#include "WatchRecords/WatchDatabase.h"

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class IsochronismPlotWidget;
class IsochronismTestHistoryDialog;

class IsochronismWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit IsochronismWidget(WatchDatabase* database,
                               QWidget* parent = nullptr);

    void setActiveWatch(qint64 watchId, const QString& description);
    void setPositionNomenclature(
        WatchAnalysis::PositionNomenclature nomenclature);
    void setHostRunState(bool anyRunActive, bool isoRunActive);
    void applyThemeColors();
    void refresh();
    void beginLiveCapture(const QString& canonicalPosition);
    void appendLiveSample(const WatchMeasurementSample& sample);

    // Validates one continuous, fully-wound position run before MainWindow
    // latches it. The elapsed target is the acquisition duration after the
    // fixed ISO settling interval; there is no second operator phase.
    bool preparePositionRun(const QString& canonicalPosition,
                            QString* errorMessage = nullptr);
    qint64 activeTestId() const;
    qint64 targetElapsedMilliseconds() const;
    qint64 settlingMilliseconds() const;

signals:
    void activeTestChanged();

private:
    void buildUi();
    void populateTargetTimes();
    void createNewTest();
    void manageTests();
    bool displayStoredTest(qint64 testId, QWidget* messageParent);
    void deleteStoredTests(const QVector<qint64>& testIds,
                           IsochronismTestHistoryDialog& dialog);
    void exportImage();
    void updateUi();
    void populateResults();
    void populatePlot();
    void populateAnalysis(const Isochronism::Analysis& analysis);
    void clearResults();
    qint64 selectedTargetSeconds();
    QString targetText(qint64 seconds) const;
    QString positionLabel(const QString& canonicalPosition) const;
    static QString signedValue(double value, int decimals,
                               const QString& suffix);
    static QString unsignedValue(double value, int decimals,
                                 const QString& suffix);

    WatchDatabase* database_ = nullptr;
    qint64 watchId_ = -1;
    QString watchDescription_;
    qint64 activeTestId_ = -1;
    WatchIsoTest test_;
    QString statusError_;
    bool anyRunActive_ = false;
    bool isoRunActive_ = false;
    QString livePosition_;
    QVector<WatchIsoCurveSample> liveCurveSamples_;
    Isochronism::CurveSampleAggregator liveCurveAggregator_;
    WatchAnalysis::PositionNomenclature nomenclature_ =
        WatchAnalysis::PositionNomenclature::Crown;

    QLabel* statusLabel_ = nullptr;
    QComboBox* elapsedTargetCombo_ = nullptr;
    QPushButton* newTestButton_ = nullptr;
    QPushButton* manageTestsButton_ = nullptr;
    QLabel* settlingValue_ = nullptr;
    QLabel* completedPositionsValue_ = nullptr;
    IsochronismPlotWidget* plot_ = nullptr;
    QLabel* rangeLabel_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* ieValue_ = nullptr;
    QLabel* imValue_ = nullptr;
    QLabel* imStarValue_ = nullptr;
    QLabel* pmaxValue_ = nullptr;
    QLabel* dxRateValue_ = nullptr;
    QLabel* dxBeatErrorValue_ = nullptr;
    QLabel* dxAmplitudeValue_ = nullptr;
    QWidget* exportContent_ = nullptr;
    QPushButton* exportButton_ = nullptr;
};

#endif // ISOCHRONISMWIDGET_H
