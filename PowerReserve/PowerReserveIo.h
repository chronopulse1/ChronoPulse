#ifndef POWERRESERVEIO_H
#define POWERRESERVEIO_H
#include "PowerReserveData.h"
#include <QObject>
#include <QThread>
#include <functional>
#include <memory>

struct WatchTraceReadAccess;
namespace PowerReserve
{
struct PlotRequest
{
    QString path;
    std::shared_ptr<WatchTraceReadAccess> access;
    qint64 runId = -1, first = 0, last = 1;
    int pointBudget = 4000;
    std::vector<Point> tail;
    std::vector<Gap> gaps;
};
struct PlotFrame
{
    QVector<double> seconds, rate, amplitude, accumulated;
    QVector<bool> provisional;
    QString error;
};

// One low-priority worker owns all checkpoint writes and trend preparation.
// GUI callbacks receive bounded data only. SQL connections are local to the
// worker and protected against database import/close by WatchDatabase's lease.
class Io final : public QObject
{
  public:
    explicit Io(QObject *parent = nullptr);
    ~Io() override;
    void save(QString path, std::shared_ptr<WatchTraceReadAccess> access, Checkpoint checkpoint,
              std::function<void(QString)> completed);
    void plot(PlotRequest request, std::function<void(PlotFrame)> completed);
    void cancelPlot();
    // Shutdown barrier: finish already queued, bounded checkpoints before the
    // database or GUI objects can be destroyed. Does not spin a GUI event loop.
    QString flush();

  private:
    struct WorkerData;
    std::shared_ptr<WorkerData> data_;
    QThread thread_;
    QObject *worker_ = nullptr;
};
} // namespace PowerReserve
#endif
