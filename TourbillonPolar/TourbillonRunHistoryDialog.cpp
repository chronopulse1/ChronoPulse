#include "TourbillonRunHistoryDialog.h"

#include "TourbillonPolarConfigPolicy.h"

#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int kRunIdRole = Qt::UserRole;

QString directionText(int storedDirection)
{
    return TourbillonPolar::rotationDirectionFromStorageValue(storedDirection)
               == TourbillonPolar::RotationDirection::CounterClockwise
        ? QStringLiteral("CCW")
        : QStringLiteral("CW");
}

QString statusText(const WatchTourbillonRunSummary& run)
{
    return run.completedNormally
        ? QStringLiteral("Complete")
        : QStringLiteral("Partial");
}
} // namespace

TourbillonRunHistoryDialog::TourbillonRunHistoryDialog(
    const QVector<WatchTourbillonRunSummary>& runs,
    WatchAnalysis::PositionNomenclature nomenclature,
    Mode mode,
    QWidget* parent)
    : QDialog(parent),
      runs_(runs),
      nomenclature_(nomenclature),
      mode_(mode)
{
    buildUi();
    populateTable();
    updateActionStates();
}

void TourbillonRunHistoryDialog::buildUi()
{
    setWindowTitle(mode_ == Mode::Manage
        ? QStringLiteral("Tourbillon Polar Run History")
        : QStringLiteral("Select Tourbillon Runs for PDF Report"));
    resize(980, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    explanatoryLabel_ = new QLabel(this);
    explanatoryLabel_->setWordWrap(true);
    explanatoryLabel_->setText(mode_ == Mode::Manage
        ? QStringLiteral(
              "Select one stored run to view it on the Polar Display, or select "
              "one or more runs to delete. Deleting a run removes only that "
              "Tourbillon run and its samples; the watch record, standard-position "
              "measurements, and other Tourbillon runs are not changed.")
        : QStringLiteral(
              "Select the stored Tourbillon Polar runs to include in this PDF report. "
              "This selection does not change or delete any database data."));
    root->addWidget(explanatoryLabel_);

    table_ = new QTableWidget(this);
    table_->setObjectName(QStringLiteral("WatchAnalysisTable"));
    table_->setColumnCount(8);
    table_->setHorizontalHeaderLabels({
        QStringLiteral("Date / Time"),
        QStringLiteral("Position"),
        QStringLiteral("Direction"),
        QStringLiteral("Rotation"),
        QStringLiteral("Rotations"),
        QStringLiteral("BPH"),
        QStringLiteral("Status"),
        QStringLiteral("Samples")
    });
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->setShowGrid(true);
    table_->setWordWrap(false);
    table_->horizontalHeader()->setHighlightSections(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    root->addWidget(table_, 1);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);

    selectAllButton_ = new QPushButton(QStringLiteral("Select All"), this);
    clearSelectionButton_ = new QPushButton(QStringLiteral("Clear Selection"), this);
    actions->addWidget(selectAllButton_);
    actions->addWidget(clearSelectionButton_);

    if (mode_ == Mode::Manage)
    {
        viewButton_ = new QPushButton(QStringLiteral("View Selected"), this);
        deleteButton_ = new QPushButton(QStringLiteral("Delete Selected"), this);
        deleteButton_->setObjectName(QStringLiteral("WatchAnalysisDestructiveButton"));
        actions->addSpacing(12);
        actions->addWidget(viewButton_);
        actions->addWidget(deleteButton_);
    }
    else
    {
        acceptSelectionButton_ = new QPushButton(QStringLiteral("Use Selected Runs"), this);
        acceptSelectionButton_->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
        actions->addSpacing(12);
        actions->addWidget(acceptSelectionButton_);
    }

    actions->addStretch(1);
    auto* closeBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
    if (mode_ == Mode::SelectForReport)
        closeBox->button(QDialogButtonBox::Close)->setText(QStringLiteral("Cancel"));
    actions->addWidget(closeBox);
    root->addLayout(actions);

    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, [this]() { updateActionStates(); });
    connect(selectAllButton_, &QPushButton::clicked,
            table_, &QTableWidget::selectAll);
    connect(clearSelectionButton_, &QPushButton::clicked,
            table_, &QTableWidget::clearSelection);
    connect(closeBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    if (mode_ == Mode::Manage)
    {
        connect(viewButton_, &QPushButton::clicked, this, [this]() {
            const qint64 runId = selectedSingleRunId();
            if (runId > 0)
                emit viewRequested(runId);
        });
        connect(deleteButton_, &QPushButton::clicked, this, [this]() {
            const QVector<qint64> ids = selectedRunIds();
            if (!ids.isEmpty())
                emit deleteRequested(ids);
        });
        connect(table_, &QTableWidget::itemDoubleClicked, this,
                [this](QTableWidgetItem*) {
                    const qint64 runId = selectedSingleRunId();
                    if (runId > 0)
                        emit viewRequested(runId);
                });
    }
    else
    {
        connect(acceptSelectionButton_, &QPushButton::clicked,
                this, &QDialog::accept);
    }
}

void TourbillonRunHistoryDialog::setRuns(
    const QVector<WatchTourbillonRunSummary>& runs)
{
    runs_ = runs;
    populateTable();
    updateActionStates();
}

void TourbillonRunHistoryDialog::populateTable()
{
    table_->setRowCount(runs_.size());
    for (int row = 0; row < runs_.size(); ++row)
    {
        const WatchTourbillonRunSummary& run = runs_.at(row);
        auto* startedItem = new QTableWidgetItem(
            run.startedUtc.isValid()
                ? run.startedUtc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd  h:mm:ss AP"))
                : QStringLiteral("—"));
        startedItem->setData(kRunIdRole, run.id);
        table_->setItem(row, 0, startedItem);
        table_->setItem(row, 1, new QTableWidgetItem(positionDisplayName(run.startPosition)));
        table_->setItem(row, 2, new QTableWidgetItem(directionText(run.rotationDirection)));
        table_->setItem(row, 3, new QTableWidgetItem(
            QStringLiteral("%1 s").arg(run.rotationSeconds)));
        table_->setItem(row, 4, new QTableWidgetItem(QString::number(run.rotations)));
        table_->setItem(row, 5, new QTableWidgetItem(
            run.referenceBph > 0 ? QString::number(run.referenceBph) : QStringLiteral("—")));
        table_->setItem(row, 6, new QTableWidgetItem(statusText(run)));
        table_->setItem(row, 7, new QTableWidgetItem(QString::number(run.sampleCount)));

        for (int column = 0; column < table_->columnCount(); ++column)
        {
            if (QTableWidgetItem* cell = table_->item(row, column))
                cell->setTextAlignment(column == 0 ? Qt::AlignLeft | Qt::AlignVCenter
                                                    : Qt::AlignCenter);
        }
    }

    // Report selection defaults to the newest run, matching the report's
    // "Latest Run" default while still making it easy to add older runs.
    if (mode_ == Mode::SelectForReport && table_->rowCount() > 0)
        table_->selectRow(table_->rowCount() - 1);
}

QVector<qint64> TourbillonRunHistoryDialog::selectedRunIds() const
{
    QVector<int> rows;
    const QModelIndexList selected = table_->selectionModel()->selectedRows();
    rows.reserve(selected.size());
    for (const QModelIndex& index : selected)
        rows.push_back(index.row());
    std::sort(rows.begin(), rows.end());

    QVector<qint64> ids;
    ids.reserve(rows.size());
    for (const int row : rows)
    {
        const QTableWidgetItem* first = table_->item(row, 0);
        if (!first)
            continue;
        const qint64 id = first->data(kRunIdRole).toLongLong();
        if (id > 0)
            ids.push_back(id);
    }
    return ids;
}

qint64 TourbillonRunHistoryDialog::selectedSingleRunId() const
{
    const QVector<qint64> ids = selectedRunIds();
    return ids.size() == 1 ? ids.front() : -1;
}

void TourbillonRunHistoryDialog::updateActionStates()
{
    const int selectedCount = selectedRunIds().size();
    const bool haveRows = table_->rowCount() > 0;
    selectAllButton_->setEnabled(haveRows);
    clearSelectionButton_->setEnabled(selectedCount > 0);
    if (viewButton_)
        viewButton_->setEnabled(selectedCount == 1);
    if (deleteButton_)
        deleteButton_->setEnabled(selectedCount > 0);
    if (acceptSelectionButton_)
        acceptSelectionButton_->setEnabled(selectedCount > 0);
}

QString TourbillonRunHistoryDialog::positionDisplayName(
    const QString& canonicalPosition) const
{
    return WatchAnalysis::shortPositionName(canonicalPosition, nomenclature_);
}
