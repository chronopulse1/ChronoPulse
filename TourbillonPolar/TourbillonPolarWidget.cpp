#include "TourbillonPolarWidget.h"

#include "TourbillonPolarPlotWidget.h"
#include "TourbillonPolarPositions.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

TourbillonPolarWidget::TourbillonPolarWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TourbillonPolarWidget"));
    buildUi();
    populateControls();
    plot_->setModel(&model_);
    updateUi();
}

void TourbillonPolarWidget::buildUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    titleLabel_ = new QLabel(QStringLiteral("Tourbillon Polar Measurement"), this);
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 1);
    titleLabel_->setFont(titleFont);
    titleLabel_->setAlignment(Qt::AlignCenter);
    root->addWidget(titleLabel_);

    eligibilityLabel_ = new QLabel(this);
    eligibilityLabel_->setWordWrap(false);
    eligibilityLabel_->setAlignment(Qt::AlignCenter);
    eligibilityLabel_->setMaximumHeight(24);
    root->addWidget(eligibilityLabel_);

    // Keep all run configuration in a compact two-row grid.  The original
    // four-row form forced the neighboring Run Status box to the same tall
    // height and unnecessarily reduced the plot.  This arrangement preserves
    // the same settings while returning vertical space to the graph.
    auto* configurationGroup = new QGroupBox(
        QStringLiteral("Tourbillon Configuration"), this);
    auto* configurationLayout = new QGridLayout(configurationGroup);
    configurationLayout->setContentsMargins(9, 7, 9, 7);
    configurationLayout->setHorizontalSpacing(8);
    configurationLayout->setVerticalSpacing(5);

    directionCombo_ = new QComboBox(configurationGroup);
    rotationTimeCombo_ = new QComboBox(configurationGroup);
    startPositionCombo_ = new QComboBox(configurationGroup);
    rotationsSpin_ = new QSpinBox(configurationGroup);
    rotationsSpin_->setRange(
        TourbillonPolar::Model::minimumRotations(),
        TourbillonPolar::Model::maximumRotationsForPeriod(60));
    rotationsSpin_->setValue(5);
    rotationsSpin_->setSuffix(QStringLiteral(" rotations"));

    configurationLayout->addWidget(
        new QLabel(QStringLiteral("Rotation Sense"), configurationGroup), 0, 0);
    configurationLayout->addWidget(directionCombo_, 0, 1);
    configurationLayout->addWidget(
        new QLabel(QStringLiteral("Rotation Time"), configurationGroup), 0, 2);
    configurationLayout->addWidget(rotationTimeCombo_, 0, 3);
    configurationLayout->addWidget(
        new QLabel(QStringLiteral("Start Position"), configurationGroup), 1, 0);
    configurationLayout->addWidget(startPositionCombo_, 1, 1);
    configurationLayout->addWidget(
        new QLabel(QStringLiteral("Measurement"), configurationGroup), 1, 2);
    configurationLayout->addWidget(rotationsSpin_, 1, 3);
    configurationLayout->setColumnStretch(1, 1);
    configurationLayout->setColumnStretch(3, 1);

    // Metric and Plot Mode are presentation controls only.  Plot Mode remains
    // immediately below Metric as requested, in its own compact group.
    auto* displayGroup = new QGroupBox(QStringLiteral("Display"), this);
    auto* displayControls = new QFormLayout(displayGroup);
    displayControls->setContentsMargins(9, 7, 9, 7);
    displayControls->setSpacing(5);
    displayControls->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    metricCombo_ = new QComboBox(displayGroup);
    plotModeCombo_ = new QComboBox(displayGroup);
    displayControls->addRow(QStringLiteral("Metric"), metricCombo_);
    displayControls->addRow(QStringLiteral("Plot Mode"), plotModeCombo_);

    auto* controlsRow = new QHBoxLayout;
    controlsRow->setSpacing(8);
    controlsRow->addWidget(configurationGroup, 3);
    controlsRow->addWidget(displayGroup, 1);
    root->addLayout(controlsRow);

    // Run Status is intentionally a shallow, full-width strip.  It reports
    // state without competing with the Polar graph for vertical space.
    auto* statusGroup = new QGroupBox(QStringLiteral("Run Status"), this);
    statusGroup->setMaximumHeight(62);
    auto* statusLayout = new QHBoxLayout(statusGroup);
    statusLayout->setContentsMargins(9, 5, 9, 5);
    statusLayout->setSpacing(14);
    runStatusLabel_ = new QLabel(statusGroup);
    runStatusLabel_->setWordWrap(false);
    runStatusLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    progressLabel_ = new QLabel(statusGroup);
    progressLabel_->setWordWrap(false);
    progressLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusLayout->addWidget(runStatusLabel_, 2);
    statusLayout->addWidget(progressLabel_, 3);
    root->addWidget(statusGroup);

    auto* contentRow = new QHBoxLayout;
    contentRow->setSpacing(8);
    plot_ = new TourbillonPolarPlotWidget(this);
    contentRow->addWidget(plot_, 1);

    summaryTable_ = new QTableWidget(6, 4, this);
    // Reuse the same themed table contract as Radar/Watch Analysis.  This is
    // important in dark mode: QTableWidget's platform palette may otherwise
    // leave a light cell background with light text after a live theme switch.
    summaryTable_->setObjectName(QStringLiteral("WatchAnalysisTable"));
    summaryTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Point"), QStringLiteral("Rate"),
         QStringLiteral("Beat Error"), QStringLiteral("Amplitude")});
    summaryTable_->verticalHeader()->setVisible(false);
    summaryTable_->verticalHeader()->setDefaultSectionSize(25);
    summaryTable_->horizontalHeader()->setSectionResizeMode(
        0, QHeaderView::ResizeToContents);
    for (int column = 1; column < summaryTable_->columnCount(); ++column)
        summaryTable_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    summaryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    summaryTable_->setSelectionMode(QAbstractItemView::NoSelection);
    summaryTable_->setAlternatingRowColors(true);
    summaryTable_->setFocusPolicy(Qt::NoFocus);
    summaryTable_->setShowGrid(true);
    summaryTable_->setMinimumWidth(340);
    summaryTable_->setMaximumWidth(420);
    summaryTable_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    const QStringList rows{
        QStringLiteral("P000"), QStringLiteral("P090"),
        QStringLiteral("P180"), QStringLiteral("P270"),
        QStringLiteral("Xv"), QStringLiteral("Xp")
    };
    for (int row = 0; row < rows.size(); ++row)
    {
        auto* item = new QTableWidgetItem(rows[row]);
        QFont font = item->font();
        font.setBold(true);
        item->setFont(font);
        item->setTextAlignment(Qt::AlignCenter);
        summaryTable_->setItem(row, 0, item);
        for (int column = 1; column < 4; ++column)
        {
            auto* valueItem = new QTableWidgetItem(QStringLiteral("—"));
            valueItem->setTextAlignment(Qt::AlignCenter);
            summaryTable_->setItem(row, column, valueItem);
        }
    }
    contentRow->addWidget(summaryTable_, 0);
    root->addLayout(contentRow, 1);

    // Export belongs with the tab-level actions, not with the plot selectors.
    // Keeping it in a dedicated footer makes its bottom-right placement stable.
    auto* actionRow = new QHBoxLayout;
    actionRow->setContentsMargins(0, 0, 0, 0);
    runHistoryButton_ = new QPushButton(QStringLiteral("Run History"), this);
    runHistoryButton_->setToolTip(QStringLiteral(
        "View or remove stored Tourbillon Polar runs for the active watch record."));
    actionRow->addWidget(runHistoryButton_);
    liveSetupButton_ = new QPushButton(QStringLiteral("Return to Live Setup"), this);
    liveSetupButton_->setToolTip(QStringLiteral(
        "Leave the historical result and restore the Polar setup that was active before it was opened."));
    liveSetupButton_->setVisible(false);
    actionRow->addWidget(liveSetupButton_);
    actionRow->addStretch(1);
    exportButton_ = new QPushButton(QStringLiteral("Export Image"), this);
    exportButton_->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    actionRow->addWidget(exportButton_);
    root->addLayout(actionRow);

    connect(directionCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &TourbillonPolarWidget::configurationChanged);
    connect(rotationTimeCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int)
            {
                updateRotationCountRange();
                emit configurationChanged();
            });
    connect(rotationsSpin_, qOverload<int>(&QSpinBox::valueChanged),
            this, &TourbillonPolarWidget::configurationChanged);
    connect(startPositionCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int)
            {
                emit startPositionChanged(startPosition());
                emit configurationChanged();
            });
    connect(metricCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int)
            {
                const auto metric = static_cast<TourbillonPolar::Metric>(
                    metricCombo_->currentData().toInt());
                plot_->setMetric(metric);
            });
    connect(plotModeCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int)
            {
                plot_->setPlotMode(plotMode());
                emit displayPreferenceChanged();
            });
    connect(runHistoryButton_, &QPushButton::clicked,
            this, &TourbillonPolarWidget::runHistoryRequested);
    connect(liveSetupButton_, &QPushButton::clicked,
            this, &TourbillonPolarWidget::returnToLiveSetup);
    connect(exportButton_, &QPushButton::clicked,
            this, &TourbillonPolarWidget::exportImage);
}

void TourbillonPolarWidget::populateControls()
{
    directionCombo_->addItem(QStringLiteral("CW — Clockwise"),
                             static_cast<int>(TourbillonPolar::RotationDirection::Clockwise));
    directionCombo_->addItem(QStringLiteral("CCW — Counterclockwise"),
                             static_cast<int>(TourbillonPolar::RotationDirection::CounterClockwise));

    for (const int seconds : TourbillonPolar::Model::supportedRotationTimes())
        rotationTimeCombo_->addItem(QStringLiteral("%1 seconds").arg(seconds), seconds);
    rotationTimeCombo_->setCurrentIndex(rotationTimeCombo_->findData(60));
    updateRotationCountRange();

    metricCombo_->addItem(QStringLiteral("Rate"),
                          static_cast<int>(TourbillonPolar::Metric::Rate));
    metricCombo_->addItem(QStringLiteral("Amplitude"),
                          static_cast<int>(TourbillonPolar::Metric::Amplitude));
    metricCombo_->addItem(QStringLiteral("Beat Error"),
                          static_cast<int>(TourbillonPolar::Metric::BeatError));

    plotModeCombo_->addItem(QStringLiteral("Averaged"),
                            static_cast<int>(TourbillonPolar::PlotMode::Averaged));
    plotModeCombo_->addItem(QStringLiteral("Current + History"),
                            static_cast<int>(TourbillonPolar::PlotMode::CurrentWithHistory));
    plotModeCombo_->setToolTip(QStringLiteral(
        "Averaged: mean value in each 5-degree cage-angle bin.\n"
        "Current + History: chronological unaveraged values with the previous "
        "measurements retained as a visible trail."));

    setPositionNomenclature(nomenclature_);
}

bool TourbillonPolarWidget::validateConfiguration(QString* errorMessage) const
{
    if (errorMessage)
        errorMessage->clear();

    if (!movementIsTourbillon_)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "Open a saved Watch Record with Movement Type set to Tourbillon before a Polar run can start.");
        return false;
    }

    const RunConfiguration config = runConfiguration();
    if (!TourbillonPolar::Model::isValidConfig(config.model))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The Tourbillon Polar configuration is invalid.");
        return false;
    }

    const QString position = config.startPosition.trimmed().toUpper();
    bool validPosition = false;
    for (const char* allowed : TourbillonPolar::kVerticalCardinalPositions)
    {
        if (position == QLatin1String(allowed))
        {
            validPosition = true;
            break;
        }
    }
    if (!validPosition)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "Tourbillon Polar requires a vertical cardinal start position: CU, CR, CD, or CL.");
        return false;
    }
    return true;
}

TourbillonPolarWidget::RunConfiguration TourbillonPolarWidget::runConfiguration() const
{
    RunConfiguration config;
    config.model.direction = static_cast<TourbillonPolar::RotationDirection>(
        directionCombo_->currentData().toInt());
    config.model.rotationSeconds = rotationTimeCombo_->currentData().toInt();
    config.model.rotations = rotationsSpin_->value();
    config.model.binWidthDegrees = 5.0;
    config.startPosition = startPosition();
    return config;
}

void TourbillonPolarWidget::setConfiguration(
    const RunConfiguration& configuration)
{
    const QSignalBlocker directionBlocker(directionCombo_);
    const QSignalBlocker timeBlocker(rotationTimeCombo_);
    const QSignalBlocker rotationsBlocker(rotationsSpin_);
    const QSignalBlocker positionBlocker(startPositionCombo_);

    const int directionIndex = directionCombo_->findData(
        static_cast<int>(configuration.model.direction));
    if (directionIndex >= 0)
        directionCombo_->setCurrentIndex(directionIndex);

    const int timeIndex = rotationTimeCombo_->findData(
        configuration.model.rotationSeconds);
    if (timeIndex >= 0)
        rotationTimeCombo_->setCurrentIndex(timeIndex);
    updateRotationCountRange();

    rotationsSpin_->setValue(std::clamp(configuration.model.rotations,
                                        rotationsSpin_->minimum(),
                                        rotationsSpin_->maximum()));
    const int positionIndex = startPositionCombo_->findData(
        configuration.startPosition.trimmed().toUpper());
    if (positionIndex >= 0)
        startPositionCombo_->setCurrentIndex(positionIndex);

    updateUi();
}

void TourbillonPolarWidget::updateRotationCountRange()
{
    if (!rotationTimeCombo_ || !rotationsSpin_)
        return;

    const int rotationSeconds = rotationTimeCombo_->currentData().toInt();
    const int maximum = TourbillonPolar::Model::maximumRotationsForPeriod(
        rotationSeconds);
    const int safeMaximum = std::max(
        TourbillonPolar::Model::minimumRotations(), maximum);

    // The source instrument limits Polar measuring time to one hour.  Because
    // ChronoPulse expresses measurement length as whole cage rotations, the
    // legal maximum changes with the selected cage period (e.g. 150 x 24 s,
    // but only 15 x 240 s). Clamp any prior value rather than leaving an
    // impossible configuration hidden in the spin box.
    const QSignalBlocker blocker(rotationsSpin_);
    rotationsSpin_->setRange(TourbillonPolar::Model::minimumRotations(),
                             safeMaximum);
    if (rotationsSpin_->value() > safeMaximum)
        rotationsSpin_->setValue(safeMaximum);
}

void TourbillonPolarWidget::setMovementIsTourbillon(bool enabled)
{
    movementIsTourbillon_ = enabled;
    updateUi();
}

void TourbillonPolarWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    nomenclature_ = nomenclature;
    const QString previous = startPosition();
    const QSignalBlocker blocker(startPositionCombo_);
    startPositionCombo_->clear();
    for (const char* canonical : TourbillonPolar::kVerticalCardinalPositions)
    {
        const QString position = QString::fromLatin1(canonical);
        startPositionCombo_->addItem(positionDisplayName(position), position);
    }
    int index = startPositionCombo_->findData(previous);
    if (index < 0)
        index = startPositionCombo_->findData(QStringLiteral("CU"));
    startPositionCombo_->setCurrentIndex(index);
}

void TourbillonPolarWidget::setStartPosition(const QString& canonicalPosition)
{
    const QString normalized = canonicalPosition.trimmed().toUpper();
    const int index = startPositionCombo_->findData(normalized);
    if (index < 0 || index == startPositionCombo_->currentIndex())
        return;

    {
        const QSignalBlocker blocker(startPositionCombo_);
        startPositionCombo_->setCurrentIndex(index);
    }

    // Right-rail position buttons call this programmatically. The combo signal
    // is blocked to avoid recursion, so notify persistence explicitly.
    emit configurationChanged();
}

QString TourbillonPolarWidget::startPosition() const
{
    return startPositionCombo_->currentData().toString().trimmed().toUpper();
}

TourbillonPolar::PlotMode TourbillonPolarWidget::plotMode() const
{
    return static_cast<TourbillonPolar::PlotMode>(
        plotModeCombo_->currentData().toInt());
}

void TourbillonPolarWidget::setPlotMode(TourbillonPolar::PlotMode mode)
{
    const int index = plotModeCombo_->findData(static_cast<int>(mode));
    if (index < 0 || index == plotModeCombo_->currentIndex())
        return;

    const QSignalBlocker blocker(plotModeCombo_);
    plotModeCombo_->setCurrentIndex(index);
    plot_->setPlotMode(mode);
}

void TourbillonPolarWidget::setHostRunState(bool anyRunActive,
                                            bool polarRunActive)
{
    anyRunActive_ = anyRunActive;
    polarRunActive_ = polarRunActive;
    updateUi();
}

void TourbillonPolarWidget::clearDisplayData()
{
    // A new ChronoPulse run always starts with a blank display, regardless of
    // whether the new run is Normal or Tourbillon Polar. Configuration and
    // presentation preferences are intentionally preserved.
    model_.clear();
    activeConfig_ = RunConfiguration{};
    polarRunActive_ = false;
    stoppedBeforeCompletion_ = false;
    historicalView_ = false;
    historicalRunId_ = -1;
    historicalDescription_.clear();
    havePreHistoricalConfig_ = false;
    updateSummaryTable();
    plot_->setCurrentPhase(0.0, false);
    updateUi();
}

void TourbillonPolarWidget::setRunHistoryAvailable(bool available)
{
    runHistoryAvailable_ = available;
    updateUi();
}

bool TourbillonPolarWidget::showHistoricalRun(
    const HistoricalRunView& run, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (anyRunActive_)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral(
                "A measurement is currently running. Stop it before viewing stored Tourbillon data.");
        return false;
    }
    if (run.runId <= 0 || run.history.empty())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The selected Tourbillon run contains no displayable measurements.");
        return false;
    }

    if (!historicalView_)
    {
        preHistoricalConfig_ = runConfiguration();
        havePreHistoricalConfig_ = true;
    }

    // Show the historical run using exactly the configuration that generated
    // it. The controls are disabled while the historical snapshot is visible,
    // so these values are descriptive rather than editable acquisition state.
    setConfiguration(run.configuration);
    if (!model_.loadHistorical(run.configuration.model,
                               run.referenceBph,
                               run.referenceBeatIndex,
                               run.history,
                               run.completedNormally))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The stored Tourbillon run has invalid phase or configuration data.");
        if (havePreHistoricalConfig_)
            setConfiguration(preHistoricalConfig_);
        return false;
    }

    activeConfig_ = run.configuration;
    historicalView_ = true;
    historicalRunId_ = run.runId;
    historicalDescription_ = run.description;
    polarRunActive_ = false;
    stoppedBeforeCompletion_ = !run.completedNormally;
    updateSummaryTable();
    plot_->setCurrentPhase(0.0, false);
    updateUi();
    return true;
}

void TourbillonPolarWidget::returnToLiveSetup()
{
    if (!historicalView_)
        return;

    const RunConfiguration restore = havePreHistoricalConfig_
        ? preHistoricalConfig_ : RunConfiguration{};
    model_.clear();
    historicalView_ = false;
    historicalRunId_ = -1;
    historicalDescription_.clear();
    havePreHistoricalConfig_ = false;
    activeConfig_ = RunConfiguration{};
    stoppedBeforeCompletion_ = false;
    setConfiguration(restore);
    updateSummaryTable();
    plot_->setCurrentPhase(0.0, false);
    updateUi();
}

void TourbillonPolarWidget::applyThemeColors()
{
    // Application QSS updates standard controls; the plot is custom-painted and
    // reads ChronoPulseTheme colors on every paint. Explicitly repolish/repaint
    // this subtree so a live theme switch is visible immediately.
    style()->unpolish(this);
    style()->polish(this);
    const auto children = findChildren<QWidget*>();
    for (QWidget* child : children)
    {
        child->style()->unpolish(child);
        child->style()->polish(child);
        child->update();
    }
    update();
}

bool TourbillonPolarWidget::beginRun()
{
    QString error;
    if (!validateConfiguration(&error))
        return false;

    activeConfig_ = runConfiguration();
    if (!model_.arm(activeConfig_.model))
        return false;

    historicalView_ = false;
    historicalRunId_ = -1;
    historicalDescription_.clear();
    havePreHistoricalConfig_ = false;
    stoppedBeforeCompletion_ = false;
    polarRunActive_ = true;
    updateSummaryTable();
    updateUi();
    return true;
}

bool TourbillonPolarWidget::beginPhaseAtBeatIndex(qint64 beatIndex, int bph)
{
    const bool began = model_.beginAtBeatIndex(beatIndex, bph);
    if (began)
        updateUi();
    return began;
}

TourbillonPolar::IngestStatus TourbillonPolarWidget::ingestMeasurement(
    qint64 completedBeatIndex,
    int currentBph,
    double rateSecondsPerDay,
    double beatErrorMilliseconds,
    double amplitudeDegrees)
{
    TourbillonPolar::Measurement measurement;
    measurement.valid = true;
    measurement.rateSecondsPerDay = rateSecondsPerDay;
    measurement.beatErrorMilliseconds = beatErrorMilliseconds;
    measurement.amplitudeDegrees = amplitudeDegrees;

    const TourbillonPolar::IngestStatus status = model_.ingest(
        completedBeatIndex, currentBph, measurement);
    if (status != TourbillonPolar::IngestStatus::Ignored)
    {
        updateSummaryTable();
        updateUi();
    }
    return status;
}

void TourbillonPolarWidget::finishRun(bool completedNormally)
{
    polarRunActive_ = false;
    stoppedBeforeCompletion_ =
        !completedNormally && !model_.phaseLost() && !model_.isComplete();
    updateUi();
}

bool TourbillonPolarWidget::phaseReferenceEstablished() const
{
    return model_.hasPhaseReference();
}

void TourbillonPolarWidget::updateUi()
{
    const bool configurationEnabled =
        movementIsTourbillon_ && !anyRunActive_ && !historicalView_;
    directionCombo_->setEnabled(configurationEnabled);
    rotationTimeCombo_->setEnabled(configurationEnabled);
    startPositionCombo_->setEnabled(configurationEnabled);
    rotationsSpin_->setEnabled(configurationEnabled);

    runHistoryButton_->setEnabled(runHistoryAvailable_ && !anyRunActive_);
    liveSetupButton_->setVisible(historicalView_);
    liveSetupButton_->setEnabled(historicalView_ && !anyRunActive_);

    if (historicalView_)
    {
        eligibilityLabel_->setText(QStringLiteral(
            "Historical Tourbillon Polar result — stored data is read-only."));
        runStatusLabel_->setText(
            historicalDescription_.isEmpty()
                ? QStringLiteral("Historical Tourbillon Polar result.")
                : QStringLiteral("Historical Tourbillon Polar run — %1")
                      .arg(historicalDescription_));
        progressLabel_->setText(QStringLiteral(
            "%1 • %2 • %3 s/rev • %4 rotations • %5 BPH • %6 • %7 samples")
            .arg(positionDisplayName(activeConfig_.startPosition))
            .arg(activeConfig_.model.direction == TourbillonPolar::RotationDirection::Clockwise
                     ? QStringLiteral("CW") : QStringLiteral("CCW"))
            .arg(activeConfig_.model.rotationSeconds)
            .arg(activeConfig_.model.rotations)
            .arg(model_.referenceBph())
            .arg(model_.isComplete() ? QStringLiteral("Complete")
                                     : QStringLiteral("Partial"))
            .arg(model_.sampleCount()));
        // A stored run has no live cage position.  Current + History still
        // highlights the most recent stored sample through the renderer, but
        // the separate live phase marker is deliberately hidden.
        plot_->setCurrentPhase(0.0, false);
    }
    else
    {
        if (!movementIsTourbillon_)
        {
            eligibilityLabel_->setText(QStringLiteral(
                "Tourbillon Polar is available only for an active saved Watch Record whose Movement Type is Tourbillon."));
        }
        else
        {
            eligibilityLabel_->setText(QStringLiteral(
                "Align the visible cage reference to P000, then press Run while this tab is selected."));
        }

        if (anyRunActive_ && !polarRunActive_)
        {
            runStatusLabel_->setText(QStringLiteral(
                "Normal run active — Polar acquisition is inactive."));
            progressLabel_->clear();
            plot_->setCurrentPhase(0.0, false);
        }
        else if (polarRunActive_ && !model_.hasPhaseReference())
        {
            runStatusLabel_->setText(QStringLiteral(
                "Polar armed — waiting for the first accepted beat to establish P000."));
            progressLabel_->setText(QStringLiteral(
                "%1 %2 • %3 s/rev • %4 rotations")
                .arg(positionDisplayName(activeConfig_.startPosition))
                .arg(activeConfig_.model.direction == TourbillonPolar::RotationDirection::Clockwise
                         ? QStringLiteral("CW") : QStringLiteral("CCW"))
                .arg(activeConfig_.model.rotationSeconds)
                .arg(activeConfig_.model.rotations));
            plot_->setCurrentPhase(0.0, false);
        }
        else if (model_.phaseLost())
        {
            runStatusLabel_->setText(QStringLiteral(
                "Phase lock lost — stop and restart Polar from a known P000 reference."));
            progressLabel_->clear();
            plot_->setCurrentPhase(model_.currentAngleDegrees(), true);
        }
        else if (model_.hasPhaseReference())
        {
            QString state;
            if (model_.isComplete())
                state = QStringLiteral("Polar measurement complete.");
            else if (polarRunActive_)
                state = QStringLiteral("Polar measurement running.");
            else if (stoppedBeforeCompletion_)
                state = QStringLiteral("Polar run stopped early — partial result retained.");
            else
                state = QStringLiteral("Polar result retained.");
            runStatusLabel_->setText(state);
            progressLabel_->setText(QStringLiteral(
                "%1 • %2 • %3 s/rev • Rev %4/%5 • Cage phase %6° • %7 samples")
                .arg(positionDisplayName(activeConfig_.startPosition))
                .arg(activeConfig_.model.direction == TourbillonPolar::RotationDirection::Clockwise
                         ? QStringLiteral("CW") : QStringLiteral("CCW"))
                .arg(activeConfig_.model.rotationSeconds)
                .arg(model_.currentRevolution())
                .arg(activeConfig_.model.rotations)
                .arg(model_.currentAngleDegrees(), 0, 'f', 1)
                .arg(model_.sampleCount()));
            plot_->setCurrentPhase(model_.currentAngleDegrees(), true);
        }
        else
        {
            runStatusLabel_->setText(QStringLiteral(
                "Ready — press Run on this tab to start a Polar measurement."));
            const RunConfiguration config = runConfiguration();
            progressLabel_->setText(QStringLiteral(
                "%1 • %2 • %3 s/rev • %4 rotations (%5 nominal minutes)")
                .arg(positionDisplayName(config.startPosition))
                .arg(config.model.direction == TourbillonPolar::RotationDirection::Clockwise
                         ? QStringLiteral("CW") : QStringLiteral("CCW"))
                .arg(config.model.rotationSeconds)
                .arg(config.model.rotations)
                .arg(config.model.rotationSeconds * config.model.rotations / 60.0,
                     0, 'f', 1));
            plot_->setCurrentPhase(0.0, false);
        }
    }

    plot_->update();
    exportButton_->setEnabled(model_.sampleCount() > 0);
}

void TourbillonPolarWidget::updateSummaryTable()
{
    const TourbillonPolar::Summary summary = model_.summary();
    const std::array<TourbillonPolar::CardinalResult, 6> rows{
        summary.p000, summary.p090, summary.p180,
        summary.p270, summary.xv, summary.xp
    };
    for (int row = 0; row < static_cast<int>(rows.size()); ++row)
    {
        summaryTable_->item(row, 1)->setText(
            formatAverage(rows[static_cast<std::size_t>(row)].rate, 2,
                          QStringLiteral(" s/d")));
        summaryTable_->item(row, 2)->setText(
            formatAverage(rows[static_cast<std::size_t>(row)].beatError, 2,
                          QStringLiteral(" ms")));
        summaryTable_->item(row, 3)->setText(
            formatAverage(rows[static_cast<std::size_t>(row)].amplitude, 1,
                          QStringLiteral("°")));
    }
}

void TourbillonPolarWidget::exportImage()
{
    if (model_.sampleCount() == 0)
        return;

    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Tourbillon Polar Image"),
        QStringLiteral("TourbillonPolar.png"),
        QStringLiteral("PNG Images (*.png)"));
    if (fileName.isEmpty())
        return;

    const QPixmap image = grab();
    if (!image.save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Tourbillon Polar"),
            QStringLiteral("Unable to export the Tourbillon Polar image."));
    }
}

QString TourbillonPolarWidget::positionDisplayName(
    const QString& canonicalPosition) const
{
    return WatchAnalysis::shortPositionName(canonicalPosition, nomenclature_);
}

QString TourbillonPolarWidget::formatAverage(
    const TourbillonPolar::AverageValue& value,
    int decimals,
    const QString& suffix) const
{
    if (!value.valid || !std::isfinite(value.value))
        return QStringLiteral("—");
    return QStringLiteral("%1%2")
        .arg(value.value, 0, 'f', decimals)
        .arg(suffix);
}
