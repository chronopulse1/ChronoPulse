#include "SntpClient.h"

#include "SntpProviderConfiguration.h"
#include "SntpProviderIdentity.h"

#include <QAbstractSocket>
#include <QDateTime>
#include <QNetworkDatagram>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace
{
constexpr quint16 kNtpPort = 123;
constexpr int kNtpPacketSize = 48;
constexpr quint64 kNtpUnixEpochOffsetSeconds = 2'208'988'800ULL;
constexpr long double kFractionScale = 4'294'967'296.0L;
constexpr int kRequestTimeoutMilliseconds = 3'000;
constexpr int kTransportFailuresBeforeRepin = 3;
constexpr int kMinimumScheduleDelayMilliseconds = 1;
}

SntpClient::SntpClient(QObject *parent)
    : QObject(parent)
{
    ensureSocketAndTimers();
}

SntpClient::~SntpClient()
{
    stop();
}

qint64 SntpClient::steadyNowNanoseconds()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

QByteArray SntpClient::makeRequest(QByteArray *transmitToken)
{
    QByteArray packet(kNtpPacketSize, '\0');
    packet[0] = char(0x23); // LI=0, version=4, client mode=3.

    const qint64 unixMilliseconds = QDateTime::currentMSecsSinceEpoch();
    const qint64 unixSeconds = unixMilliseconds / 1000;
    const qint64 milliseconds = unixMilliseconds - unixSeconds * 1000;
    const quint32 ntpSeconds = static_cast<quint32>(
        static_cast<quint64>(unixSeconds) + kNtpUnixEpochOffsetSeconds);
    const quint32 ntpFraction = static_cast<quint32>(
        (static_cast<quint64>(milliseconds) << 32) / 1000ULL);

    qToBigEndian<quint32>(ntpSeconds,
                          reinterpret_cast<uchar*>(packet.data() + 40));
    qToBigEndian<quint32>(ntpFraction,
                          reinterpret_cast<uchar*>(packet.data() + 44));
    if (transmitToken)
        *transmitToken = packet.mid(40, 8);
    return packet;
}

bool SntpClient::parseTimestamp(const char *bytes, long double *seconds)
{
    if (!bytes || !seconds)
        return false;

    const quint32 whole = qFromBigEndian<quint32>(
        reinterpret_cast<const uchar*>(bytes));
    const quint32 fraction = qFromBigEndian<quint32>(
        reinterpret_cast<const uchar*>(bytes + 4));
    if (whole == 0 && fraction == 0)
        return false;

    *seconds = static_cast<long double>(whole)
        + static_cast<long double>(fraction) / kFractionScale;
    return true;
}

bool SntpClient::addressesEquivalent(const QHostAddress& first,
                                     const QHostAddress& second)
{
    if (first == second)
        return true;

    bool firstIsIpv4 = false;
    bool secondIsIpv4 = false;
    const quint32 firstIpv4 = first.toIPv4Address(&firstIsIpv4);
    const quint32 secondIpv4 = second.toIPv4Address(&secondIsIpv4);
    return firstIsIpv4 && secondIsIpv4 && firstIpv4 == secondIpv4;
}

QHostAddress SntpClient::selectPinnedAddress(
    const QList<QHostAddress>& addresses,
    const QHostAddress& addressToAvoid)
{
    // Prefer IPv4 for broad consumer-router compatibility. During controlled
    // repinning, prefer a different address of the same protocol so repeatedly
    // selecting the known-failing DNS answer cannot defeat failover. The old
    // address remains a last resort when it is the provider's only usable one.
    const auto findAddress = [&addresses, &addressToAvoid](
        QAbstractSocket::NetworkLayerProtocol protocol,
        bool allowAvoided) {
        for (const QHostAddress& address : addresses) {
            if (address.isNull() || address.protocol() != protocol)
                continue;
            if (!allowAvoided && !addressToAvoid.isNull()
                && addressesEquivalent(address, addressToAvoid))
            {
                continue;
            }
            return address;
        }
        return QHostAddress();
    };

    for (const auto protocol : {QAbstractSocket::IPv4Protocol,
                                QAbstractSocket::IPv6Protocol})
    {
        const QHostAddress replacement = findAddress(protocol, false);
        if (!replacement.isNull())
            return replacement;
    }
    for (const auto protocol : {QAbstractSocket::IPv4Protocol,
                                QAbstractSocket::IPv6Protocol})
    {
        const QHostAddress fallback = findAddress(protocol, true);
        if (!fallback.isNull())
            return fallback;
    }
    return {};
}

void SntpClient::ensureSocketAndTimers()
{
    if (!mSocket) {
        mSocket = new QUdpSocket(this);
        connect(mSocket, &QUdpSocket::readyRead,
                this, &SntpClient::processPendingDatagrams);
    }
    if (!mQueryTimer) {
        mQueryTimer = new QTimer(this);
        mQueryTimer->setSingleShot(true);
        mQueryTimer->setTimerType(Qt::CoarseTimer);
        connect(mQueryTimer, &QTimer::timeout,
                this, &SntpClient::beginQueryCycle);
    }
    if (!mRequestTimeoutTimer) {
        mRequestTimeoutTimer = new QTimer(this);
        mRequestTimeoutTimer->setSingleShot(true);
        connect(mRequestTimeoutTimer, &QTimer::timeout,
                this, &SntpClient::handleRequestTimeout);
    }
}

void SntpClient::start(const QStringList& providerServers,
                       int queryIntervalSeconds,
                       int maximumRoundTripMilliseconds)
{
    stop();
    ensureSocketAndTimers();

    const SntpProviderConfiguration::ValidationResult configuration =
        SntpProviderConfiguration::validate(providerServers);
    if (!configuration.isValid()) {
        emit requestFailed(QStringLiteral("SNTP configuration error: %1")
                               .arg(configuration.errorMessage));
        return;
    }

    mMaximumRoundTripMilliseconds =
        std::clamp(maximumRoundTripMilliseconds, 10, 5000);
    mSteadyStateQueryIntervalSeconds =
        std::clamp(queryIntervalSeconds, 15, 3600);

    // Validation has already normalized hostnames and removed aliases owned by
    // the same provider organization. The transport must use exactly the list
    // visible in the Calibration tab; it never appends hidden providers.
    mProviders.clear();
    mProviders.reserve(configuration.providers.size());
    for (const QString& name : configuration.providers) {
        PinnedProvider provider;
        provider.name = name;
        provider.identity = SntpProviderIdentity::canonicalForHost(name);
        mProviders.append(provider);
    }

    mScheduledProviderIndex = 0;
    mActiveProviderIndex = -1;
    mResolvingProviderIndex = -1;
    mSuccessfulObservationCount = 0;
    mCurrentAdaptiveIntervalSeconds = 0;
    mStartedSteadyNanoseconds = steadyNowNanoseconds();
    mCycleStartedSteadyNanoseconds = 0;
    mCycleActive = false;
    mAttemptedProviderIndexes.clear();
    resetCycleDiagnostics();
    mRunning = true;
    scheduleNextQuery(0);
}

void SntpClient::stop()
{
    mRunning = false;
    if (mHostLookupId >= 0) {
        QHostInfo::abortHostLookup(mHostLookupId);
        mHostLookupId = -1;
    }
    if (mQueryTimer)
        mQueryTimer->stop();
    if (mRequestTimeoutTimer)
        mRequestTimeoutTimer->stop();

    mResolvingHost = false;
    mResolvingProviderIndex = -1;
    mRequestOutstanding = false;
    mCycleActive = false;
    mAttemptedProviderIndexes.clear();
    mTransmitToken.clear();
    mRequestDestination = QHostAddress();
    if (mSocket) {
        // Close the endpoint on its owning thread so late datagrams cannot race
        // worker teardown. No socket or worker is detached or force-terminated.
        mSocket->abort();
        mSocket->close();
    }

    mStartedSteadyNanoseconds = 0;
    mCycleStartedSteadyNanoseconds = 0;
    mCurrentAdaptiveIntervalSeconds = 0;
}

bool SntpClient::isRunning() const
{
    return mRunning;
}

void SntpClient::resetCycleDiagnostics()
{
    mDnsFailureCount = 0;
    mUsableEndpointCount = 0;
    mUdpSendFailureCount = 0;
    mSentRequestCount = 0;
    mReplyTimeoutCount = 0;
}

QString SntpClient::cycleFailureSummary(const QString& lastReason) const
{
    return QStringLiteral(
        "No usable SNTP response was obtained from the configured or fallback "
        "providers (DNS failures: %1; usable endpoints: %2; UDP send "
        "failures: %3; requests sent: %4; reply timeouts: %5). Last error: %6")
        .arg(mDnsFailureCount)
        .arg(mUsableEndpointCount)
        .arg(mUdpSendFailureCount)
        .arg(mSentRequestCount)
        .arg(mReplyTimeoutCount)
        .arg(lastReason);
}

int SntpClient::adaptiveQueryIntervalSeconds() const
{
    if (mStartedSteadyNanoseconds <= 0)
        return 15;

    const qint64 ageSeconds = std::max<qint64>(
        0,
        (steadyNowNanoseconds() - mStartedSteadyNanoseconds)
            / 1'000'000'000LL);
    if (ageSeconds < 10 * 60)
        return std::min(15, mSteadyStateQueryIntervalSeconds);
    if (ageSeconds < 60 * 60)
        return std::min(30, mSteadyStateQueryIntervalSeconds);
    return mSteadyStateQueryIntervalSeconds;
}

void SntpClient::updateAdaptiveInterval()
{
    const int desired = adaptiveQueryIntervalSeconds();
    if (desired == mCurrentAdaptiveIntervalSeconds)
        return;

    mCurrentAdaptiveIntervalSeconds = desired;
    emit statusChanged(QStringLiteral(
        "Adaptive SNTP polling interval is now %1 seconds.").arg(desired));
}

void SntpClient::scheduleNextQuery(int explicitDelayMilliseconds)
{
    if (!mRunning || !mQueryTimer)
        return;

    updateAdaptiveInterval();
    int delayMilliseconds = explicitDelayMilliseconds;
    if (delayMilliseconds < 0) {
        const qint64 intervalNanoseconds =
            static_cast<qint64>(mCurrentAdaptiveIntervalSeconds)
            * 1'000'000'000LL;
        const qint64 elapsedNanoseconds = mCycleStartedSteadyNanoseconds > 0
            ? std::max<qint64>(
                  0,
                  steadyNowNanoseconds() - mCycleStartedSteadyNanoseconds)
            : 0;
        const qint64 remainingNanoseconds = std::max<qint64>(
            0, intervalNanoseconds - elapsedNanoseconds);
        delayMilliseconds = static_cast<int>(std::min<qint64>(
            std::numeric_limits<int>::max(),
            (remainingNanoseconds + 999'999LL) / 1'000'000LL));
        delayMilliseconds = std::max(
            kMinimumScheduleDelayMilliseconds, delayMilliseconds);
    }
    mQueryTimer->start(std::max(0, delayMilliseconds));
}

void SntpClient::beginQueryCycle()
{
    if (!mRunning || mCycleActive || mResolvingHost || mRequestOutstanding
        || mProviders.isEmpty())
    {
        return;
    }

    updateAdaptiveInterval();
    mCycleStartedSteadyNanoseconds = steadyNowNanoseconds();
    mCycleActive = true;
    mAttemptedProviderIndexes.clear();
    resetCycleDiagnostics();
    mActiveProviderIndex = qBound(
        0, mScheduledProviderIndex, mProviders.size() - 1);
    attemptCurrentProvider();
}

QString SntpClient::activeProviderName() const
{
    return mActiveProviderIndex >= 0
            && mActiveProviderIndex < mProviders.size()
        ? mProviders.at(mActiveProviderIndex).name
        : QString();
}

QHostAddress SntpClient::activeProviderAddress() const
{
    return mActiveProviderIndex >= 0
            && mActiveProviderIndex < mProviders.size()
        ? mProviders.at(mActiveProviderIndex).address
        : QHostAddress();
}

void SntpClient::attemptCurrentProvider()
{
    if (!mRunning || !mCycleActive || mActiveProviderIndex < 0
        || mActiveProviderIndex >= mProviders.size())
    {
        return;
    }

    mAttemptedProviderIndexes.insert(mActiveProviderIndex);
    if (activeProviderAddress().isNull()) {
        resolveCurrentProvider();
    } else {
        ++mUsableEndpointCount;
        sendCurrentRequest();
    }
}

void SntpClient::resolveCurrentProvider()
{
    if (!mRunning || !mCycleActive || mResolvingHost
        || mActiveProviderIndex < 0
        || mActiveProviderIndex >= mProviders.size())
    {
        return;
    }

    mResolvingHost = true;
    mResolvingProviderIndex = mActiveProviderIndex;
    const QString name = activeProviderName();
    emit statusChanged(QStringLiteral(
        "Resolving and pinning %1 for this calibration…").arg(name));
    mHostLookupId = QHostInfo::lookupHost(
        name, this, &SntpClient::handleHostResolved);
}

void SntpClient::handleHostResolved(const QHostInfo& hostInfo)
{
    // An aborted lookup can still deliver a queued callback after stop/start.
    // Ignore it without disturbing the newer active lookup's state.
    if (hostInfo.lookupId() != mHostLookupId)
        return;

    const int resolvedIndex = mResolvingProviderIndex;
    mHostLookupId = -1;
    mResolvingHost = false;
    mResolvingProviderIndex = -1;
    if (!mRunning || !mCycleActive
        || resolvedIndex < 0 || resolvedIndex >= mProviders.size())
    {
        return;
    }

    mActiveProviderIndex = resolvedIndex;
    PinnedProvider& provider = mProviders[mActiveProviderIndex];
    if (hostInfo.error() != QHostInfo::NoError
        || hostInfo.addresses().isEmpty())
    {
        ++mDnsFailureCount;
        const QString reason = QStringLiteral(
            "DNS lookup failed for %1: %2.")
            .arg(provider.name, hostInfo.errorString());
        if (!advanceProviderForCycle(reason))
            exhaustCycle(reason);
        return;
    }

    const QHostAddress selected = selectPinnedAddress(
        hostInfo.addresses(), provider.replacementPending
            ? provider.previousAddress : QHostAddress());
    if (selected.isNull()) {
        ++mDnsFailureCount;
        const QString reason = QStringLiteral(
            "%1 resolved without a usable IP address.").arg(provider.name);
        if (!advanceProviderForCycle(reason))
            exhaustCycle(reason);
        return;
    }

    ++mUsableEndpointCount;
    const QHostAddress previous = provider.previousAddress;
    const bool changedAddress = provider.replacementPending
        && !previous.isNull()
        && !addressesEquivalent(previous, selected);
    provider.address = selected;
    provider.previousAddress = QHostAddress();
    provider.replacementPending = false;
    provider.consecutiveTransportFailures = 0;

    if (changedAddress) {
        ++provider.replacementCount;
        emit endpointReplaced(provider.identity,
                              previous.toString(),
                              selected.toString(),
                              provider.replacementCount);
    }

    emit statusChanged(QStringLiteral(
        "%1 %2 pinned to %3 for this calibration.")
        .arg(changedAddress ? QStringLiteral("Replacement endpoint for")
                            : QStringLiteral("Time provider"),
             provider.name,
             provider.address.toString()));
    sendCurrentRequest();
}

void SntpClient::sendCurrentRequest()
{
    if (!mRunning || !mCycleActive || mResolvingHost || mRequestOutstanding
        || activeProviderAddress().isNull())
    {
        return;
    }

    const QByteArray request = makeRequest(&mTransmitToken);
    mRequestSentSteadyNanoseconds = steadyNowNanoseconds();
    mRequestDestination = activeProviderAddress();
    const qint64 written = mSocket->writeDatagram(
        request, mRequestDestination, kNtpPort);
    if (written != request.size()) {
        ++mUdpSendFailureCount;
        const QString socketDetail = mSocket->errorString().trimmed().isEmpty()
            ? QStringLiteral("writeDatagram returned %1 of %2 bytes")
                  .arg(written)
                  .arg(request.size())
            : mSocket->errorString();
        const QString reason = QStringLiteral(
            "UDP send failure for %1 (%2): %3.")
                .arg(activeProviderName(),
                     mRequestDestination.toString(),
                     socketDetail);
        noteTransportFailure(mActiveProviderIndex, reason);
        if (!advanceProviderForCycle(reason))
            exhaustCycle(reason);
        return;
    }

    ++mSentRequestCount;
    mRequestOutstanding = true;
    emit statusChanged(QStringLiteral("Contacting %1 (%2)…")
        .arg(activeProviderName(), mRequestDestination.toString()));
    mRequestTimeoutTimer->start(kRequestTimeoutMilliseconds);
}

void SntpClient::noteTransportFailure(
    int providerIndex, const QString& reason)
{
    if (providerIndex < 0 || providerIndex >= mProviders.size())
        return;

    PinnedProvider& provider = mProviders[providerIndex];
    ++provider.consecutiveTransportFailures;
    if (provider.consecutiveTransportFailures
            < kTransportFailuresBeforeRepin
        || provider.address.isNull())
    {
        return;
    }

    provider.previousAddress = provider.address;
    provider.address = QHostAddress();
    provider.replacementPending = true;
    provider.consecutiveTransportFailures = 0;
    emit statusChanged(QStringLiteral(
        "%1 The pinned endpoint %2 for %3 failed %4 consecutive times and "
        "will be re-resolved on its next scheduled use.")
        .arg(reason,
             provider.previousAddress.toString(),
             provider.name)
        .arg(kTransportFailuresBeforeRepin));
}

bool SntpClient::advanceProviderForCycle(const QString& reason)
{
    if (!mRunning || !mCycleActive || mProviders.isEmpty())
        return false;

    for (int offset = 1; offset <= mProviders.size(); ++offset) {
        const int candidate =
            (mActiveProviderIndex + offset) % mProviders.size();
        if (mAttemptedProviderIndexes.contains(candidate))
            continue;

        mActiveProviderIndex = candidate;
        emit statusChanged(QStringLiteral(
            "%1 Trying fallback provider %2 within this polling slot…")
            .arg(reason, activeProviderName()));
        QTimer::singleShot(0, this, &SntpClient::attemptCurrentProvider);
        return true;
    }
    return false;
}

void SntpClient::closeOutstandingRequest()
{
    mRequestOutstanding = false;
    if (mRequestTimeoutTimer)
        mRequestTimeoutTimer->stop();
    mTransmitToken.clear();
}

void SntpClient::rejectActiveResponse(
    const QString& reason,
    double roundTripMilliseconds,
    bool countAsTransportFailure)
{
    closeOutstandingRequest();
    emit observationRejected(reason, roundTripMilliseconds);
    if (countAsTransportFailure)
        noteTransportFailure(mActiveProviderIndex, reason);

    // A malformed, unsynchronized, or excessively delayed response should not
    // waste the entire polling slot. Try each remaining provider at most once;
    // the cycle still emits no more than one accepted observation.
    if (!advanceProviderForCycle(reason))
        exhaustCycle(reason);
}

void SntpClient::finishCycle()
{
    closeOutstandingRequest();
    mCycleActive = false;
    mAttemptedProviderIndexes.clear();
    scheduleNextQuery();
}

void SntpClient::rotateScheduledProviderAfterSuccess()
{
    ++mSuccessfulObservationCount;
    if (!mRunning || mProviders.size() < 2
        || (mSuccessfulObservationCount % 4) != 0)
    {
        return;
    }

    mScheduledProviderIndex =
        (mScheduledProviderIndex + 1) % mProviders.size();
    emit statusChanged(QStringLiteral(
        "Next scheduled observation will use independent provider %1; its "
        "pinned endpoint will be reused.")
        .arg(mProviders.at(mScheduledProviderIndex).name));
}

void SntpClient::exhaustCycle(const QString& reason)
{
    closeOutstandingRequest();
    emit requestFailed(QStringLiteral(
        "%1 ChronoPulse will retry automatically at the next query interval.")
        .arg(cycleFailureSummary(reason)));
    mCycleActive = false;
    mAttemptedProviderIndexes.clear();
    scheduleNextQuery();
}

void SntpClient::processPendingDatagrams()
{
    if (!mRunning || !mSocket)
        return;

    while (mSocket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = mSocket->receiveDatagram();
        const qint64 receivedNanoseconds = steadyNowNanoseconds();
        const QByteArray packet = datagram.data();
        if (!mRequestOutstanding)
            continue;

        const double roundTripMilliseconds =
            static_cast<double>(
                receivedNanoseconds - mRequestSentSteadyNanoseconds)
            / 1.0e6;
        if (datagram.senderPort() != kNtpPort
            || !addressesEquivalent(datagram.senderAddress(),
                                    mRequestDestination)
            || packet.size() < kNtpPacketSize
            || packet.mid(24, 8) != mTransmitToken)
        {
            // Unrelated UDP traffic and stale replies are ignored. The active
            // request remains outstanding until its matching reply or timeout.
            continue;
        }

        const uchar firstByte = static_cast<uchar>(packet.at(0));
        const int leapIndicator = (firstByte >> 6) & 0x03;
        const int mode = firstByte & 0x07;
        const int stratum = static_cast<uchar>(packet.at(1));
        if (leapIndicator == 3 || mode != 4 || stratum < 1 || stratum > 15) {
            rejectActiveResponse(
                QStringLiteral(
                    "The SNTP server returned an invalid clock status."),
                roundTripMilliseconds,
                true);
            continue;
        }
        if (roundTripMilliseconds < 0.0
            || roundTripMilliseconds
                > static_cast<double>(mMaximumRoundTripMilliseconds))
        {
            rejectActiveResponse(
                QStringLiteral(
                    "SNTP round-trip delay exceeded the selected limit."),
                roundTripMilliseconds,
                true);
            continue;
        }

        long double receiveTimestamp = 0.0L;
        long double transmitTimestamp = 0.0L;
        if (!parseTimestamp(packet.constData() + 32, &receiveTimestamp)
            || !parseTimestamp(packet.constData() + 40, &transmitTimestamp)
            || transmitTimestamp < receiveTimestamp)
        {
            rejectActiveResponse(
                QStringLiteral(
                    "The SNTP response contained invalid timestamps."),
                roundTripMilliseconds,
                true);
            continue;
        }

        if (mActiveProviderIndex < 0
            || mActiveProviderIndex >= mProviders.size())
        {
            rejectActiveResponse(
                QStringLiteral(
                    "The SNTP response no longer matched an active provider."),
                roundTripMilliseconds,
                false);
            continue;
        }

        closeOutstandingRequest();
        PinnedProvider& provider = mProviders[mActiveProviderIndex];
        provider.consecutiveTransportFailures = 0;
        ++provider.successfulObservations;

        SntpObservation observation;
        observation.referenceSeconds =
            (receiveTimestamp + transmitTimestamp) / 2.0L;
        observation.localMidpointSteadyNanoseconds =
            mRequestSentSteadyNanoseconds
            + (receivedNanoseconds - mRequestSentSteadyNanoseconds) / 2;
        observation.roundTripMilliseconds = roundTripMilliseconds;
        observation.serverName = provider.name;
        observation.serverAddress = datagram.senderAddress().toString();
        observation.providerIdentity = provider.identity;
        observation.endpointIdentity = QStringLiteral("%1|%2")
            .arg(observation.providerIdentity,
                 observation.serverAddress.trimmed().toLower());
        observation.endpointReplacementCount = provider.replacementCount;

        emit observationReceived(observation);
        rotateScheduledProviderAfterSuccess();
        finishCycle();
    }
}

void SntpClient::handleRequestTimeout()
{
    if (!mRunning || !mRequestOutstanding)
        return;

    closeOutstandingRequest();
    ++mReplyTimeoutCount;
    const QString reason = QStringLiteral(
        "SNTP reply timeout: the request to %1 (%2) was sent, but no UDP "
        "reply arrived within %3 seconds.")
            .arg(activeProviderName(), mRequestDestination.toString())
            .arg(kRequestTimeoutMilliseconds / 1000);
    noteTransportFailure(mActiveProviderIndex, reason);
    if (!advanceProviderForCycle(reason))
        exhaustCycle(reason);
}
