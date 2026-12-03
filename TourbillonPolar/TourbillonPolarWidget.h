#ifndef TOURBILLONPOLARWIDGET_H
#define TOURBILLONPOLARWIDGET_H

#include <QString>
#include <QWidget>
#include <vector>

#include "PositionPresentation.h"
#include "TourbillonPolarModel.h"

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
class TourbillonPolarPlotWidget;

/*
 * TourbillonPolarWidget
 * ---------------------
 * Owns the Tourbillon-specific configuration and presentation layer. The
 * numerical model remains Qt-independent; MainWindow supplies completed
 * ChronoAnalytics measurements and the gap-aware beat ordinal.
 *
 * Plot mode is deliberately a presentation preference. Users may switch
 * between Averaged and Current + History while a Polar run is active without
 * changing P000, acquisition, or accumulated results.
 */
class TourbillonPolarWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit TourbillonPolarWidget(QWidget* parent = nullptr);

    struct RunConfiguration
    {
        TourbillonPolar::Config model;
        QString startPosition = QStringLiteral("CU");
    };

    struct HistoricalRunView
    {
        qint64 runId = -1;
        RunConfiguration configuration;
        int referenceBph = 0;
        qint64 referenceBeatIndex = -1;
        bool completedNormally = false;
        QString description;
        std::vector<TourbillonPolar::HistoryPoint> history;
    };

    /* Validate all inputs required to start a Tourbillon Polar run. */
    bool validateConfiguration(QString* errorMessage = nullptr) const;

    /* Read/write the acquisition configuration shown in the tab. */
    RunConfiguration runConfiguration() const;
    void setConfiguration(const RunConfiguration& configuration);

    /* Movement Type controls eligibility, not the currently active run type. */
    void setMovementIsTourbillon(bool enabled);
    bool movementIsTourbillon() const { return movementIsTourbillon_; }

    /* Keep the Polar start-position labels consistent with global nomenclature. */
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void setStartPosition(const QString& canonicalPosition);
    QString startPosition() const;

    /* Presentation-only plot mode; safe to change during acquisition. */
    TourbillonPolar::PlotMode plotMode() const;
    void setPlotMode(TourbillonPolar::PlotMode mode);

    /* Host lifecycle hooks called by MainWindow. */
    void setHostRunState(bool anyRunActive, bool polarRunActive);

    /* Clear acquired/result data while preserving configuration/preferences. */
    void clearDisplayData();

    /* Stored-run history is managed by MainWindow/WatchDatabase, not the widget. */
    void setRunHistoryAvailable(bool available);
    bool showHistoricalRun(const HistoricalRunView& run, QString* errorMessage = nullptr);
    void returnToLiveSetup();
    bool isShowingHistoricalRun() const { return historicalView_; }
    qint64 historicalRunId() const { return historicalRunId_; }

    /* Repaint/repolish the Polar tab after an application theme change. */
    void applyThemeColors();

    bool beginRun();
    bool beginPhaseAtBeatIndex(qint64 beatIndex, int bph);
    TourbillonPolar::IngestStatus ingestMeasurement(
        qint64 completedBeatIndex,
        int currentBph,
        double rateSecondsPerDay,
        double beatErrorMilliseconds,
        double amplitudeDegrees);
    void finishRun(bool completedNormally);

    bool phaseReferenceEstablished() const;

    // Immutable accessors used by database persistence after a run stops.
    // The widget retains the result until the next run, so callers can save a
    // complete snapshot without coupling WatchDatabase to the UI model.
    const TourbillonPolar::Model& resultModel() const { return model_; }
    RunConfiguration activeRunConfiguration() const { return activeConfig_; }

signals:
    /* Acquisition configuration changed and should be persisted by the host. */
    void configurationChanged();

    /*
     * User selected a new physical Polar start position. MainWindow mirrors
     * this onto the common CU/CR/CD/CL right rail. setStartPosition() does not
     * emit this signal because that method is the opposite rail-to-combo path.
     */
    void startPositionChanged(const QString& canonicalPosition);

    /* Plot mode changed; presentation preference may be persisted separately. */
    void displayPreferenceChanged();

    /* Open management for the active watch's stored Polar runs. */
    void runHistoryRequested();

private:
    void buildUi();
    void populateControls();
    void updateUi();
    void updateSummaryTable();
    void updateRotationCountRange();
    void exportImage();
    QString positionDisplayName(const QString& canonicalPosition) const;
    QString formatAverage(const TourbillonPolar::AverageValue& value,
                          int decimals,
                          const QString& suffix = QString()) const;

    bool movementIsTourbillon_ = false;
    bool anyRunActive_ = false;
    bool polarRunActive_ = false;
    bool stoppedBeforeCompletion_ = false;
    bool runHistoryAvailable_ = false;
    bool historicalView_ = false;
    qint64 historicalRunId_ = -1;
    QString historicalDescription_;
    RunConfiguration preHistoricalConfig_{};
    bool havePreHistoricalConfig_ = false;
    WatchAnalysis::PositionNomenclature nomenclature_ =
        WatchAnalysis::PositionNomenclature::Crown;
    RunConfiguration activeConfig_{};
    TourbillonPolar::Model model_;

    QLabel* titleLabel_ = nullptr;
    QLabel* eligibilityLabel_ = nullptr;
    QLabel* runStatusLabel_ = nullptr;
    QLabel* progressLabel_ = nullptr;
    QComboBox* directionCombo_ = nullptr;
    QComboBox* rotationTimeCombo_ = nullptr;
    QComboBox* startPositionCombo_ = nullptr;
    QSpinBox* rotationsSpin_ = nullptr;
    QComboBox* metricCombo_ = nullptr;
    QComboBox* plotModeCombo_ = nullptr;
    TourbillonPolarPlotWidget* plot_ = nullptr;
    QPushButton* runHistoryButton_ = nullptr;
    QPushButton* liveSetupButton_ = nullptr;
    QTableWidget* summaryTable_ = nullptr;
    QPushButton* exportButton_ = nullptr;
};

#endif // TOURBILLONPOLARWIDGET_H
