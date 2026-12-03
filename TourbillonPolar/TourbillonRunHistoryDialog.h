#ifndef TOURBILLONRUNHISTORYDIALOG_H
#define TOURBILLONRUNHISTORYDIALOG_H

#include <QDialog>
#include <QVector>

#include "WatchAnalysis/PositionPresentation.h"
#include "WatchRecords/WatchDatabase.h"

class QLabel;
class QPushButton;
class QTableWidget;

/*
 * TourbillonRunHistoryDialog
 * --------------------------
 * Presents the stored Polar runs for one watch without owning or mutating the
 * database.  In Manage mode it emits explicit view/delete requests; MainWindow
 * remains responsible for database changes and for loading a selected run into
 * the live Polar display.  In SelectForReport mode the same table is reused as
 * a non-destructive multi-selection dialog for PDF export.
 */
class TourbillonRunHistoryDialog final : public QDialog
{
    Q_OBJECT

public:
    enum class Mode
    {
        Manage,
        SelectForReport
    };

    explicit TourbillonRunHistoryDialog(
        const QVector<WatchTourbillonRunSummary>& runs,
        WatchAnalysis::PositionNomenclature nomenclature,
        Mode mode = Mode::Manage,
        QWidget* parent = nullptr);

    void setRuns(const QVector<WatchTourbillonRunSummary>& runs);
    QVector<qint64> selectedRunIds() const;
    qint64 selectedSingleRunId() const;

signals:
    void viewRequested(qint64 runId);
    void deleteRequested(const QVector<qint64>& runIds);

private:
    void buildUi();
    void populateTable();
    void updateActionStates();
    QString positionDisplayName(const QString& canonicalPosition) const;

    QVector<WatchTourbillonRunSummary> runs_;
    WatchAnalysis::PositionNomenclature nomenclature_;
    Mode mode_ = Mode::Manage;

    QLabel* explanatoryLabel_ = nullptr;
    QTableWidget* table_ = nullptr;
    QPushButton* selectAllButton_ = nullptr;
    QPushButton* clearSelectionButton_ = nullptr;
    QPushButton* viewButton_ = nullptr;
    QPushButton* deleteButton_ = nullptr;
    QPushButton* acceptSelectionButton_ = nullptr;
};

#endif // TOURBILLONRUNHISTORYDIALOG_H
