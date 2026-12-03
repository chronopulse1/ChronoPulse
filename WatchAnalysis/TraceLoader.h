#ifndef CHRONOPULSE_TRACE_LOADER_H
#define CHRONOPULSE_TRACE_LOADER_H
#include "TraceViewport.h"
#include "WatchDatabase.h"
#include <QHash>
#include <QObject>
#include <functional>
#include <memory>

namespace WatchAnalysis
{
struct TraceSeries
{
    QVector<double> x, rate, amplitude, beatError;
    QVector<bool> provisional; // aligned with all metrics, including gap separators
};
struct TraceRequest
{
    QString databasePath;
    std::shared_ptr<WatchTraceReadAccess> access;
    qint64 watchId = -1;
    QString position; // empty means Total Trace
    bool allowPositionFallback = false;
    QStringList allowedPositions; // Dial Trace position mode; empty means unrestricted
    TraceViewport viewport;
    bool smoothing = true;
    int pixelWidth = 1000;
    bool live = false;
    QString livePosition;
    qint64 captureId = -1;
    qint64 liveFirst = -1, liveLast = -1;
    QVector<WatchMeasurementSample> tail; // only the owner's uncommitted batch
};
struct TraceResult
{
    QHash<QString, TraceSeries> series;
    // Record-wide membership, including valid live data, independent of the
    // plotted viewport. A saved position remains listed during live replacement.
    QStringList positionsWithData;
    QString position;
    QString error;
    double extentSeconds = 1.0;
    bool hasSources = false; // an empty viewport can still belong to a valid record
};

// Per-widget latest-request mailbox; both widgets share ONE low-priority
// worker/cache. SQL, smoothing and envelope preparation never touch widgets.
// Completion is delivered on the GUI thread only while the request is current.
class TraceLoader final : public QObject
{
public:
    explicit TraceLoader(std::function<void(TraceResult)> completed, QObject* parent);
    ~TraceLoader() override;
    void request(TraceRequest request);
    void cancel();
    bool busy() const;
private:
    struct State;
    class Worker;
    std::shared_ptr<State> mState;
    std::shared_ptr<Worker> mWorker;
};
} // namespace WatchAnalysis
#endif
