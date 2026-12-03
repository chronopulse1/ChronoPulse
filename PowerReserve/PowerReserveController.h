#ifndef POWERRESERVECONTROLLER_H
#define POWERRESERVECONTROLLER_H
#include "PowerReserveData.h"
#include <QObject>
#include <memory>

class WatchDatabase;
struct WatchTraceReadAccess;
namespace PowerReserve
{
class Io;
struct AudioHealth
{
    qint64 startedSteadyMs = -1, lastPacketSteadyMs = -1, maximumPacketGapMs = 0;
};

// Owns one acquisition and its bounded unsaved batches. It has no plot or
// widget dependencies; MainWindow supplies already-qualified engine events.
class Controller final : public QObject
{
    Q_OBJECT
  public:
    Controller(WatchDatabase *database, Io *io, QObject *parent = nullptr);
    bool begin(qint64 watchId, const QString &position, qint64 expectedMs,
               const QString &metadataJson, QString *error);
    bool active() const { return isActive(run_.state) && run_.id > 0; }
    bool saving() const { return saveInFlight_ || dirty_; }
    const Run &run() const { return run_; }
    const QString &saveError() const { return saveError_; }
    void acceptedBeat(qint64 sourceMilliseconds, double periodMilliseconds);
    void measurement(qint64 completedBeatIndex, qint64 sourceMilliseconds, double rate,
                     double amplitude, bool provisional = false);
    void invalidateMeasurement();
    // Reset only qualification/window bookkeeping, never the run/source clock.
    void nominalBphChanged();
    void audioAdvanced(qint64 sourceMilliseconds);
    void tick(const AudioHealth &health);
    void finish(bool interrupted, const QString &reason);
    void interrupt(const QString &reason);
    void retrySave();
    // Called while WatchDatabase and Io are still alive, including on exit.
    QString shutdown();
    std::vector<Point> uncommittedPoints() const;
    std::vector<Gap> uncommittedGaps() const;
    static qint64 steadyMilliseconds();

  signals:
    void changed();
    void stopRequested();
    void persistenceFailed(const QString &error);

  private:
    void synchronize();
    void collectTrend();
    void checkpoint();
    WatchDatabase *database_;
    Io *io_;
    Model model_;
    Run run_;
    QString databasePath_, saveError_;
    std::shared_ptr<WatchTraceReadAccess> access_;
    qint64 startSteadyMs_ = 0, sourceOffsetMs_ = -1, lastCheckpointMs_ = 0;
    qint64 lastCompletedBeat_ = -1, lastNotificationMs_ = 0;
    bool saveInFlight_ = false, dirty_ = false, shuttingDown_ = false;
    Checkpoint inFlight_;
    std::vector<Point> pendingPoints_;
    std::vector<Gap> pendingGaps_;
};
} // namespace PowerReserve
#endif
