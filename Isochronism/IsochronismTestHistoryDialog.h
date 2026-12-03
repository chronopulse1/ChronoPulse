#ifndef ISOCHRONISMTESTHISTORYDIALOG_H
#define ISOCHRONISMTESTHISTORYDIALOG_H

#include <QDialog>
#include <QVector>

#include "WatchRecords/WatchDatabase.h"

class QLabel;
class QPushButton;
class QTableWidget;

/*
 * IsochronismTestHistoryDialog
 * ----------------------------
 * Presents the saved ISO tests for one watch. The dialog deliberately owns no
 * database state: it emits load/delete requests and IsochronismWidget performs
 * the requested operation, refreshes its display, and repopulates this table.
 * Keeping database mutation outside the dialog also makes every destructive
 * action pass through one explicit confirmation point.
 */
class IsochronismTestHistoryDialog final : public QDialog
{
    Q_OBJECT

public:
    enum class Mode
    {
        Manage,
        SelectForReport
    };

    explicit IsochronismTestHistoryDialog(
        const QVector<WatchIsoTestSummary>& tests,
        qint64 displayedTestId,
        Mode mode = Mode::Manage,
        QWidget* parent = nullptr);

    void setTests(const QVector<WatchIsoTestSummary>& tests,
                  qint64 displayedTestId);
    QVector<qint64> selectedTestIds() const;
    qint64 selectedSingleTestId() const;

signals:
    void loadRequested(qint64 testId);
    void deleteRequested(const QVector<qint64>& testIds);

private:
    void buildUi();
    void populateTable();
    void updateActionStates();

    QVector<WatchIsoTestSummary> tests_;
    qint64 displayedTestId_ = -1;
    Mode mode_ = Mode::Manage;

    QLabel* explanatoryLabel_ = nullptr;
    QTableWidget* table_ = nullptr;
    QPushButton* selectAllButton_ = nullptr;
    QPushButton* clearSelectionButton_ = nullptr;
    QPushButton* loadButton_ = nullptr;
    QPushButton* deleteButton_ = nullptr;
    QPushButton* acceptSelectionButton_ = nullptr;
};

#endif // ISOCHRONISMTESTHISTORYDIALOG_H
