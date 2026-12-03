#include "AdvancedEventScopeBuilder.h"
#include "AdvancedEventScopeMath.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace AdvancedEventScope {
namespace {

static uint64_t samplesFromMs(double sampleRateHz, double ms)
{
    if (!std::isfinite(sampleRateHz) || sampleRateHz <= 0.0 || ms <= 0.0) {
        return 0;
    }
    return static_cast<uint64_t>(std::llround((double(sampleRateHz) * ms) / 1000.0));
}

static bool absoluteSampleToLocal(uint64_t absoluteSample,
                                  uint64_t windowStartSample,
                                  int packetLength,
                                  int* outLocal)
{
    if (!outLocal || absoluteSample < windowStartSample) {
        return false;
    }
    const uint64_t local64 = absoluteSample - windowStartSample;
    if (local64 > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
        return false;
    }
    const int local = static_cast<int>(local64);
    if (local < 0 || local >= packetLength) {
        return false;
    }
    *outLocal = local;
    return true;
}

static BeatKind fallbackBeatKind(int zeroBasedIndex, bool firstPacketIsTic)
{
    const bool even = ((zeroBasedIndex % 2) == 0);
    return firstPacketIsTic
        ? (even ? BeatKind::Tic : BeatKind::Toc)
        : (even ? BeatKind::Toc : BeatKind::Tic);
}

static uint64_t sequenceNumberForPacket(const BeatPacket& packet, int fallbackIndex)
{
    const uint64_t packetNumber = packet.packetNumber > 0
        ? packet.packetNumber
        : static_cast<uint64_t>(fallbackIndex + 1);
    return ((packetNumber - 1u) / 2u) + 1u;
}

} // namespace

BeatPacket Builder::makePacketFromHistory(const QVector<float>& processedHistory,
                                          uint64_t historyStartSample,
                                          const EventPair& pair,
                                          uint64_t packetNumber,
                                          BeatKind beatKind,
                                          const Config& config)
{
    BeatPacket packet;
    packet.sampleRateHz = config.sampleRateHz > 0.0 ? config.sampleRateHz : 48000.0;
    packet.bph = config.bph;
    packet.liftAngleDegrees = config.liftAngleDegrees;
    packet.aSampleIndex = pair.aSampleIndex;
    packet.cSampleIndex = pair.cSampleIndex;
    packet.beatKind = beatKind;
    packet.packetNumber = packetNumber;

    const uint64_t preSamples = samplesFromMs(packet.sampleRateHz, config.packetPreAMs);
    const uint64_t windowSamples64 = std::max<uint64_t>(1, samplesFromMs(packet.sampleRateHz, config.packetWindowMs));
    const int windowSamples = static_cast<int>(std::min<uint64_t>(windowSamples64, 4ull * 1024ull * 1024ull));

    packet.windowStartSample = pair.aSampleIndex > preSamples ? pair.aSampleIndex - preSamples : 0;
    packet.processedPcm.resize(windowSamples);
    std::fill(packet.processedPcm.begin(), packet.processedPcm.end(), 0.0f);

    const uint64_t historyEndSample = historyStartSample + static_cast<uint64_t>(processedHistory.size());
    const uint64_t windowEndSample = packet.windowStartSample + static_cast<uint64_t>(windowSamples);

    if (!processedHistory.isEmpty() && windowEndSample > historyStartSample && packet.windowStartSample < historyEndSample) {
        const uint64_t copyStart = std::max(packet.windowStartSample, historyStartSample);
        const uint64_t copyEnd = std::min(windowEndSample, historyEndSample);
        const int srcOffset = static_cast<int>(copyStart - historyStartSample);
        const int dstOffset = static_cast<int>(copyStart - packet.windowStartSample);
        const int count = static_cast<int>(copyEnd - copyStart);
        for (int i = 0; i < count; ++i) {
            packet.processedPcm[dstOffset + i] = processedHistory[srcOffset + i];
        }
    }

    absoluteSampleToLocal(pair.aSampleIndex, packet.windowStartSample, packet.processedPcm.size(), &packet.aLocalIndex);
    absoluteSampleToLocal(pair.cSampleIndex, packet.windowStartSample, packet.processedPcm.size(), &packet.cLocalIndex);

    if (packet.cSampleIndex > packet.aSampleIndex && packet.sampleRateHz > 0.0) {
        packet.t1Seconds = double(packet.cSampleIndex - packet.aSampleIndex) / double(packet.sampleRateHz);
        packet.amplitudeValid = AdvancedEventScopeComputeAmplitudeDegrees(packet.liftAngleDegrees,
                                                                           packet.t1Seconds,
                                                                           packet.bph,
                                                                           &packet.amplitudeDegrees);
    }

    return packet;
}

BeatPacket Builder::refreshPacketMeasurements(const BeatPacket& packet, const Config& config)
{
    BeatPacket refreshed = packet;
    refreshed.bph = config.bph;
    refreshed.liftAngleDegrees = config.liftAngleDegrees;

    if (refreshed.cSampleIndex > refreshed.aSampleIndex && refreshed.sampleRateHz > 0.0) {
        refreshed.t1Seconds = double(refreshed.cSampleIndex - refreshed.aSampleIndex) /
                              double(refreshed.sampleRateHz);
        refreshed.amplitudeDegrees = 0.0;
        refreshed.amplitudeValid = AdvancedEventScopeComputeAmplitudeDegrees(refreshed.liftAngleDegrees,
                                                                               refreshed.t1Seconds,
                                                                               refreshed.bph,
                                                                               &refreshed.amplitudeDegrees);
    } else {
        refreshed.t1Seconds = 0.0;
        refreshed.amplitudeDegrees = 0.0;
        refreshed.amplitudeValid = false;
    }

    return refreshed;
}

DisplayData Builder::buildDisplay(const QVector<float>& processedHistory,
                                  uint64_t historyStartSample,
                                  const QVector<EventPair>& eventPairs,
                                  const Config& config)
{
    return buildDisplay(processedHistory,
                        historyStartSample,
                        eventPairs,
                        QVector<BeatPacket>{},
                        config);
}

DisplayData Builder::buildDisplay(const QVector<float>& processedHistory,
                                  uint64_t historyStartSample,
                                  const QVector<EventPair>& eventPairs,
                                  const QVector<BeatPacket>& scope2PacketHistory,
                                  const Config& config)
{
    DisplayData out;
    out.mode = Mode::Scope1;
    out.scope1TimeRange = config.scope1TimeRange;
    out.scope2AveragingEnabled = config.scope2AveragingEnabled;
    out.sampleRateHz = config.sampleRateHz;
    out.bph = config.bph;
    out.liftAngleDegrees = config.liftAngleDegrees;
    out.ready = !eventPairs.isEmpty();

    // Scope 1 remains independent from Scope 2.  It continues to build its last
    // eight 400 ms packets directly from the rolling PCM/event history.
    const int count = eventPairs.size();
    const int firstForLastEight = std::max(0, count - 8);
    out.lastEightPackets.reserve(count - firstForLastEight);

    for (int i = firstForLastEight; i < count; ++i) {
        const EventPair& pair = eventPairs[i];
        const BeatKind kind = pair.beatKind != BeatKind::Unknown
            ? pair.beatKind
            : fallbackBeatKind(i, config.firstPacketIsTic);
        const uint64_t packetNumber = pair.packetNumber > 0
            ? pair.packetNumber
            : static_cast<uint64_t>(i + 1);

        out.lastEightPackets.push_back(makePacketFromHistory(processedHistory,
                                                             historyStartSample,
                                                             pair,
                                                             packetNumber,
                                                             kind,
                                                             config));
    }

    out.selectedStripIndex = out.lastEightPackets.isEmpty()
        ? -1
        : static_cast<int>(out.lastEightPackets.size()) - 1;

    // Scope 2 uses compact, completed 20 ms packets retained by the adapter.
    // The fallback path keeps the builder usable by stand-alone callers that do
    // not provide that cache.
    QVector<BeatPacket> scope2Packets;
    if (!scope2PacketHistory.isEmpty()) {
        scope2Packets.reserve(scope2PacketHistory.size());
        for (const BeatPacket& packet : scope2PacketHistory) {
            scope2Packets.push_back(refreshPacketMeasurements(packet, config));
        }
    } else {
        Config scope2Config = config;
        scope2Config.packetPreAMs = preAMsForTimeRange(TimeRange::Ms20);
        scope2Config.packetWindowMs = timeRangeMs(TimeRange::Ms20);

        const int firstForScope2 = std::max(0, count - 64);
        scope2Packets.reserve(count - firstForScope2);
        for (int i = firstForScope2; i < count; ++i) {
            const EventPair& pair = eventPairs[i];
            const BeatKind kind = pair.beatKind != BeatKind::Unknown
                ? pair.beatKind
                : fallbackBeatKind(i, config.firstPacketIsTic);
            const uint64_t packetNumber = pair.packetNumber > 0
                ? pair.packetNumber
                : static_cast<uint64_t>(i + 1);
            scope2Packets.push_back(makePacketFromHistory(processedHistory,
                                                          historyStartSample,
                                                          pair,
                                                          packetNumber,
                                                          kind,
                                                          scope2Config));
        }
    }

    out.scope2RawSequences = buildScope2RawSequences(scope2Packets);

    out.scope2AveragePresets.reserve(8);
    for (int slot = 0; slot < 8; ++slot) {
        Scope2AveragePresetData preset;
        preset.targetCount = scope2AverageTargetForSlot(slot);
        preset.enabled = preset.targetCount >= 0;

        if (preset.enabled && preset.targetCount == 0) {
            // Slot 1 is deliberately raw.  Use the newest complete Tic/Toc pair
            // so the two large axes always belong to the same incoming sequence.
            if (!out.scope2RawSequences.isEmpty()) {
                const Scope2SequenceData& latest = out.scope2RawSequences.back();
                preset.ticAxis = latest.ticAxis;
                preset.tocAxis = latest.tocAxis;
            }
        } else if (preset.enabled) {
            buildScope2Axis(scope2Packets,
                            BeatKind::Tic,
                            preset.targetCount,
                            preset.targetCount,
                            &preset.ticAxis);
            buildScope2Axis(scope2Packets,
                            BeatKind::Toc,
                            preset.targetCount,
                            preset.targetCount,
                            &preset.tocAxis);
        }

        out.scope2AveragePresets.push_back(preset);
    }

    // Preserve the old fields for integrations that still read them directly.
    if (!out.scope2AveragePresets.isEmpty()) {
        out.upperAxis = out.scope2AveragePresets.front().ticAxis;
        out.lowerAxis = out.scope2AveragePresets.front().tocAxis;
    }

    const int firstSnapshot = std::max(0, static_cast<int>(scope2Packets.size()) - 8);
    for (int i = firstSnapshot; i < static_cast<int>(scope2Packets.size()); ++i) {
        out.scope2SnapshotStrips.push_back(scope2Packets[i]);
    }

    return out;
}

QVector<Scope2SequenceData> Builder::buildScope2RawSequences(const QVector<BeatPacket>& packets)
{
    QVector<Scope2SequenceData> allSequences;

    for (int i = 0; i < static_cast<int>(packets.size()); ++i) {
        const BeatPacket& packet = packets[i];
        if (packet.beatKind == BeatKind::Unknown) {
            continue;
        }

        const uint64_t sequenceNumber = sequenceNumberForPacket(packet, i);
        if (allSequences.isEmpty() || allSequences.back().sequenceNumber != sequenceNumber) {
            Scope2SequenceData sequence;
            sequence.sequenceNumber = sequenceNumber;
            allSequences.push_back(sequence);
        }

        Scope2SequenceData& sequence = allSequences.back();
        if (packet.beatKind == BeatKind::Tic) {
            QVector<BeatPacket> onePacket;
            onePacket.push_back(packet);
            buildScope2Axis(onePacket, BeatKind::Tic, 1, 0, &sequence.ticAxis);
        } else if (packet.beatKind == BeatKind::Toc) {
            QVector<BeatPacket> onePacket;
            onePacket.push_back(packet);
            buildScope2Axis(onePacket, BeatKind::Toc, 1, 0, &sequence.tocAxis);
        }
    }

    QVector<Scope2SequenceData> complete;
    for (const Scope2SequenceData& sequence : allSequences) {
        if (sequence.isComplete()) {
            complete.push_back(sequence);
        }
    }

    if (complete.size() > 8) {
        complete.erase(complete.begin(), complete.end() - 8);
    }
    return complete;
}

void Builder::buildScope2Axis(const QVector<BeatPacket>& packets,
                              BeatKind wantedKind,
                              int maxCount,
                              int targetCount,
                              Scope2AxisData* outAxis)
{
    if (!outAxis) {
        return;
    }

    *outAxis = Scope2AxisData{};
    outAxis->beatKind = wantedKind;
    outAxis->averageTargetCount = std::max(0, targetCount);

    const int safeMaxCount = std::max(1, maxCount);
    QVector<BeatPacket> selected;
    selected.reserve(safeMaxCount);
    for (int i = static_cast<int>(packets.size()) - 1;
         i >= 0 && static_cast<int>(selected.size()) < safeMaxCount;
         --i) {
        if (packets[i].beatKind == wantedKind || wantedKind == BeatKind::Unknown) {
            selected.prepend(packets[i]);
        }
    }

    if (selected.isEmpty()) {
        return;
    }

    outAxis->latestPacket = selected.back();
    outAxis->averageCount = static_cast<int>(selected.size());

    const double sr = outAxis->latestPacket.sampleRateHz > 0.0 ? outAxis->latestPacket.sampleRateHz : 48000.0;
    const int preSamples = static_cast<int>(samplesFromMs(sr, preAMsForTimeRange(TimeRange::Ms20)));
    const int visibleSamples = std::max(1, static_cast<int>(samplesFromMs(sr, timeRangeMs(TimeRange::Ms20))));

    outAxis->averagedProcessedPcm.resize(visibleSamples);
    std::fill(outAxis->averagedProcessedPcm.begin(), outAxis->averagedProcessedPcm.end(), 0.0f);

    double ampSum = 0.0;
    int ampCount = 0;
    double t1Sum = 0.0;
    int t1Count = 0;
    double cLocalSum = 0.0;
    int cLocalCount = 0;

    for (const BeatPacket& packet : selected) {
        const uint64_t visibleStart = packet.aSampleIndex > static_cast<uint64_t>(preSamples)
            ? packet.aSampleIndex - static_cast<uint64_t>(preSamples)
            : 0;

        for (int i = 0; i < visibleSamples; ++i) {
            const uint64_t absSample = visibleStart + static_cast<uint64_t>(i);
            if (absSample < packet.windowStartSample) {
                continue;
            }
            const uint64_t local64 = absSample - packet.windowStartSample;
            if (local64 < static_cast<uint64_t>(packet.processedPcm.size())) {
                outAxis->averagedProcessedPcm[i] += packet.processedPcm[static_cast<int>(local64)];
            }
        }

        if (packet.amplitudeValid) {
            ampSum += packet.amplitudeDegrees;
            ++ampCount;
        }

        if (packet.t1Seconds > 0.0 && std::isfinite(packet.t1Seconds)) {
            t1Sum += packet.t1Seconds;
            ++t1Count;
        }

        if (packet.cSampleIndex >= visibleStart) {
            const uint64_t cLocal64 = packet.cSampleIndex - visibleStart;
            if (cLocal64 < static_cast<uint64_t>(visibleSamples)) {
                cLocalSum += double(cLocal64);
                ++cLocalCount;
            }
        }
    }

    const float inv = 1.0f / float(static_cast<int>(selected.size()));
    for (float& v : outAxis->averagedProcessedPcm) {
        v *= inv;
    }

    outAxis->averagedALocalIndex = preSamples;
    outAxis->averagedCLocalIndex = cLocalCount > 0 ? int(std::lround(cLocalSum / double(cLocalCount))) : -1;
    outAxis->averageT1Seconds = t1Count > 0 ? t1Sum / double(t1Count) : 0.0;
    outAxis->averageAmplitudeValid = ampCount > 0;
    outAxis->averageAmplitudeDegrees = ampCount > 0 ? ampSum / double(ampCount) : 0.0;
}

} // namespace AdvancedEventScope
