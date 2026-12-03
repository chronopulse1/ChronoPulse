#ifndef POWERRESERVEWIDGET_H
#define POWERRESERVEWIDGET_H
#include "PowerReserveController.h"
#include "PowerReserveIo.h"
#include "WatchAnalysis/PositionPresentation.h"
#include <QWidget>

class QLabel;
class QPushButton;
class QDoubleSpinBox;
class QComboBox;
class QTimer;
class QCustomPlot;
class QCPItemStraightLine;
namespace WatchAnalysis
{
class TraceNavigationWidget;
}

class PowerReserveWidget final : public QWidget
{
    Q_OBJECT
  public:
    PowerReserveWidget(WatchDatabase *database, QWidget *parent = nullptr);
    ~PowerReserveWidget() override;
    void setActiveWatch(qint64 watchId, const QString &description);
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void setHostRunState(bool active);
    bool validateStart(const QString &position, QString *error) const;
    bool beginRun(const QString &position, const QString &metadata, QString *error);
    PowerReserve::Controller *controller() const { return controller_; }
    void applyThemeColors();
    void shutdown();

  signals:
    void historyChanged();

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

  private:
    void buildUi();
    void updateStatus();
    void refreshPlot();
    void acceptFrame(PowerReserve::PlotFrame frame);
    void manageHistory();
    void newTest();
    void exportImage();
    PowerReserve::Run displayedRun() const;
    void updateMarkers(const PowerReserve::Run &run);

    WatchDatabase *database_;
    PowerReserve::Io *io_;
    PowerReserve::Controller *controller_;
    qint64 watchId_ = -1;
    QString description_, databaseToken_;
    PowerReserve::Run historical_;
    bool historyDisplayed_ = false, hostActive_ = false, shutdown_ = false;
    WatchAnalysis::PositionNomenclature nomenclature_ = WatchAnalysis::PositionNomenclature::Crown;
    QLabel *recordLabel_ = nullptr, *statusLabel_ = nullptr, *detailLabel_ = nullptr;
    QLabel *upperTitle_ = nullptr;
    QDoubleSpinBox *expected_ = nullptr;
    QPushButton *historyButton_ = nullptr, *newButton_ = nullptr, *retryButton_ = nullptr;
    QComboBox *metric_ = nullptr, *range_ = nullptr;
    QCustomPlot *upper_ = nullptr, *lower_ = nullptr;
    QCPItemStraightLine *expectedUpper_ = nullptr, *expectedLower_ = nullptr;
    QCPItemStraightLine *stoppedUpper_ = nullptr, *stoppedLower_ = nullptr;
    WatchAnalysis::TraceNavigationWidget *navigation_ = nullptr;
    QTimer *refreshTimer_ = nullptr;
    // Restarted by every resize; only the final size requests a new frame.
    QTimer *resizeRefreshTimer_ = nullptr;
};
#endif
