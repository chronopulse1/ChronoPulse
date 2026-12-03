#ifndef SNTPCLIENT_H
#define SNTPCLIENT_H

#include "AudioClockCalibrationTypes.h"

#include <QByteArray>
#include <QHostAddress>
#include <QHostInfo>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVector>

class QUdpSocket;
class QTimer;

/**
 * Asynchronous SNTP transport with stable per-provider endpoint pinning.
 *
 * The client owns protocol, DNS, retry, and scheduling behavior only. It emits
 * validated midpoint observations in the local steady-clock domain and never
 * touches audio or calibration mathematics.
 *
 * One address is pinned for each configured provider on first use. A pin is
 * replaced only after repeated transport failures. A polling cycle may try
 * fallback providers, but it emits at most one usable observation and the next
 * cycle is scheduled from the previous cycle start, preventing failover or DNS
 * completion from inflating the configured observation cadence.
 */
class SntpClient : public QObject
{
    Q_OBJECT

public:
    explicit SntpClient(QObject *parent = nullptr);
    ~SntpClient() override;

    void start(const QStringList& providerServers,
               int queryIntervalSeconds,
               int maximumRoundTripMilliseconds);
    void stop();
    bool isRunning() const;

signals:
    void observationReceived(const SntpObservation& observation);
    void observationRejected(const QString& reason,
                             double roundTripMilliseconds);
    void requestFailed(const QString& message);
    void statusChanged(const QString& status);
    void endpointReplaced(const QString& providerIdentity,
                          const QString& previousAddress,
                          const QString& replacementAddress,
                          int providerReplacementCount);

private slots:
    void beginQueryCycle();
    void handleHostResolved(const QHostInfo& hostInfo);
    void processPendingDatagrams();
    void handleRequestTimeout();

private:
    struct PinnedProvider
    {
        QString name;
        QString identity;
        QHostAddress address;
        QHostAddress previousAddress;
        int consecutiveTransportFailures = 0;
        int successfulObservations = 0;
        int replacementCount = 0;
        bool replacementPending = false;
    };

    static qint64 steadyNowNanoseconds();
    static QByteArray makeRequest(QByteArray *transmitToken);
    static bool parseTimestamp(const char *bytes, long double *seconds);
    static bool addressesEquivalent(const QHostAddress& first,
                                    const QHostAddress& second);
    static QHostAddress selectPinnedAddress(
        const QList<QHostAddress>& addresses,
        const QHostAddress& addressToAvoid = QHostAddress());

    void ensureSocketAndTimers();
    void resetCycleDiagnostics();
    int adaptiveQueryIntervalSeconds() const;
    void updateAdaptiveInterval();
    void scheduleNextQuery(int explicitDelayMilliseconds = -1);

    void attemptCurrentProvider();
    void resolveCurrentProvider();
    void sendCurrentRequest();
    bool advanceProviderForCycle(const QString& reason);
    void noteTransportFailure(int providerIndex, const QString& reason);
    void closeOutstandingRequest();
    void rejectActiveResponse(const QString& reason,
                              double roundTripMilliseconds,
                              bool countAsTransportFailure);
    void finishCycle();
    void exhaustCycle(const QString& reason);
    void rotateScheduledProviderAfterSuccess();

    QString cycleFailureSummary(const QString& lastReason) const;
    QString activeProviderName() const;
    QHostAddress activeProviderAddress() const;

    QUdpSocket *mSocket = nullptr;
    QTimer *mQueryTimer = nullptr;
    QTimer *mRequestTimeoutTimer = nullptr;

    QVector<PinnedProvider> mProviders;
    QSet<int> mAttemptedProviderIndexes;
    int mScheduledProviderIndex = 0;
    int mActiveProviderIndex = -1;
    int mResolvingProviderIndex = -1;
    int mHostLookupId = -1;

    int mMaximumRoundTripMilliseconds = 250;
    int mSteadyStateQueryIntervalSeconds = 60;
    int mSuccessfulObservationCount = 0;
    int mCurrentAdaptiveIntervalSeconds = 0;

    bool mRunning = false;
    bool mCycleActive = false;
    bool mResolvingHost = false;
    bool mRequestOutstanding = false;

    qint64 mStartedSteadyNanoseconds = 0;
    qint64 mCycleStartedSteadyNanoseconds = 0;
    qint64 mRequestSentSteadyNanoseconds = 0;
    QByteArray mTransmitToken;
    QHostAddress mRequestDestination;

    int mDnsFailureCount = 0;
    int mUsableEndpointCount = 0;
    int mUdpSendFailureCount = 0;
    int mSentRequestCount = 0;
    int mReplyTimeoutCount = 0;
};

#endif // SNTPCLIENT_H
