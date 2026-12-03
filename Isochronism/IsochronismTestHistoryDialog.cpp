#include "IsochronismTestHistoryDialog.h"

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

namespace
{
constexpr int kTestIdRole = Qt::UserRole;

QString targetText(qint64 seconds)
{
    if (seconds > 0 && seconds <= 48 * 60 * 60
        && seconds % (60 * 60) == 0)
    {
        const qint64 hours = seconds / (60 * 60);
        return QStringLiteral("%1 hour%2")
            .arg(hours)
            .arg(hours == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds > 0 && seconds % (24 * 60 * 60) == 0)
    {
        const qint64 days = seconds / (24 * 60 * 60);
        return QStringLiteral("%1 day%2")
            .arg(days)
            .arg(days == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds > 0 && seconds % (60 * 60) == 0)
    {
        const qint64 hours = seconds / (60 * 60);
        return QStringLiteral("%1 hour%2")
            .arg(hours)
            .arg(hours == 1 ? QString() : QStringLiteral("s"));
    }
    return seconds > 0
        ? QStringLiteral("%1 hours").arg(seconds / 3600.0, 0, 'f', 2)
        : QStringLiteral("—");
}

QString stateText(Isochronism::TestState state)
{
    switch (state)
    {
    case Isochronism::TestState::Active:
        return QStringLiteral("Active");
    case Isochronism::TestState::LegacyWaitingForElapsedTime:
        return QStringLiteral("Legacy — waiting");
    case Isochronism::TestState::LegacyPhase2:
        return QStringLiteral("Legacy — second session");
    case Isochronism::TestState::Complete:
        return QStringLiteral("Complete");
    case Isochronism::TestState::Abandoned:
        return QStringLiteral("Abandoned");
    }
    return QStringLiteral("Unknown");
}
} // namespace

IsochronismTestHistoryDialog::IsochronismTestHistoryDialog(
    const QVector<WatchIsoTestSummary>& tests,
    qint64 displayedTestId,
    Mode mode,
    QWidget* parent)
    : QDialog(parent),
      tests_(tests),
      displayedTestId_(displayedTestId),
      mode_(mode)
{
    buildUi();
    populateTable();
    updateActionStates();
}

void IsochronismTestHistoryDialog::buildUi()
{
    setWindowTitle(mode_ == Mode::Manage
        ? QStringLiteral("ISO Test History")
        : QStringLiteral("Select ISO Tests for PDF Report"));
    resize(880, 430);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    explanatoryLabel_ = new QLabel(this);
    explanatoryLabel_->setText(mode_ == Mode::Manage
        ? QStringLiteral(
              "Select one saved ISO test to display, or select one or more tests "
              "to delete. Deleting an ISO test removes only its 0h/Nh results and "
              "curve samples; the Watch Record, standard-position measurements, "
              "and other ISO tests are not changed.")
        : QStringLiteral(
              "Select the stored ISO tests to include in this PDF report. "
              "This selection does not change or delete database data."));
    explanatoryLabel_->setWordWrap(true);
    root->addWidget(explanatoryLabel_);

    table_ = new QTableWidget(this);
    table_->setObjectName(QStringLiteral("WatchAnalysisTable"));
    table_->setColumnCount(6);
    table_->setHorizontalHeaderLabels({
        QStringLiteral("Date / Time"),
        QStringLiteral("Elapsed Target"),
        QStringLiteral("Status"),
        QStringLiteral("0h / Nh"),
        QStringLiteral("Updated"),
        QStringLiteral("Version")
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
    actions->addSpacing(12);
    if (mode_ == Mode::Manage)
    {
        loadButton_ = new QPushButton(QStringLiteral("Display Selected"), this);
        deleteButton_ = new QPushButton(QStringLiteral("Delete Selected"), this);
        deleteButton_->setObjectName(QStringLiteral("WatchAnalysisDestructiveButton"));
        actions->addWidget(loadButton_);
        actions->addWidget(deleteButton_);
    }
    else
    {
        acceptSelectionButton_ = new QPushButton(
            QStringLiteral("Use Selected Tests"), this);
        acceptSelectionButton_->setObjectName(
            QStringLiteral("WatchAnalysisPrimaryButton"));
        actions->addWidget(acceptSelectionButton_);
    }
    actions->addStretch(1);

    auto* closeBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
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
        connect(loadButton_, &QPushButton::clicked, this, [this]() {
            const qint64 testId = selectedSingleTestId();
            if (testId > 0)
                emit loadRequested(testId);
        });
        connect(deleteButton_, &QPushButton::clicked, this, [this]() {
            const QVector<qint64> ids = selectedTestIds();
            if (!ids.isEmpty())
                emit deleteRequested(ids);
        });
        connect(table_, &QTableWidget::itemDoubleClicked, this,
                [this](QTableWidgetItem*) {
                    const qint64 testId = selectedSingleTestId();
                    if (testId > 0)
                        emit loadRequested(testId);
                });
    }
    else
    {
        closeBox->button(QDialogButtonBox::Close)->setText(
            QStringLiteral("Cancel"));
        connect(acceptSelectionButton_, &QPushButton::clicked,
                this, &QDialog::accept);
        connect(table_, &QTableWidget::itemDoubleClicked,
                this, [this](QTableWidgetItem*) {
                    if (selectedSingleTestId() > 0)
                        accept();
                });
    }
}

void IsochronismTestHistoryDialog::setTests(
    const QVector<WatchIsoTestSummary>& tests,
    qint64 displayedTestId)
{
    tests_ = tests;
    displayedTestId_ = displayedTestId;
    populateTable();
    updateActionStates();
}

void IsochronismTestHistoryDialog::populateTable()
{
    table_->clearContents();
    table_->setRowCount(tests_.size());
    for (int row = 0; row < tests_.size(); ++row)
    {
        const WatchIsoTestSummary& test = tests_.at(row);
        auto* startedItem = new QTableWidgetItem(
            test.startedUtc.isValid()
                ? test.startedUtc.toLocalTime().toString(
                      QStringLiteral("yyyy-MM-dd  h:mm:ss AP"))
                : QStringLiteral("—"));
        startedItem->setData(kTestIdRole, test.id);
        startedItem->setToolTip(QStringLiteral("ISO test #%1").arg(test.id));
        table_->setItem(row, 0, startedItem);
        table_->setItem(row, 1, new QTableWidgetItem(
            targetText(test.targetElapsedSeconds)));

        QString status = stateText(test.state);
        if (test.id == displayedTestId_)
            status += QStringLiteral(" (Displayed)");
        table_->setItem(row, 2, new QTableWidgetItem(status));
        table_->setItem(row, 3, new QTableWidgetItem(
            QStringLiteral("%1 / %2 of 6")
                .arg(test.zeroHourPositionCount)
                .arg(test.elapsedPositionCount)));
        table_->setItem(row, 4, new QTableWidgetItem(
            test.updatedUtc.isValid()
                ? test.updatedUtc.toLocalTime().toString(
                      QStringLiteral("yyyy-MM-dd  h:mm AP"))
                : QStringLiteral("—")));
        table_->setItem(row, 5, new QTableWidgetItem(
            test.applicationVersion.isEmpty()
                ? QStringLiteral("—")
                : test.applicationVersion));

        for (int column = 0; column < table_->columnCount(); ++column)
        {
            if (QTableWidgetItem* cell = table_->item(row, column))
            {
                cell->setTextAlignment(
                    column == 0 ? Qt::AlignLeft | Qt::AlignVCenter
                                : Qt::AlignCenter);
            }
        }
    }

    // ISO summaries are newest first. Match the report's Latest Test default
    // while allowing the operator to add older tests with multi-selection.
    if (mode_ == Mode::SelectForReport && table_->rowCount() > 0)
        table_->selectRow(0);
}

QVector<qint64> IsochronismTestHistoryDialog::selectedTestIds() const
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
        const qint64 id = first->data(kTestIdRole).toLongLong();
        if (id > 0)
            ids.push_back(id);
    }
    return ids;
}

qint64 IsochronismTestHistoryDialog::selectedSingleTestId() const
{
    const QVector<qint64> ids = selectedTestIds();
    return ids.size() == 1 ? ids.front() : -1;
}

void IsochronismTestHistoryDialog::updateActionStates()
{
    const int selectedCount = selectedTestIds().size();
    const bool haveRows = table_->rowCount() > 0;
    selectAllButton_->setEnabled(haveRows);
    clearSelectionButton_->setEnabled(selectedCount > 0);
    if (loadButton_)
        loadButton_->setEnabled(selectedCount == 1);
    if (deleteButton_)
        deleteButton_->setEnabled(selectedCount > 0);
    if (acceptSelectionButton_)
        acceptSelectionButton_->setEnabled(selectedCount > 0);
}
