#pragma once

/**
 * @file AdvancedEventScopeBuilder.h
 * @brief Converts rectified processed PCM history plus A/C event pairs into display data.
 */

#include "AdvancedEventScopeTypes.h"

namespace AdvancedEventScope {

class Builder {
public:
    struct Config {
        double sampleRateHz = 48000;
        double bph = 0.0;
        double liftAngleDegrees = 52.0;
        bool firstPacketIsTic = true;
        TimeRange scope1TimeRange = TimeRange::Ms20;
        bool scope2AveragingEnabled = true;

        // Retained for source compatibility with earlier integrations.  Scope 2
        // now uses the fixed selectable history slots 0, 5, 10, 15, 25 and 30.
        int scope2AverageTargetCount = 30;

        /**
         * Scope 1 can show up to 400 ms. Each packet therefore stores a 400 ms
         * source window with 20 ms before A and 380 ms after A. Scope 1's 20 ms
         * and 200 ms views are cropped from that same packet, keeping mouse/strip
         * selection deterministic.
         */
        double packetPreAMs = 20.0;
        double packetWindowMs = 400.0;
    };

    static BeatPacket makePacketFromHistory(const QVector<float>& processedHistory,
                                            uint64_t historyStartSample,
                                            const EventPair& pair,
                                            uint64_t packetNumber,
                                            BeatKind beatKind,
                                            const Config& config);

    static DisplayData buildDisplay(const QVector<float>& processedHistory,
                                    uint64_t historyStartSample,
                                    const QVector<EventPair>& eventPairs,
                                    const Config& config);

    static DisplayData buildDisplay(const QVector<float>& processedHistory,
                                    uint64_t historyStartSample,
                                    const QVector<EventPair>& eventPairs,
                                    const QVector<BeatPacket>& scope2PacketHistory,
                                    const Config& config);

private:
    static void buildScope2Axis(const QVector<BeatPacket>& packets,
                                BeatKind wantedKind,
                                int maxCount,
                                int targetCount,
                                Scope2AxisData* outAxis);

    static QVector<Scope2SequenceData> buildScope2RawSequences(const QVector<BeatPacket>& packets);
    static BeatPacket refreshPacketMeasurements(const BeatPacket& packet, const Config& config);
};

} // namespace AdvancedEventScope
