#include "IsochronismWidget.h"

#include "ChronoPulseTheme.h"
#include "ChronoPulseThemeColors.h"
#include "IsochronismPlotWidget.h"
#include "IsochronismTestHistoryDialog.h"
#include "WatchAnalysis/WatchAnalysisCommon.h"

#include <QAbstractItemView>
#include <QBrush>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace
{
QLabel* fieldLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    return label;
}

QLabel* valueLabel(QWidget* parent)
{
    auto* label = new QLabel(QStringLiteral("—"), parent);
    label->setObjectName(QStringLiteral("WatchAnalysisToleranceValue"));
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return label;
}

QFrame* panel(QWidget* parent)
{
    auto* frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("WatchAnalysisPanel"));
    return frame;
}

bool isUnfinishedState(Isochronism::TestState state)
{
    return state == Isochronism::TestState::Active
        || state == Isochronism::TestState::LegacyWaitingForElapsedTime
        || state == Isochronism::TestState::LegacyPhase2;
}
}

IsochronismWidget::IsochronismWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent), database_(database)
{
    setObjectName(QStringLiteral("IsochronismWidget"));
    buildUi();
    populateTargetTimes();
    updateUi();
}

void IsochronismWidget::buildUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    auto* title = new QLabel(
        QStringLiteral("Isochronism (ISO) Measurement"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 1);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    root->addWidget(title);

    statusLabel_ = new QLabel(this);
    statusLabel_->setAlignment(Qt::AlignCenter);
    statusLabel_->setMaximumHeight(24);
    QFont statusFont = statusLabel_->font();
    statusFont.setBold(true);
    statusLabel_->setFont(statusFont);
    root->addWidget(statusLabel_);

    auto* testGroup = new QGroupBox(QStringLiteral("ISO Test"), this);
    auto* testLayout = new QGridLayout(testGroup);
    testLayout->setContentsMargins(9, 7, 9, 7);
    testLayout->setHorizontalSpacing(8);
    testLayout->setVerticalSpacing(5);
    elapsedTargetCombo_ = new QComboBox(testGroup);
    newTestButton_ = new QPushButton(QStringLiteral("New Test"), testGroup);
    manageTestsButton_ = new QPushButton(QStringLiteral("Manage Tests"), testGroup);
    testLayout->addWidget(new QLabel(QStringLiteral("Elapsed Target"), testGroup), 0, 0);
    testLayout->addWidget(elapsedTargetCombo_, 0, 1);
    testLayout->addWidget(newTestButton_, 0, 2);
    settlingValue_ = valueLabel(testGroup);
    settlingValue_->setText(QStringLiteral("1 minute"));
    testLayout->addWidget(new QLabel(QStringLiteral("Settling Before 0h"), testGroup), 1, 0);
    testLayout->addWidget(settlingValue_, 1, 1);
    testLayout->addWidget(manageTestsButton_, 1, 2);
    testLayout->setColumnStretch(1, 1);

    auto* stateGroup = new QGroupBox(QStringLiteral("Test Status"), this);
    auto* stateLayout = new QGridLayout(stateGroup);
    stateLayout->setContentsMargins(9, 7, 9, 7);
    stateLayout->setHorizontalSpacing(8);
    stateLayout->setVerticalSpacing(5);
    completedPositionsValue_ = valueLabel(stateGroup);
    auto* workflowValue = valueLabel(stateGroup);
    workflowValue->setText(QStringLiteral("Fully wind each position"));
    stateLayout->addWidget(fieldLabel(QStringLiteral("Completed Positions"), stateGroup), 0, 0);
    stateLayout->addWidget(completedPositionsValue_, 0, 1);
    stateLayout->addWidget(fieldLabel(QStringLiteral("Workflow"), stateGroup), 1, 0);
    stateLayout->addWidget(workflowValue, 1, 1);
    stateLayout->setColumnStretch(1, 1);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(8);
    controls->addWidget(testGroup, 3);
    controls->addWidget(stateGroup, 2);
    root->addLayout(controls);

    exportContent_ = new QWidget(this);
    auto* content = new QHBoxLayout(exportContent_);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(8);

    QFrame* plotPanel = panel(exportContent_);
    auto* plotLayout = new QVBoxLayout(plotPanel);
    plotLayout->setContentsMargins(9, 7, 9, 8);
    plotLayout->setSpacing(4);
    auto* plotTitle = new QLabel(
        QStringLiteral("ISO Curve — Rate (s/d) vs Amplitude (°)"), plotPanel);
    plotTitle->setObjectName(QStringLiteral("WatchAnalysisPlotTitle"));
    plotLayout->addWidget(plotTitle);
    plot_ = new IsochronismPlotWidget(plotPanel);
    plotLayout->addWidget(plot_, 1);
    rangeLabel_ = new QLabel(plotPanel);
    rangeLabel_->setObjectName(QStringLiteral("WatchAnalysisHint"));
    plotLayout->addWidget(rangeLabel_);

    auto* rightColumn = new QVBoxLayout;
    rightColumn->setSpacing(8);

    QFrame* tablePanel = panel(exportContent_);
    auto* tableLayout = new QVBoxLayout(tablePanel);
    tableLayout->setContentsMargins(8, 7, 8, 8);
    tableLayout->setSpacing(4);
    auto* tableTitle = new QLabel(
        QStringLiteral("Continuous Run Endpoints (0h vs Nh)"), tablePanel);
    tableTitle->setObjectName(QStringLiteral("WatchAnalysisPlotTitle"));
    tableLayout->addWidget(tableTitle);
    table_ = new QTableWidget(6, 6, tablePanel);
    table_->setObjectName(QStringLiteral("WatchAnalysisTable"));
    table_->setHorizontalHeaderLabels({
        QStringLiteral("Position"), QStringLiteral("Rate 0h"),
        QStringLiteral("Amp 0h"), QStringLiteral("Rate Nh"),
        QStringLiteral("Amp Nh"), QStringLiteral("ISO")
    });
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(25);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    for (int column = 1; column < table_->columnCount(); ++column)
        table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setAlternatingRowColors(true);
    table_->setFocusPolicy(Qt::NoFocus);
    table_->setShowGrid(true);
    table_->setMinimumWidth(465);
    table_->setMinimumHeight(220);
    tableLayout->addWidget(table_, 1);
    rightColumn->addWidget(tablePanel, 3);

    QFrame* analysisPanel = panel(exportContent_);
    auto* analysisLayout = new QGridLayout(analysisPanel);
    analysisLayout->setContentsMargins(10, 8, 10, 8);
    analysisLayout->setHorizontalSpacing(8);
    analysisLayout->setVerticalSpacing(5);
    auto* analysisTitle = new QLabel(
        QStringLiteral("Calculated Values — after all six positions"), analysisPanel);
    analysisTitle->setObjectName(QStringLiteral("WatchAnalysisPlotTitle"));
    analysisLayout->addWidget(analysisTitle, 0, 0, 1, 4);

    ieValue_ = valueLabel(analysisPanel);
    imValue_ = valueLabel(analysisPanel);
    imStarValue_ = valueLabel(analysisPanel);
    pmaxValue_ = valueLabel(analysisPanel);
    dxRateValue_ = valueLabel(analysisPanel);
    dxBeatErrorValue_ = valueLabel(analysisPanel);
    dxAmplitudeValue_ = valueLabel(analysisPanel);

    analysisLayout->addWidget(fieldLabel(QStringLiteral("Ie"), analysisPanel), 1, 0);
    analysisLayout->addWidget(ieValue_, 1, 1);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("DX Rate"), analysisPanel), 1, 2);
    analysisLayout->addWidget(dxRateValue_, 1, 3);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("Im"), analysisPanel), 2, 0);
    analysisLayout->addWidget(imValue_, 2, 1);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("DX Beat Error"), analysisPanel), 2, 2);
    analysisLayout->addWidget(dxBeatErrorValue_, 2, 3);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("Im*"), analysisPanel), 3, 0);
    analysisLayout->addWidget(imStarValue_, 3, 1);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("DX Amplitude"), analysisPanel), 3, 2);
    analysisLayout->addWidget(dxAmplitudeValue_, 3, 3);
    analysisLayout->addWidget(fieldLabel(QStringLiteral("Pmax (0h)"), analysisPanel), 4, 0);
    analysisLayout->addWidget(pmaxValue_, 4, 1);
    analysisLayout->setColumnStretch(1, 1);
    analysisLayout->setColumnStretch(3, 1);
    rightColumn->addWidget(analysisPanel, 2);

    content->addWidget(plotPanel, 13);
    content->addLayout(rightColumn, 7);
    root->addWidget(exportContent_, 1);

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    exportButton_ = new QPushButton(QStringLiteral("Export Image"), this);
    exportButton_->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    footer->addWidget(exportButton_);
    root->addLayout(footer);

    connect(newTestButton_, &QPushButton::clicked,
            this, &IsochronismWidget::createNewTest);
    connect(manageTestsButton_, &QPushButton::clicked,
            this, &IsochronismWidget::manageTests);
    connect(exportButton_, &QPushButton::clicked,
            this, &IsochronismWidget::exportImage);
}

void IsochronismWidget::populateTargetTimes()
{
    elapsedTargetCombo_->clear();
    elapsedTargetCombo_->addItem(QStringLiteral("1 hour"), 3600LL);
    elapsedTargetCombo_->addItem(QStringLiteral("6 hours"), 6LL * 3600LL);
    elapsedTargetCombo_->addItem(QStringLiteral("12 hours"), 12LL * 3600LL);
    elapsedTargetCombo_->addItem(QStringLiteral("24 hours"), 24LL * 3600LL);
    elapsedTargetCombo_->addItem(QStringLiteral("48 hours"), 48LL * 3600LL);
    elapsedTargetCombo_->addItem(QStringLiteral("Custom…"), -1LL);
    elapsedTargetCombo_->setCurrentIndex(elapsedTargetCombo_->findData(24LL * 3600LL));
}

void IsochronismWidget::setActiveWatch(qint64 watchId,
                                       const QString& description)
{
    if (watchId_ == watchId && watchDescription_ == description.trimmed())
        return;
    watchId_ = watchId;
    watchDescription_ = description.trimmed();
    activeTestId_ = -1;
    test_ = WatchIsoTest();
    statusError_.clear();
    if (isVisible())
        refresh();
    else
        updateUi();
}

void IsochronismWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (nomenclature_ == nomenclature)
        return;
    nomenclature_ = nomenclature;
    plot_->setPositionNomenclature(nomenclature_);
    populateResults();
}

void IsochronismWidget::setHostRunState(bool anyRunActive, bool isoRunActive)
{
    const bool isoRunFinished = isoRunActive_ && !isoRunActive;
    anyRunActive_ = anyRunActive;
    isoRunActive_ = isoRunActive;
    if (isoRunFinished)
    {
        livePosition_.clear();
        liveCurveSamples_.clear();
        liveCurveAggregator_.reset();
    }
    updateUi();
}

void IsochronismWidget::beginLiveCapture(const QString& canonicalPosition)
{
    livePosition_ = canonicalPosition.trimmed().toUpper();
    liveCurveSamples_.clear();
    liveCurveAggregator_.reset();
    populatePlot();
}

void IsochronismWidget::appendLiveSample(
    const WatchMeasurementSample& measurement)
{
    if (livePosition_.isEmpty()
        || !std::isfinite(measurement.rateSecondsPerDay)
        || !std::isfinite(measurement.beatErrorMilliseconds)
        || !std::isfinite(measurement.amplitudeDegrees))
    {
        return;
    }

    // Aggregate every complete result in a fixed acquisition-time bucket
    // instead of selecting whichever instantaneous value happens to arrive
    // after a GUI timer expires. Database promotion uses the same class.
    Isochronism::CurveInputSample input;
    input.elapsedMilliseconds = measurement.elapsedMilliseconds;
    input.recordedAtUtcMilliseconds =
        measurement.recordedAtUtc.toMSecsSinceEpoch();
    input.rateSecondsPerDay = measurement.rateSecondsPerDay;
    input.beatErrorMilliseconds = measurement.beatErrorMilliseconds;
    input.amplitudeDegrees = measurement.amplitudeDegrees;
    const std::optional<Isochronism::CurveAggregate> aggregate =
        liveCurveAggregator_.add(input);
    if (!aggregate)
        return;

    WatchIsoCurveSample sample;
    sample.phase = Isochronism::Phase::FullyWound;
    sample.position = livePosition_;
    sample.recordedAtUtc = QDateTime::fromMSecsSinceEpoch(
        aggregate->recordedAtUtcMilliseconds, QTimeZone::UTC);
    sample.rateSecondsPerDay = aggregate->rateSecondsPerDay;
    sample.beatErrorMilliseconds = aggregate->beatErrorMilliseconds;
    sample.amplitudeDegrees = aggregate->amplitudeDegrees;
    liveCurveSamples_.push_back(sample);
    populatePlot();
}

void IsochronismWidget::applyThemeColors()
{
    plot_->applyThemeColors();
    updateUi();
}

void IsochronismWidget::refresh()
{
    statusError_.clear();
    if (!database_ || !database_->isOpen() || watchId_ <= 0)
    {
        activeTestId_ = -1;
        test_ = WatchIsoTest();
        clearResults();
        updateUi();
        return;
    }

    QString error;
    const QVector<WatchIsoTestSummary> summaries =
        database_->isoTestSummaries(watchId_, &error);
    if (!error.isEmpty())
    {
        statusError_ = error;
        clearResults();
        updateUi();
        return;
    }

    const auto known = std::find_if(
        summaries.cbegin(), summaries.cend(), [this](const WatchIsoTestSummary& value) {
            return value.id == activeTestId_;
        });
    if (known == summaries.cend())
    {
        const auto unfinished = std::find_if(
            summaries.cbegin(), summaries.cend(), [](const WatchIsoTestSummary& value) {
                return isUnfinishedState(value.state);
            });
        activeTestId_ = unfinished != summaries.cend()
            ? unfinished->id
            : (summaries.isEmpty() ? -1 : summaries.constFirst().id);
    }

    if (activeTestId_ > 0
        && !database_->isoTestById(watchId_, activeTestId_, &test_, &error))
    {
        activeTestId_ = -1;
        test_ = WatchIsoTest();
        statusError_ = error;
    }
    populateResults();
    updateUi();
}

bool IsochronismWidget::preparePositionRun(
    const QString& canonicalPosition, QString* errorMessage)
{
    if (errorMessage) errorMessage->clear();
    if (!database_ || !database_->isOpen() || watchId_ <= 0)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "Open a saved Watch Record before starting an ISO measurement.");
        return false;
    }
    if (activeTestId_ <= 0)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "Choose New Test or Manage Tests before starting an ISO measurement.");
        return false;
    }

    const QString position = canonicalPosition.trimmed().toUpper();
    if (!Isochronism::isRequiredPosition(position.toStdString()))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "Select one ISO position on the right: DU, DD, CL, CD, CR, or CU.");
        return false;
    }

    QString error;
    if (!database_->isoTestById(watchId_, activeTestId_, &test_, &error))
    {
        if (errorMessage) *errorMessage = error;
        return false;
    }
    if (test_.summary.state != Isochronism::TestState::Active)
    {
        if (errorMessage)
        {
            *errorMessage = test_.summary.state == Isochronism::TestState::Complete
                ? QStringLiteral("This ISO test is complete. Choose New Test to start another.")
                : QStringLiteral(
                      "This test was created by the superseded two-session ISO workflow. "
                      "It is read-only; choose New Test for a continuous position run.");
        }
        return false;
    }

    const auto existing0h = std::find_if(
        test_.results.cbegin(), test_.results.cend(), [&position](const WatchIsoPositionResult& value) {
            return value.position == position
                && value.phase == Isochronism::Phase::FullyWound;
        });
    const auto existingNh = std::find_if(
        test_.results.cbegin(), test_.results.cend(), [&position](const WatchIsoPositionResult& value) {
            return value.position == position
                && value.phase == Isochronism::Phase::AfterElapsedTime;
        });
    const bool replacing = existing0h != test_.results.cend()
        && existingNh != test_.results.cend();

    const QString prompt = QStringLiteral(
        "%1Fully wind the watch, place it in %2, and leave it undisturbed.\n\n"
        "ChronoPulse will settle for one minute, then continuously record for %3. "
        "The first and final complete integration results become 0h and Nh.\n\nStart now?")
        .arg(replacing
                 ? QStringLiteral(
                       "This position is already complete. A successful new run will replace it.\n\n")
                 : QString(),
             WatchAnalysis::longPositionName(position, nomenclature_),
             targetText(test_.summary.targetElapsedSeconds));
    if (QMessageBox::question(
            this, QStringLiteral("Start Continuous ISO Run"), prompt,
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel) != QMessageBox::Yes)
    {
        return false;
    }
    updateUi();
    return true;
}

qint64 IsochronismWidget::activeTestId() const
{
    return activeTestId_;
}

qint64 IsochronismWidget::targetElapsedMilliseconds() const
{
    return activeTestId_ > 0 && test_.summary.targetElapsedSeconds > 0
        ? test_.summary.targetElapsedSeconds * 1000LL
        : 0;
}

qint64 IsochronismWidget::settlingMilliseconds() const
{
    return Isochronism::kSettlingMilliseconds;
}

void IsochronismWidget::createNewTest()
{
    if (anyRunActive_ || !database_ || !database_->isOpen() || watchId_ <= 0)
        return;

    // Resolve a Custom target before changing the existing test. Cancelling
    // the prompt must never abandon an in-progress measurement.
    const qint64 targetSeconds = selectedTargetSeconds();
    if (targetSeconds <= 0)
        return;

    QString error;
    const QVector<WatchIsoTestSummary> summaries =
        database_->isoTestSummaries(watchId_, &error);
    if (!error.isEmpty())
    {
        QMessageBox::warning(this, QStringLiteral("ISO Test"), error);
        return;
    }
    const auto unfinished = std::find_if(
        summaries.cbegin(), summaries.cend(), [](const WatchIsoTestSummary& value) {
            return isUnfinishedState(value.state);
        });
    if (unfinished != summaries.cend())
    {
        const auto choice = QMessageBox::question(
            this, QStringLiteral("Start New ISO Test"),
            QStringLiteral(
                "This watch has an unfinished ISO test. Mark it as abandoned and start a new test?"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (choice != QMessageBox::Yes)
            return;
        if (!database_->abandonIsoTest(watchId_, unfinished->id, &error))
        {
            QMessageBox::warning(this, QStringLiteral("ISO Test"), error);
            return;
        }
    }

    const qint64 id = database_->createIsoTest(
        watchId_, targetSeconds, QCoreApplication::applicationVersion(), &error);
    if (id <= 0)
    {
        QMessageBox::warning(this, QStringLiteral("Unable to Create ISO Test"), error);
        return;
    }
    activeTestId_ = id;
    refresh();
    emit activeTestChanged();
}

void IsochronismWidget::manageTests()
{
    if (anyRunActive_ || !database_ || !database_->isOpen() || watchId_ <= 0)
        return;
    QString error;
    const QVector<WatchIsoTestSummary> summaries =
        database_->isoTestSummaries(watchId_, &error);
    if (!error.isEmpty())
    {
        QMessageBox::warning(this, QStringLiteral("ISO Test History"), error);
        return;
    }
    if (summaries.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("ISO Test History"),
                                 QStringLiteral("This watch has no saved ISO tests."));
        return;
    }

    IsochronismTestHistoryDialog dialog(
        summaries, activeTestId_,
        IsochronismTestHistoryDialog::Mode::Manage, this);

    connect(&dialog, &IsochronismTestHistoryDialog::loadRequested,
            this, [this, &dialog](qint64 selectedTestId) {
                if (displayStoredTest(selectedTestId, &dialog))
                    dialog.accept();
            });

    connect(&dialog, &IsochronismTestHistoryDialog::deleteRequested,
            this, [this, &dialog](const QVector<qint64>& testIds) {
                deleteStoredTests(testIds, dialog);
            });

    dialog.exec();
}

bool IsochronismWidget::displayStoredTest(qint64 testId,
                                          QWidget* messageParent)
{
    // Load the complete test before changing activeTestId_. A stale history row
    // therefore cannot leave the ISO Display pointing at an unavailable test.
    WatchIsoTest selectedTest;
    QString error;
    if (!database_->isoTestById(watchId_, testId, &selectedTest, &error))
    {
        QMessageBox::warning(
            messageParent, QStringLiteral("Unable to Display ISO Test"), error);
        return false;
    }

    activeTestId_ = testId;
    test_ = std::move(selectedTest);
    statusError_.clear();
    livePosition_.clear();
    liveCurveSamples_.clear();
    liveCurveAggregator_.reset();
    populateResults();
    updateUi();
    emit activeTestChanged();
    return true;
}

void IsochronismWidget::deleteStoredTests(
    const QVector<qint64>& testIds,
    IsochronismTestHistoryDialog& dialog)
{
    if (testIds.isEmpty())
        return;

    // Re-read the lightweight summaries at confirmation time. This catches a
    // selected unfinished test even when a different historical test happens
    // to be displayed.
    QString historyError;
    const QVector<WatchIsoTestSummary> currentSummaries =
        database_->isoTestSummaries(watchId_, &historyError);
    if (!historyError.isEmpty())
    {
        QMessageBox::critical(
            &dialog, QStringLiteral("ISO Test History"), historyError);
        return;
    }
    const bool deletingUnfinished = std::any_of(
        currentSummaries.cbegin(), currentSummaries.cend(),
        [&testIds](const WatchIsoTestSummary& summary) {
            return testIds.contains(summary.id)
                && isUnfinishedState(summary.state);
        });

    const int count = testIds.size();
    QString warning = QStringLiteral(
        "Permanently delete %1 selected ISO test%2 and all stored "
        "0h/Nh results and curve samples?\n\n"
        "The Watch Record, standard-position measurements, and "
        "unselected ISO tests will not be changed.")
        .arg(count)
        .arg(count == 1 ? QString() : QStringLiteral("s"));
    const bool deletingDisplayed = testIds.contains(activeTestId_);
    if (deletingUnfinished)
    {
        warning += QStringLiteral(
            "\n\nThe selection includes an unfinished ISO test. "
            "Deleting it will end that test.");
    }
    if (deletingDisplayed && !deletingUnfinished)
    {
        warning += QStringLiteral(
            "\n\nThe selection includes the ISO test currently displayed.");
    }

    if (QMessageBox::warning(
            &dialog, QStringLiteral("Delete ISO Tests"), warning,
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel) != QMessageBox::Yes)
    {
        return;
    }

    QString deleteError;
    int deletedCount = 0;
    if (!database_->deleteIsoTests(
            watchId_, testIds, &deletedCount, &deleteError))
    {
        QMessageBox::critical(
            &dialog, QStringLiteral("ISO Test Delete Failed"), deleteError);
        return;
    }

    if (deletedCount == 0)
    {
        QMessageBox::information(
            &dialog, QStringLiteral("ISO Test History"),
            QStringLiteral(
                "The selected ISO tests were no longer present. "
                "The history will be refreshed."));
    }

    if (deletingDisplayed && deletedCount > 0)
    {
        activeTestId_ = -1;
        test_ = WatchIsoTest();
        livePosition_.clear();
        liveCurveSamples_.clear();
        liveCurveAggregator_.reset();
    }

    refresh();
    emit activeTestChanged();

    QString refreshError;
    const QVector<WatchIsoTestSummary> remaining =
        database_->isoTestSummaries(watchId_, &refreshError);
    if (!refreshError.isEmpty())
    {
        QMessageBox::warning(
            &dialog, QStringLiteral("ISO Test History"), refreshError);
        dialog.reject();
        return;
    }
    dialog.setTests(remaining, activeTestId_);
}

void IsochronismWidget::exportImage()
{
    const QString fileName = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export ISO Display"),
        QStringLiteral("ISO_Display.png"), QStringLiteral("PNG Image (*.png)"));
    if (fileName.isEmpty())
        return;
    if (!exportContent_ || !exportContent_->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(this, QStringLiteral("Export ISO Display"),
                             QStringLiteral("Unable to export the ISO Display image."));
    }
}

void IsochronismWidget::updateUi()
{
    const bool haveWatch = database_ && database_->isOpen() && watchId_ > 0;
    const bool haveTest = haveWatch && activeTestId_ > 0;
    const Isochronism::TestState state = haveTest
        ? test_.summary.state : Isochronism::TestState::Abandoned;
    const bool unfinished = isUnfinishedState(state);

    newTestButton_->setEnabled(haveWatch && !anyRunActive_);
    manageTestsButton_->setEnabled(haveWatch && !anyRunActive_);
    elapsedTargetCombo_->setEnabled(haveWatch && !anyRunActive_ && !unfinished);
    exportButton_->setEnabled(haveTest && !test_.results.isEmpty());
    statusLabel_->setToolTip(watchDescription_);
    settlingValue_->setText(QStringLiteral("1 minute"));

    if (!haveWatch)
    {
        statusLabel_->setText(
            QStringLiteral("Select an active saved Watch Record to begin an ISO test."));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulsePlotColors::TextMuted.name()));
        completedPositionsValue_->setText(QStringLiteral("—"));
        return;
    }
    if (!statusError_.isEmpty())
    {
        statusLabel_->setText(statusError_);
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulseTheme::accentRed().name()));
        completedPositionsValue_->setText(QStringLiteral("Unavailable"));
        return;
    }
    if (!haveTest)
    {
        statusLabel_->setText(
            QStringLiteral(
                "Choose New Test, fully wind the watch, and measure one position continuously."));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulseTheme::accentCyan().name()));
        completedPositionsValue_->setText(QStringLiteral("0 of 6"));
        return;
    }

    const int targetIndex = elapsedTargetCombo_->findData(
        test_.summary.targetElapsedSeconds);
    if (targetIndex >= 0)
    {
        const QSignalBlocker blocker(elapsedTargetCombo_);
        elapsedTargetCombo_->setCurrentIndex(targetIndex);
    }
    else
    {
        const QSignalBlocker blocker(elapsedTargetCombo_);
        int customIndex = elapsedTargetCombo_->findData(
            test_.summary.targetElapsedSeconds);
        if (customIndex < 0)
        {
            const int insertAt = qMax(0, elapsedTargetCombo_->count() - 1);
            elapsedTargetCombo_->insertItem(
                insertAt, targetText(test_.summary.targetElapsedSeconds),
                test_.summary.targetElapsedSeconds);
            customIndex = insertAt;
        }
        elapsedTargetCombo_->setCurrentIndex(customIndex);
    }

    const int completedPositions = qMin(
        test_.summary.zeroHourPositionCount,
        test_.summary.elapsedPositionCount);
    completedPositionsValue_->setText(
        QStringLiteral("%1 of 6").arg(completedPositions));

    switch (state)
    {
    case Isochronism::TestState::Active:
        statusLabel_->setText(
            isoRunActive_
                ? QStringLiteral(
                      "ISO position run active — settling is excluded; 0h begins when acquisition starts")
                : QStringLiteral(
                      "%1 of 6 positions complete — fully wind, select a position, then press Run")
                      .arg(completedPositions));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulseTheme::accentAmber().name()));
        break;
    case Isochronism::TestState::LegacyWaitingForElapsedTime:
    case Isochronism::TestState::LegacyPhase2:
        statusLabel_->setText(
            QStringLiteral(
                "Historical two-session ISO test — read-only; choose New Test for the continuous workflow"));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulsePlotColors::TextMuted.name()));
        break;
    case Isochronism::TestState::Complete:
        statusLabel_->setText(
            QStringLiteral("ISO test complete — six continuous position runs compared"));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulseTheme::accentGreen().name()));
        completedPositionsValue_->setText(QStringLiteral("6 of 6"));
        break;
    case Isochronism::TestState::Abandoned:
        statusLabel_->setText(QStringLiteral("Historical ISO test — abandoned"));
        statusLabel_->setStyleSheet(
            QStringLiteral("color: %1;").arg(ChronoPulsePlotColors::TextMuted.name()));
        break;
    }
}

void IsochronismWidget::populateResults()
{
    clearResults();
    if (activeTestId_ <= 0)
        return;

    std::vector<Isochronism::Measurement> measurements;
    measurements.reserve(static_cast<std::size_t>(test_.results.size()));
    for (const WatchIsoPositionResult& value : test_.results)
    {
        Isochronism::Measurement measurement;
        measurement.position = value.position.toStdString();
        measurement.phase = value.phase;
        measurement.rateSecondsPerDay = value.averageRateSecondsPerDay;
        measurement.beatErrorMilliseconds = value.averageBeatErrorMilliseconds;
        measurement.amplitudeDegrees = value.averageAmplitudeDegrees;
        measurement.durationMilliseconds = value.durationMilliseconds;
        measurement.sampleCount = value.sampleCount;
        measurements.push_back(measurement);
    }
    const Isochronism::Analysis analysis = Isochronism::analyze(measurements);

    for (int row = 0; row < static_cast<int>(Isochronism::kRequiredPositions.size()); ++row)
    {
        const QString position = QString::fromLatin1(
            Isochronism::kRequiredPositions[static_cast<std::size_t>(row)]);
        auto* positionItem = new QTableWidgetItem(positionLabel(position));
        positionItem->setTextAlignment(Qt::AlignCenter);
        positionItem->setForeground(
            QBrush(WatchAnalysis::colorForPosition(position)));
        QFont font = positionItem->font();
        font.setBold(true);
        positionItem->setFont(font);
        table_->setItem(row, 0, positionItem);

        const Isochronism::PositionAnalysis& value =
            analysis.positions[static_cast<std::size_t>(row)];
        const QString values[] = {
            value.hasFullyWound
                ? signedValue(value.fullyWound.rateSecondsPerDay, 2, QStringLiteral(" s/d"))
                : QStringLiteral("—"),
            value.hasFullyWound
                ? unsignedValue(value.fullyWound.amplitudeDegrees, 1, QStringLiteral("°"))
                : QStringLiteral("—"),
            value.hasAfterElapsed
                ? signedValue(value.afterElapsed.rateSecondsPerDay, 2, QStringLiteral(" s/d"))
                : QStringLiteral("—"),
            value.hasAfterElapsed
                ? unsignedValue(value.afterElapsed.amplitudeDegrees, 1, QStringLiteral("°"))
                : QStringLiteral("—"),
            value.hasFullyWound && value.hasAfterElapsed
                ? signedValue(value.isochronismSecondsPerDay, 2, QStringLiteral(" s/d"))
                : QStringLiteral("—")
        };
        for (int column = 1; column < 6; ++column)
        {
            auto* item = new QTableWidgetItem(values[column - 1]);
            item->setTextAlignment(Qt::AlignCenter);
            table_->setItem(row, column, item);
        }
    }

    populatePlot();
    populateAnalysis(analysis);
}

void IsochronismWidget::populatePlot()
{
    QVector<Isochronism::PlotPoint> points;
    points.reserve(test_.curveSamples.size() + liveCurveSamples_.size());
    for (const WatchIsoCurveSample& sample : test_.curveSamples)
    {
        // A replacement run owns this position visually as soon as settled
        // acquisition begins. If it is stopped early, refresh() restores the
        // previously completed stored curve unchanged.
        if (!livePosition_.isEmpty() && sample.position == livePosition_)
            continue;
        Isochronism::PlotPoint point;
        point.position = sample.position;
        point.amplitudeDegrees = sample.amplitudeDegrees;
        point.rateSecondsPerDay = sample.rateSecondsPerDay;
        points.push_back(point);
    }
    for (const WatchIsoCurveSample& sample : liveCurveSamples_)
    {
        Isochronism::PlotPoint point;
        point.position = sample.position;
        point.amplitudeDegrees = sample.amplitudeDegrees;
        point.rateSecondsPerDay = sample.rateSecondsPerDay;
        points.push_back(point);
    }
    plot_->setPoints(points);
    rangeLabel_->setText(plot_->rangeDescription());
}

void IsochronismWidget::populateAnalysis(const Isochronism::Analysis& analysis)
{
    if (!analysis.complete)
    {
        for (QLabel* label : {ieValue_, imValue_, imStarValue_, pmaxValue_,
                              dxRateValue_, dxBeatErrorValue_, dxAmplitudeValue_})
            label->setText(QStringLiteral("—"));
        return;
    }
    ieValue_->setText(unsignedValue(
        analysis.ieSecondsPerDay, 2, QStringLiteral(" s/d")));
    imValue_->setText(signedValue(
        analysis.imSecondsPerDay, 2, QStringLiteral(" s/d")));
    imStarValue_->setText(signedValue(
        analysis.imStarSecondsPerDay, 2, QStringLiteral(" s/d")));
    pmaxValue_->setText(unsignedValue(
        analysis.pmaxSecondsPerDay, 2, QStringLiteral(" s/d")));
    dxRateValue_->setText(signedValue(
        analysis.dxRateSecondsPerDay, 2, QStringLiteral(" s/d")));
    dxBeatErrorValue_->setText(signedValue(
        analysis.dxBeatErrorMilliseconds, 2, QStringLiteral(" ms")));
    dxAmplitudeValue_->setText(signedValue(
        analysis.dxAmplitudeDegrees, 1, QStringLiteral("°")));
}

void IsochronismWidget::clearResults()
{
    table_->clearContents();
    for (int row = 0; row < table_->rowCount(); ++row)
    {
        const QString position = QString::fromLatin1(
            Isochronism::kRequiredPositions[static_cast<std::size_t>(row)]);
        auto* positionItem = new QTableWidgetItem(positionLabel(position));
        positionItem->setTextAlignment(Qt::AlignCenter);
        positionItem->setForeground(
            QBrush(WatchAnalysis::colorForPosition(position)));
        QFont font = positionItem->font();
        font.setBold(true);
        positionItem->setFont(font);
        table_->setItem(row, 0, positionItem);
        for (int column = 1; column < table_->columnCount(); ++column)
        {
            auto* item = new QTableWidgetItem(QStringLiteral("—"));
            item->setTextAlignment(Qt::AlignCenter);
            table_->setItem(row, column, item);
        }
    }
    plot_->setPoints({});
    rangeLabel_->setText(plot_->rangeDescription());
    populateAnalysis(Isochronism::Analysis{});
}

qint64 IsochronismWidget::selectedTargetSeconds()
{
    qint64 seconds = elapsedTargetCombo_->currentData().toLongLong();
    if (seconds > 0)
        return seconds;

    bool accepted = false;
    const double hours = QInputDialog::getDouble(
        this, QStringLiteral("Custom ISO Elapsed Time"),
        QStringLiteral("Elapsed time (hours)"), 24.0,
        1.0 / 60.0, 24.0 * 365.0, 2, &accepted);
    if (!accepted)
        return -1;
    seconds = qMax<qint64>(60, qRound64(hours * 3600.0));
    return seconds;
}

QString IsochronismWidget::targetText(qint64 seconds) const
{
    if (seconds <= 48 * 3600 && seconds % 3600 == 0)
    {
        const qint64 hours = seconds / 3600;
        return QStringLiteral("%1 hour%2").arg(hours).arg(
            hours == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds % (24 * 3600) == 0)
    {
        const qint64 days = seconds / (24 * 3600);
        return QStringLiteral("%1 day%2").arg(days).arg(days == 1 ? QString() : QStringLiteral("s"));
    }
    if (seconds % 3600 == 0)
    {
        const qint64 hours = seconds / 3600;
        return QStringLiteral("%1 hour%2").arg(hours).arg(hours == 1 ? QString() : QStringLiteral("s"));
    }
    return QStringLiteral("%1 hours").arg(seconds / 3600.0, 0, 'f', 2);
}

QString IsochronismWidget::positionLabel(const QString& canonicalPosition) const
{
    return WatchAnalysis::shortPositionName(canonicalPosition, nomenclature_);
}

QString IsochronismWidget::signedValue(double value, int decimals,
                                       const QString& suffix)
{
    const QString number = QString::number(value, 'f', decimals);
    return (value > 0.0 ? QStringLiteral("+") : QString()) + number + suffix;
}

QString IsochronismWidget::unsignedValue(double value, int decimals,
                                         const QString& suffix)
{
    return QStringLiteral("%1%2").arg(value, 0, 'f', decimals).arg(suffix);
}
