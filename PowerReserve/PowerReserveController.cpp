#include "PowerReserveController.h"
#include "PowerReserveIo.h"
#include "WatchRecords/WatchDatabase.h"
#include <QPointer>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace PowerReserve
{
namespace
{
// Distinct policies keep independent names even when their current values
// match. Changing checkpoint frequency must not change interruption handling.
constexpr qint64 clockDiscontinuityToleranceMilliseconds = 5000;
constexpr qint64 audioPacketTimeoutMilliseconds = 5000;
constexpr qint64 audioStartupTimeoutMilliseconds = 10000;
constexpr qint64 checkpointIntervalMilliseconds = 5000;
constexpr qint64 statusUpdateIntervalMilliseconds = 250;
} // namespace

qint64 Controller::steadyMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
Controller::Controller(WatchDatabase *database, Io *io, QObject *parent)
    : QObject(parent), database_(database), io_(io)
{
}

bool Controller::begin(qint64 watchId, const QString &position, qint64 expectedMs,
                       const QString &metadataJson, QString *error)
{
    if (active() || saving() || !saveError_.isEmpty())
    {
        if (error)
            *error = QStringLiteral("Finish saving the previous Power Reserve run first.");
        return false;
    }
    Run next;
    next.watchId = watchId;
    next.position = position;
    next.expectedMilliseconds = expectedMs;
    next.metadataJson = metadataJson;
    next.startedUtc = QDateTime::currentDateTimeUtc();
    next.updatedUtc = next.startedUtc;
    // The Start origin precedes persistence/audio setup: device opening and
    // integration warmup are part of the watch's elapsed running time.
    const auto start = steadyMilliseconds();
    next.id = database_->createPowerReserveRun(next, error);
    if (next.id <= 0)
        return false;
    io_->cancelPlot();
    run_ = next;
    model_ = Model{};
    startSteadyMs_ = start;
    sourceOffsetMs_ = -1;
    lastCheckpointMs_ = lastNotificationMs_ = 0;
    lastCompletedBeat_ = -1;
    pendingPoints_.clear();
    pendingGaps_.clear();
    inFlight_ = Checkpoint{};
    dirty_ = true;
    databasePath_ = database_->databaseFilePath();
    access_ = database_->traceReadAccess();
    emit changed();
    return true;
}
void Controller::acceptedBeat(qint64 ms, double period)
{
    if (active() && sourceOffsetMs_ >= 0)
        model_.acceptedBeat(sourceOffsetMs_ + ms, period);
}
void Controller::measurement(qint64 beat, qint64 ms, double rate, double amplitude, bool provisional)
{
    if (!active() || sourceOffsetMs_ < 0 || beat < 0 || beat == lastCompletedBeat_)
        return;
    lastCompletedBeat_ = beat;
    model_.measurement(sourceOffsetMs_ + ms, rate, amplitude, provisional);
}
void Controller::invalidateMeasurement()
{
    if (active())
        model_.invalidateMeasurement();
}
void Controller::nominalBphChanged()
{
    if (!active())
        return;
    model_.nominalBphChanged();
    // Analytics beat indices restart with the new fit. Its first completed
    // measurement may reuse the previous window's index and must be admitted.
    lastCompletedBeat_ = -1;
}
void Controller::audioAdvanced(qint64 ms)
{
    if (!active() || sourceOffsetMs_ < 0)
        return;
    model_.audioAdvanced(sourceOffsetMs_ + ms);
    if (model_.state() == State::Completed)
    {
        finish(false, QStringLiteral("No credible beats were detected for three minutes. "
                                     "Duration ends at the last credible beat; masking noise can "
                                     "cause an early result."));
        emit stopRequested();
    }
}
void Controller::synchronize()
{
    run_.state = model_.state();
    run_.elapsedMilliseconds =
        std::max<qint64>(model_.observed(), steadyMilliseconds() - startSteadyMs_);
    run_.lastBeatMilliseconds = model_.lastBeat();
    run_.observedMilliseconds = model_.observed();
    run_.coveredMilliseconds = model_.covered();
    run_.accumulatedSeconds = model_.accumulatedSeconds();
    run_.gapCount = model_.gapCount();
    run_.gapMilliseconds = model_.gapMilliseconds();
    run_.updatedUtc = QDateTime::currentDateTimeUtc();
    dirty_ = true;
}
void Controller::collectTrend()
{
    auto points = model_.takePoints();
    auto gaps = model_.takeGaps();
    const auto displayGaps = model_.takeDisplayGaps();
    gaps.insert(gaps.end(), displayGaps.begin(), displayGaps.end());
    pendingPoints_.insert(pendingPoints_.end(), points.begin(), points.end());
    pendingGaps_.insert(pendingGaps_.end(), gaps.begin(), gaps.end());
}
void Controller::tick(const AudioHealth &health)
{
    if (!active())
        return;
    const qint64 now = steadyMilliseconds(), elapsed = now - startSteadyMs_;
    // A wall/steady disagreement catches forced sleep on platforms whose
    // steady clock pauses in suspend. A large wall-clock correction is also
    // treated as interruption rather than certifying an uncertain duration.
    if (std::abs(run_.startedUtc.msecsTo(QDateTime::currentDateTimeUtc()) - elapsed) >
        clockDiscontinuityToleranceMilliseconds)
    {
        interrupt(QStringLiteral(
            "System suspend or a large system-clock change interrupted observation."));
        return;
    }
    if (health.startedSteadyMs >= startSteadyMs_ && sourceOffsetMs_ < 0)
        sourceOffsetMs_ = health.startedSteadyMs - startSteadyMs_;
    if (health.maximumPacketGapMs > audioPacketTimeoutMilliseconds)
    {
        interrupt(QStringLiteral(
            "Audio packet delivery gap reached %1 ms (limit %2 ms). Watch stopping time was not confirmed.")
            .arg(health.maximumPacketGapMs).arg(audioPacketTimeoutMilliseconds));
        return;
    }
    if (health.lastPacketSteadyMs >= 0 && now - health.lastPacketSteadyMs > audioPacketTimeoutMilliseconds)
    {
        interrupt(QStringLiteral(
            "No audio packet was delivered for %1 ms (limit %2 ms). Watch stopping time was not confirmed.")
            .arg(now - health.lastPacketSteadyMs).arg(audioPacketTimeoutMilliseconds));
        return;
    }
    if (health.lastPacketSteadyMs < 0 && elapsed > audioStartupTimeoutMilliseconds)
    {
        interrupt(QStringLiteral(
            "Audio startup timed out without delivered samples (limit %1 ms). Watch stopping time was not confirmed.")
            .arg(audioStartupTimeoutMilliseconds));
        return;
    }
    synchronize();
    collectTrend();
    if (pendingPoints_.size() > 1024)
    {
        interrupt(QStringLiteral("Power Reserve storage could not keep up with acquisition."));
        return;
    }
    if (elapsed - lastCheckpointMs_ >= checkpointIntervalMilliseconds && !saveInFlight_ &&
        saveError_.isEmpty())
    {
        lastCheckpointMs_ = elapsed;
        checkpoint();
    }
    if (elapsed - lastNotificationMs_ >= statusUpdateIntervalMilliseconds)
    {
        lastNotificationMs_ = elapsed;
        emit changed();
    }
}
void Controller::finish(bool interrupted, const QString &reason)
{
    if (!active())
        return;
    model_.stop(interrupted);
    synchronize();
    collectTrend();
    run_.endedUtc = run_.updatedUtc;
    run_.reason = reason;
    if (!saveInFlight_ && saveError_.isEmpty())
        checkpoint();
    emit changed();
}
void Controller::interrupt(const QString &reason)
{
    if (!active())
        return;
    finish(true, reason);
    emit stopRequested();
}
void Controller::checkpoint()
{
    if (saveInFlight_ || !dirty_ || shuttingDown_)
        return;
    inFlight_ = {run_, std::move(pendingPoints_), std::move(pendingGaps_)};
    pendingPoints_.clear();
    pendingGaps_.clear();
    saveInFlight_ = true;
    dirty_ = false;
    io_->save(databasePath_, access_, inFlight_,
              [this, guard = QPointer<Controller>(this)](QString error)
              {
                  if (!guard)
                      return;
                  saveInFlight_ = false;
                  if (shuttingDown_)
                      return;
                  if (!error.isEmpty())
                  {
                      // Keep the failed batch bounded and retryable. Its transaction
                      // was atomic, so retry cannot duplicate or partially replace data.
                      pendingPoints_.insert(pendingPoints_.begin(), inFlight_.points.begin(),
                                            inFlight_.points.end());
                      pendingGaps_.insert(pendingGaps_.begin(), inFlight_.gaps.begin(),
                                          inFlight_.gaps.end());
                      inFlight_ = Checkpoint{};
                      saveError_ = error;
                      dirty_ = true;
                      interrupt(QStringLiteral("Database checkpoint failed: %1").arg(error));
                      emit persistenceFailed(error);
                  }
                  else
                  {
                      inFlight_ = Checkpoint{};
                      saveError_.clear();
                      if (!active() && dirty_)
                          checkpoint();
                  }
                  emit changed();
              });
}
void Controller::retrySave()
{
    if (saveInFlight_)
        return;
    saveError_.clear();
    checkpoint();
}
std::vector<Point> Controller::uncommittedPoints() const
{
    auto result = inFlight_.points;
    result.insert(result.end(), pendingPoints_.begin(), pendingPoints_.end());
    const auto preview = model_.previewPoints();
    result.insert(result.end(), preview.begin(), preview.end());
    return result;
}
std::vector<Gap> Controller::uncommittedGaps() const
{
    auto result = inFlight_.gaps;
    result.insert(result.end(), pendingGaps_.begin(), pendingGaps_.end());
    return result;
}
QString Controller::shutdown()
{
    finish(true, QStringLiteral("Application closed before a watch stop was confirmed."));
    // Include the current in-flight batch in an idempotent final checkpoint.
    // This also covers shutdown before its queued GUI acknowledgement arrives.
    collectTrend();
    Checkpoint final{run_, uncommittedPoints(), uncommittedGaps()};
    shuttingDown_ = true;
    if (run_.id > 0 && (dirty_ || saveInFlight_ || !saveError_.isEmpty()))
        io_->save(databasePath_, access_, std::move(final), [](const QString &) {});
    return io_->flush();
}
} // namespace PowerReserve
