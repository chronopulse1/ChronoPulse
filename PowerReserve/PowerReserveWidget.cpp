#include "PowerReserveWidget.h"
#include "WatchAnalysis/StyledTrace.h"
#include "WatchRecords/WatchDatabase.h"
#include "WatchAnalysis/WatchAnalysisCommon.h"
#include "WatchAnalysis/TraceNavigationWidget.h"
#include "Theme/ChronoPulseThemeColors.h"
#include "qcustomplot.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFrame>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace
{
constexpr int livePlotRefreshIntervalMilliseconds = 2000;
constexpr int resizeRefreshDelayMilliseconds = 150;
constexpr double minimumPlotExtentSeconds = 60.0;

class HoursTicker final : public QCPAxisTicker
{
  protected:
    double getTickStep(const QCPRange &range) override
    {
        return QCPAxisTicker::getTickStep(QCPRange(range.lower / 3600.0, range.upper / 3600.0)) *
               3600.0;
    }
    int getSubTickCount(double step) override
    {
        return QCPAxisTicker::getSubTickCount(step / 3600.0);
    }
    QString getTickLabel(double tick, const QLocale &locale, QChar, int) override
    {
        return locale.toString(tick / 3600.0, 'g', 5);
    }
};
QFrame *panel(QWidget *parent)
{
    auto *result = new QFrame(parent);
    result->setObjectName(QStringLiteral("WatchAnalysisPanel"));
    result->setFrameShape(QFrame::StyledPanel);
    return result;
}
QCPItemStraightLine *marker(QCustomPlot *plot)
{
    auto *line = new QCPItemStraightLine(plot);
    line->point1->setCoords(0, 0);
    line->point2->setCoords(0, 1);
    line->setVisible(false);
    return line;
}
void scaleValues(QCustomPlot *plot, const QVector<double> &values)
{
    double low = 0, high = 0;
    bool found = false;
    for (double value : values)
    {
        if (!std::isfinite(value))
            continue;
        if (!found)
            low = high = value;
        else
        {
            low = qMin(low, value);
            high = qMax(high, value);
        }
        found = true;
    }
    const double margin = qMax(1.0, (high - low) * 0.1);
    plot->yAxis->setRange(low - margin, high + margin);
}
} // namespace
PowerReserveWidget::PowerReserveWidget(WatchDatabase *database, QWidget *parent)
    : QWidget(parent), database_(database), io_(new PowerReserve::Io(this)),
      controller_(new PowerReserve::Controller(database, io_, this))
{
    setObjectName(QStringLiteral("PowerReserveTab"));
    buildUi();
    connect(controller_, &PowerReserve::Controller::changed, this,
            &PowerReserveWidget::updateStatus);
    connect(
        controller_, &PowerReserve::Controller::persistenceFailed, this,
        [this](const QString &error)
        {
            if (!shutdown_)
                QMessageBox::warning(
                    this, QStringLiteral("Power Reserve Save Failed"),
                    error + QStringLiteral(
                                "\n\nThe run was stopped. Saved checkpoints remain available. "
                                "Use Retry Save to preserve the remaining in-memory readings."));
        },
        Qt::QueuedConnection);
    refreshTimer_ = new QTimer(this);
    refreshTimer_->setInterval(livePlotRefreshIntervalMilliseconds);
    connect(refreshTimer_, &QTimer::timeout, this,
            [this]
            {
                if (isVisible() && controller_->active())
                    refreshPlot();
            });
    resizeRefreshTimer_ = new QTimer(this);
    resizeRefreshTimer_->setObjectName(QStringLiteral("PowerReserveResizeRefreshTimer"));
    resizeRefreshTimer_->setSingleShot(true);
    // Do not expire before the final resize has had the full quiet interval.
    resizeRefreshTimer_->setTimerType(Qt::PreciseTimer);
    resizeRefreshTimer_->setInterval(resizeRefreshDelayMilliseconds);
    connect(resizeRefreshTimer_, &QTimer::timeout, this, &PowerReserveWidget::refreshPlot);
    updateStatus();
}
PowerReserveWidget::~PowerReserveWidget()
{
    shutdown();
    // Finish worker callbacks while the controller and watch database still
    // exist; QObject child order must not decide persistence lifetime.
    delete io_;
    io_ = nullptr;
}
void PowerReserveWidget::shutdown()
{
    if (shutdown_)
        return;
    shutdown_ = true;
    if (refreshTimer_)
        refreshTimer_->stop();
    if (resizeRefreshTimer_)
        resizeRefreshTimer_->stop();
    const auto error = controller_->shutdown();
    if (!error.isEmpty())
        qCritical() << "Power Reserve final checkpoint failed:" << error;
}
void PowerReserveWidget::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);
    auto *controlsPanel = panel(this);
    auto *controls = new QHBoxLayout(controlsPanel);
    controls->setContentsMargins(10, 5, 10, 5);
    recordLabel_ = new QLabel(controlsPanel);
    recordLabel_->setObjectName(QStringLiteral("WatchAnalysisActiveRecord"));
    recordLabel_->setWordWrap(true);
    controls->addWidget(recordLabel_, 1);
    controls->addWidget(new QLabel(QStringLiteral("Expected reserve"), controlsPanel));
    expected_ = new QDoubleSpinBox(controlsPanel);
    expected_->setObjectName(QStringLiteral("PowerReserveExpectedHours"));
    expected_->setRange(0.02, 1000.0);
    expected_->setDecimals(2);
    expected_->setSuffix(QStringLiteral(" h"));
    expected_->setKeyboardTracking(false);
    bool ok = false;
    const double previous = database_
                                ->applicationSetting(QStringLiteral("power_reserve/expected_hours"),
                                                     QStringLiteral("70"))
                                .toDouble(&ok);
    expected_->setValue(ok ? previous : 70.0);
    expected_->setToolTip(QStringLiteral("Comparison marker only. The run continues beyond this "
                                         "duration until beats stop or you stop it."));
    controls->addWidget(expected_);
    newButton_ = new QPushButton(QStringLiteral("New Test"), controlsPanel);
    historyButton_ = new QPushButton(QStringLiteral("Test History"), controlsPanel);
    controls->addWidget(newButton_);
    controls->addWidget(historyButton_);
    root->addWidget(controlsPanel);
    statusLabel_ = new QLabel(this);
    statusLabel_->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    statusLabel_->setWordWrap(true);
    root->addWidget(statusLabel_);
    auto *plotControls = new QHBoxLayout;
    metric_ = new QComboBox(this);
    metric_->addItem(QStringLiteral("Rate (s/day)"));
    metric_->addItem(QStringLiteral("Estimated accumulated gain/loss (s)"));
    plotControls->addWidget(metric_);
    plotControls->addStretch();
    plotControls->addWidget(new QLabel(QStringLiteral("Time Range"), this));
    range_ = new QComboBox(this);
    range_->addItem(QStringLiteral("Full Run"), 0);
    range_->addItem(QStringLiteral("15 minutes"), 900);
    range_->addItem(QStringLiteral("1 hour"), 3600);
    range_->addItem(QStringLiteral("6 hours"), 21600);
    range_->addItem(QStringLiteral("12 hours"), 43200);
    range_->addItem(QStringLiteral("24 hours"), 86400);
    plotControls->addWidget(range_);
    retryButton_ = new QPushButton(QStringLiteral("Retry Save"), this);
    retryButton_->hide();
    plotControls->addWidget(retryButton_);
    auto *exportButton = new QPushButton(QStringLiteral("Export Image"), this);
    exportButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    plotControls->addWidget(exportButton);
    root->addLayout(plotControls);
    root->addWidget(new QLabel(WatchAnalysis::traceStyleLegend(), this));
    const auto addPlot = [&](const QString &title, QCustomPlot *&plot)
    {
        auto *plotPanel = panel(this);
        auto *layout = new QVBoxLayout(plotPanel);
        layout->setContentsMargins(8, 5, 8, 6);
        layout->setSpacing(2);
        auto *label = new QLabel(title, plotPanel);
        label->setObjectName(QStringLiteral("WatchAnalysisPlotTitle"));
        layout->addWidget(label);
        plot = new QCustomPlot(plotPanel);
        WatchAnalysis::configureTracePlot(plot, title);
        plot->xAxis->setTicker(QSharedPointer<QCPAxisTicker>(new HoursTicker));
        plot->addGraph()->setAdaptiveSampling(false);
        WatchAnalysis::configureProvisionalGraph(plot->addGraph(), ChronoPulsePlotColors::Cyan);
        WatchAnalysis::configureProvisionalMarkers(plot->addGraph(), ChronoPulsePlotColors::Cyan);
        layout->addWidget(plot, 1);
        root->addWidget(plotPanel, 1);
        return label;
    };
    upperTitle_ = addPlot(QStringLiteral("Rate (s/day)"), upper_);
    addPlot(QStringLiteral("Amplitude (°)"), lower_);
    // A common margin group keeps equal timestamps vertically aligned even
    // when rate and amplitude need different widths for their tick labels.
    auto *margins = new QCPMarginGroup(upper_);
    upper_->axisRect()->setMarginGroup(QCP::msLeft | QCP::msRight, margins);
    lower_->axisRect()->setMarginGroup(QCP::msLeft | QCP::msRight, margins);
    const auto prepareBothAxes = [this]
    {
        // Separate QCustomPlot widgets prepare their ticks independently.
        // Prepare both before either measures the common margin, otherwise
        // the first frame can use the other plot's previous tick-label width.
        upper_->axisRect()->update(QCPLayoutElement::upPreparation);
        lower_->axisRect()->update(QCPLayoutElement::upPreparation);
    };
    connect(upper_, &QCustomPlot::beforeReplot, this, prepareBothAxes);
    connect(lower_, &QCustomPlot::beforeReplot, this, prepareBothAxes);
    expectedUpper_ = marker(upper_);
    expectedLower_ = marker(lower_);
    stoppedUpper_ = marker(upper_);
    stoppedLower_ = marker(lower_);
    navigation_ =
        new WatchAnalysis::TraceNavigationWidget({upper_, lower_}, [this] { refreshPlot(); }, this);
    navigation_->setXAxisLabel(QStringLiteral("Elapsed time since Start (hours)"));
    navigation_->setViewInvalidated([this] { io_->cancelPlot(); });
    root->addWidget(navigation_);
    detailLabel_ = new QLabel(this);
    detailLabel_->setWordWrap(true);
    detailLabel_->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    root->addWidget(detailLabel_);
    connect(metric_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this]
            {
                const QString title = metric_->currentIndex() == 1
                                          ? QStringLiteral("Estimated accumulated gain/loss (s)")
                                          : QStringLiteral("Rate (s/day)");
                upperTitle_->setText(title);
                upper_->yAxis->setLabel(title);
                refreshPlot();
            });
    connect(range_, qOverload<int>(&QComboBox::activated), this,
            [this] { navigation_->selectDuration(range_->currentData().toInt()); });
    connect(newButton_, &QPushButton::clicked, this, &PowerReserveWidget::newTest);
    connect(historyButton_, &QPushButton::clicked, this, &PowerReserveWidget::manageHistory);
    connect(retryButton_, &QPushButton::clicked, controller_, &PowerReserve::Controller::retrySave);
    connect(exportButton, &QPushButton::clicked, this, &PowerReserveWidget::exportImage);
    applyThemeColors();
}
PowerReserve::Run PowerReserveWidget::displayedRun() const
{
    if (historyDisplayed_)
        return historical_.watchId == watchId_ ? historical_ : PowerReserve::Run{};
    if (controller_->run().watchId == watchId_)
        return controller_->run();
    return {};
}
void PowerReserveWidget::setActiveWatch(qint64 id, const QString &description)
{
    if (controller_->active())
        return;
    const auto access = database_->traceReadAccess();
    const auto token = access ? access->token : QString();
    const bool changed = id != watchId_ || token != databaseToken_;
    databaseToken_ = token;
    watchId_ = id;
    description_ = description;
    if (changed)
    {
        io_->cancelPlot();
        historical_ = {};
        historyDisplayed_ = true;
        for (int i = 0; i < upper_->graphCount(); ++i) upper_->graph(i)->data()->clear();
        for (int i = 0; i < lower_->graphCount(); ++i) lower_->graph(i)->data()->clear();
        navigation_->reset();
    }
    updateStatus();
}
void PowerReserveWidget::setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature)
{
    nomenclature_ = nomenclature;
    updateStatus();
}
void PowerReserveWidget::setHostRunState(bool active)
{
    hostActive_ = active;
    updateStatus();
    if (!active && isVisible())
        refreshPlot();
}
bool PowerReserveWidget::validateStart(const QString &position, QString *error) const
{
    QString reason;
    if (watchId_ <= 0 || position.isEmpty())
        reason = QStringLiteral(
            "Select a saved Watch Record and its physical position before starting Power Reserve.");
    else if (controller_->saving() || !controller_->saveError().isEmpty())
        reason = QStringLiteral("Finish saving the previous Power Reserve run first.");
    else if (displayedRun().id > 0)
        reason = QStringLiteral("Choose New Test before starting another Power Reserve run.");
    if (error)
        *error = reason;
    return reason.isEmpty();
}
bool PowerReserveWidget::beginRun(const QString &position, const QString &metadata, QString *error)
{
    if (!validateStart(position, error))
        return false;
    if (!controller_->begin(watchId_, position, qRound64(expected_->value() * 3600000.0), metadata,
                            error))
        return false;
    historyDisplayed_ = false;
    database_->setApplicationSetting(QStringLiteral("power_reserve/expected_hours"),
                                     QString::number(expected_->value()));
    navigation_->reset();
    navigation_->selectDuration(range_->currentData().toInt());
    updateStatus();
    refreshPlot();
    return true;
}
void PowerReserveWidget::newTest()
{
    if (hostActive_ || controller_->active() || controller_->saving())
        return;
    io_->cancelPlot();
    // An empty historical view means new setup, distinct from the controller's
    // retained completed run. Nothing is deleted until Delete in Test History.
    historical_ = {};
    historyDisplayed_ = true;
    for (int i = 0; i < upper_->graphCount(); ++i) upper_->graph(i)->data()->clear();
    for (int i = 0; i < lower_->graphCount(); ++i) lower_->graph(i)->data()->clear();
    navigation_->reset();
    updateStatus();
    WatchAnalysis::replotWhenReady(upper_);
    WatchAnalysis::replotWhenReady(lower_);
}
void PowerReserveWidget::updateStatus()
{
    recordLabel_->setText(description_.isEmpty() ? QStringLiteral("Select a saved Watch Record")
                                                 : description_);
    const auto run = displayedRun();
    const bool locked = hostActive_ || controller_->active() || controller_->saving();
    expected_->setEnabled(!locked && run.id <= 0);
    newButton_->setEnabled(!locked);
    historyButton_->setEnabled(!locked && watchId_ > 0);
    retryButton_->setVisible(!controller_->saveError().isEmpty());
    retryButton_->setEnabled(!controller_->saving() || !controller_->saveError().isEmpty());
    if (run.id <= 0)
    {
        statusLabel_->setText(QStringLiteral(
            "Fully wind the watch, select its position and press Run in LIVE mode. "
            "The clock starts immediately. Stop confirmation: 3 minutes without credible beats."));
        detailLabel_->setText(QStringLiteral(
            "Expected reserve is a comparison marker. The watch remains in one position. "
            "Noise that hides beats for three minutes can end the test early."));
    }
    else
    {
        QString text = PowerReserve::stateText(run.state) + QStringLiteral(" • ") +
                       WatchAnalysis::displayNameForPosition(run.position, nomenclature_);
        text += QStringLiteral(" • Elapsed %1")
                    .arg(PowerReserve::durationText(run.elapsedMilliseconds));
        if (run.state == PowerReserve::State::NoBeats)
            text += QStringLiteral(" • Confirmation remaining %1")
                        .arg(PowerReserve::durationText(qMax<qint64>(
                            0, PowerReserve::confirmationMilliseconds -
                                   (run.observedMilliseconds - run.lastBeatMilliseconds))));
        if (run.state == PowerReserve::State::Completed)
        {
            const double difference =
                (run.lastBeatMilliseconds - run.expectedMilliseconds) / 3600000.0;
            const QString signedDifference = (difference >= 0 ? QStringLiteral("+") : QString()) +
                                             QString::number(difference, 'f', 2);
            text += QStringLiteral(" • Detected reserve %1 • %2 h versus expected")
                        .arg(PowerReserve::durationText(run.lastBeatMilliseconds))
                        .arg(signedDifference);
        }
        if (!controller_->saveError().isEmpty())
            text += QStringLiteral(" • SAVE FAILED — Retry Save");
        else if (controller_->saving() && !controller_->active())
            text += QStringLiteral(" • Saving…");
        statusLabel_->setText(text);
        statusLabel_->setToolTip(run.reason);
        detailLabel_->setText(
            QStringLiteral(
                "Orange: expected %1 h • Red: detected stopping time • "
                "Estimated gain/loss: + gains, − loses; measured intervals only (%2 covered). "
                "Missing readings remain gaps. %3")
                .arg(run.expectedMilliseconds / 3600000.0, 0, 'f', 2)
                .arg(PowerReserve::durationText(run.coveredMilliseconds), run.reason));
    }
    updateMarkers(run);
}
void PowerReserveWidget::updateMarkers(const PowerReserve::Run &run)
{
    for (auto *line : {expectedUpper_, expectedLower_})
    {
        line->setVisible(run.id > 0);
        line->point1->setCoords(run.expectedMilliseconds / 1000.0, 0);
        line->point2->setCoords(run.expectedMilliseconds / 1000.0, 1);
    }
    for (auto *line : {stoppedUpper_, stoppedLower_})
    {
        line->setVisible(run.id > 0 && run.state == PowerReserve::State::Completed);
        line->point1->setCoords(run.lastBeatMilliseconds / 1000.0, 0);
        line->point2->setCoords(run.lastBeatMilliseconds / 1000.0, 1);
    }
}
void PowerReserveWidget::refreshPlot()
{
    if (!isVisible() || shutdown_)
        return;
    // Periodic or control-triggered requests during a resize share its pending
    // refresh. The single-shot timer is inactive when its timeout calls here.
    if (resizeRefreshTimer_ && resizeRefreshTimer_->isActive())
        return;
    const auto run = displayedRun();
    if (run.id <= 0)
        return;
    double extent = qMax(minimumPlotExtentSeconds, run.elapsedMilliseconds / 1000.0);
    if (!PowerReserve::isActive(run.state))
        extent *= 1.03;
    navigation_->setExtent(extent);
    const auto &view = navigation_->viewport();
    PowerReserve::PlotRequest request;
    request.path = database_->databaseFilePath();
    request.access = database_->traceReadAccess();
    request.runId = run.id;
    request.first = qRound64(view.lower() * 1000.0);
    request.last = qRound64(view.upper() * 1000.0);
    request.pointBudget = qBound(800, upper_->width() * 3, 8000);
    if (!historyDisplayed_)
    {
        request.tail = controller_->uncommittedPoints();
        request.gaps = controller_->uncommittedGaps();
    }
    io_->plot(std::move(request),
              [this](PowerReserve::PlotFrame frame) { acceptFrame(std::move(frame)); });
}
void PowerReserveWidget::acceptFrame(PowerReserve::PlotFrame frame)
{
    if (!frame.error.isEmpty())
    {
        statusLabel_->setText(
            QStringLiteral("Unable to load Power Reserve graph: %1").arg(frame.error));
        return;
    }
    const bool accumulated = metric_->currentIndex() == 1;
    const auto &values = accumulated ? frame.accumulated : frame.rate;
    upper_->yAxis->setLabel(accumulated ? QStringLiteral("Estimated gain/loss (s)")
                                        : QStringLiteral("Rate (s/day)"));
    WatchAnalysis::setStyledTrace(upper_->graph(0), upper_->graph(1), frame.seconds, values, frame.provisional, upper_->graph(2));
    WatchAnalysis::setStyledTrace(lower_->graph(0), lower_->graph(1), frame.seconds, frame.amplitude, frame.provisional, lower_->graph(2));
    scaleValues(upper_, values);
    scaleValues(lower_, frame.amplitude);
    WatchAnalysis::replotWhenReady(upper_);
    WatchAnalysis::replotWhenReady(lower_);
}
void PowerReserveWidget::applyThemeColors()
{
    auto colors = palette();
    colors.setColor(QPalette::Window, ChronoPulsePlotColors::WindowBg);
    setPalette(colors);
    setAutoFillBackground(true);
    WatchAnalysis::configureTracePlot(upper_, QStringLiteral("Rate (s/day)"));
    WatchAnalysis::configureTracePlot(lower_, QStringLiteral("Amplitude (°)"));
    upper_->xAxis->setTicker(QSharedPointer<QCPAxisTicker>(new HoursTicker));
    lower_->xAxis->setTicker(QSharedPointer<QCPAxisTicker>(new HoursTicker));
    upper_->graph(0)->setPen(QPen(ChronoPulsePlotColors::Cyan, 2));
    lower_->graph(0)->setPen(QPen(ChronoPulsePlotColors::Green, 2));
    WatchAnalysis::configureProvisionalGraph(upper_->graph(1), ChronoPulsePlotColors::Cyan);
    WatchAnalysis::configureProvisionalGraph(lower_->graph(1), ChronoPulsePlotColors::Green);
    WatchAnalysis::configureProvisionalMarkers(upper_->graph(2), ChronoPulsePlotColors::Cyan);
    WatchAnalysis::configureProvisionalMarkers(lower_->graph(2), ChronoPulsePlotColors::Green);
    for (auto *line : {expectedUpper_, expectedLower_})
        line->setPen(QPen(ChronoPulsePlotColors::Amber, 1.5, Qt::DashLine));
    for (auto *line : {stoppedUpper_, stoppedLower_})
        line->setPen(QPen(ChronoPulsePlotColors::Red, 1.5));
    if (navigation_)
        navigation_->setXAxisLabel(QStringLiteral("Elapsed time since Start (hours)"));
    refreshPlot();
}
void PowerReserveWidget::manageHistory()
{
    if (hostActive_ || controller_->active() || controller_->saving() || watchId_ <= 0)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Power Reserve Test History"));
    dialog.resize(970, 430);
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(6);
    table->setHorizontalHeaderLabels(
        {QStringLiteral("Started"), QStringLiteral("Position"), QStringLiteral("Expected (h)"),
         QStringLiteral("Observed to last beat"), QStringLiteral("Status"),
         QStringLiteral("Elapsed (h:mm:ss)")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);
    layout->addWidget(new QLabel(
        QStringLiteral("Only 'Stopped watch detected' confirms a stopping time. "
                       "Stopped or interrupted runs remain available as partial observations."),
        &dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *view = buttons->addButton(QStringLiteral("View"), QDialogButtonBox::ActionRole);
    auto *remove = buttons->addButton(QStringLiteral("Delete"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    QVector<PowerReserve::Run> runs;
    const auto reload = [&]
    {
        QString error;
        runs = database_->powerReserveRuns(watchId_, &error);
        table->setRowCount(runs.size());
        for (int row = 0; row < runs.size(); ++row)
        {
            const auto &r = runs[row];
            const QStringList fields{
                r.startedUtc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")),
                WatchAnalysis::shortPositionName(r.position, nomenclature_),
                QString::number(r.expectedMilliseconds / 3600000.0, 'f', 2),
                PowerReserve::durationText(r.lastBeatMilliseconds),
                PowerReserve::stateText(r.state),
                PowerReserve::durationText(r.elapsedMilliseconds)};
            for (int column = 0; column < fields.size(); ++column)
            {
                auto *item = new QTableWidgetItem(fields[column]);
                item->setToolTip(r.reason);
                table->setItem(row, column, item);
            }
        }
        if (!error.isEmpty())
            QMessageBox::warning(&dialog, QStringLiteral("Unable to Load History"), error);
        if (!runs.isEmpty())
            table->selectRow(0);
        view->setEnabled(!runs.isEmpty());
        remove->setEnabled(!runs.isEmpty());
    };
    const auto display = [&]
    {
        const int row = table->currentRow();
        if (row < 0 || row >= runs.size())
            return;
        io_->cancelPlot();
        historical_ = runs[row];
        historyDisplayed_ = true;
        expected_->setValue(historical_.expectedMilliseconds / 3600000.0);
        navigation_->reset();
        updateStatus();
        refreshPlot();
        dialog.accept();
    };
    connect(view, &QPushButton::clicked, &dialog, display);
    connect(table, &QTableWidget::cellDoubleClicked, &dialog, [&](int, int) { display(); });
    connect(
        remove, &QPushButton::clicked, &dialog,
        [&]
        {
            const int row = table->currentRow();
            if (row < 0 || row >= runs.size())
                return;
            if (QMessageBox::question(
                    &dialog, QStringLiteral("Delete Power Reserve Test"),
                    QStringLiteral(
                        "Delete this test and its trend readings? The Watch Record remains.")) !=
                QMessageBox::Yes)
                return;
            io_->cancelPlot();
            QString error;
            if (!database_->deletePowerReserveRun(watchId_, runs[row].id, &error))
                QMessageBox::warning(&dialog, QStringLiteral("Unable to Delete Test"), error);
            else
            {
                if (displayedRun().id == runs[row].id)
                    newTest();
                emit historyChanged();
            }
            reload();
        });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    reload();
    dialog.exec();
}
void PowerReserveWidget::exportImage()
{
    const auto path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Power Reserve Image"),
        QStringLiteral("ChronoPulse_Power_Reserve.png"), QStringLiteral("PNG Images (*.png)"));
    if (!path.isEmpty() && !grab().save(path, "PNG"))
        QMessageBox::warning(this, QStringLiteral("Export Failed"),
                             QStringLiteral("Unable to save the image."));
}
void PowerReserveWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (shutdown_)
        return;
    resizeRefreshTimer_->stop();
    refreshTimer_->start();
    QTimer::singleShot(0, this,
                       [this]
                       {
                           updateStatus();
                           refreshPlot();
                       });
}
void PowerReserveWidget::hideEvent(QHideEvent *event)
{
    refreshTimer_->stop();
    resizeRefreshTimer_->stop();
    io_->cancelPlot();
    QWidget::hideEvent(event);
}
void PowerReserveWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (resizeRefreshTimer_ && isVisible() && !shutdown_)
    {
        io_->cancelPlot();
        // start() restarts the same timer, replacing the previous deadline
        // instead of accumulating independent delayed callbacks during a drag.
        resizeRefreshTimer_->start();
    }
}
