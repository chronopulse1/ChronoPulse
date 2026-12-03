#pragma once

/*
    SignalScopeTimegrapherFourQImageAdapter.h

    TimeGrapher-specific adapter for the four-QImage Signal Scope display.

    This is the equivalent of the BeatScope TimeGrapher adapter style, but for
    signal scopes. The important difference from earlier versions is that this
    adapter consumes the raw PCM window released by tg_process():

        tg_result_t::processed_pcm_raw
        tg_result_t::processed_pcm_raw_len
        tg_result_t::processed_pcm_start_sample

    It intentionally does NOT consume mInputBlock directly. The detector result
    window is already aligned with processed_pcm and detector events by the
    TimeGrapher release watermark.

    Data flow:

        tg_process(...)
            -> tg_result_t r
            -> SignalScopeTimegrapherFourQImageAdapter::appendResult(r)
            -> SignalScopeFourQImageAdapter
            -> four SignalScopeQImageWidget instances
*/

#include "SignalScopeFourQImageAdapter.h"

extern "C" {
#include "Timegrapher.h"
}

namespace signalscope {

class SignalScopeTimegrapherFourQImageAdapter {
public:
    using Options = SignalScopeFourQImageAdapter::Options;

    struct PacketAssemblyOptions {
        /*
            Assemble a complete multi-beat packet before drawing so the whole
            QImage is filled with continuous signal columns instead of showing
            only the most recently released partial block.

            Default behavior builds a sliding 2-beat packet and advances by
            one beat each update:

                packet 0: [A0, A2)
                packet 1: [A1, A3)
                packet 2: [A2, A4)

            Only the first A/C pair of the packet is forwarded as display
            trigger/alignment information so the widget does not clear again at
            the second beat boundary.
        */
        bool enabled = true;
        int packetBeatCount = 2;
        int packetAdvanceBeats = 1;

        /*
            Extra window context expressed in beat fractions.

            Example:
                packetBeatCount = 2
                preRollBeatFraction = 0.10
                postRollBeatFraction = 0.10

            means the screen spans:
                0.10 beat before A0
                2.00 beats from A0 to A2
                0.10 beat after A2

            This helps the screen stay filled edge-to-edge with signal context.
        */
        double preRollBeatFraction = 0.10;
        double postRollBeatFraction = 0.10;

        /*
            Fixed TimeGrapher signal-scope window.

            When enabled, each rendered packet starts at A and spans exactly
            fixedVisibleTimeMs. This matches the QImage fixed 0..400 ms axis
            and keeps all four graphs on the same horizontal scale.
        */
        bool fixedVisibleTimeWindowEnabled = true;
        double fixedVisibleTimeMs = 400.0;
    };

    void setOptions(const Options &options);
    const Options &options() const { return m_adapter.options(); }

    void setColorTheme(const SignalScopeColorTheme &theme);
    const SignalScopeColorTheme &colorTheme() const { return m_adapter.colorTheme(); }

    void setPacketAssemblyOptions(const PacketAssemblyOptions &options) { m_packetOptions = options; }
    const PacketAssemblyOptions &packetAssemblyOptions() const { return m_packetOptions; }

    /*
        Set the fixed X-axis visible window used by both the QImage axis and
        the TimeGrapher packet assembly. This is called by the Time Range
        buttons only. Zoom is vertical/Y only and does not call this.
    */
    void setFixedVisibleTimeMs(double visibleTimeMs);
    double fixedVisibleTimeMs() const { return m_packetOptions.fixedVisibleTimeMs; }

    void attachWidgets(SignalScopeQImageWidget *rawWidget,
                       SignalScopeQImageWidget *smoothedWidget,
                       SignalScopeQImageWidget *eventEnhancedWidget,
                       SignalScopeQImageWidget *rectifiedEventEnhancedWidget);

    bool reset(double sampleRateHz, QString *errorMessage = nullptr);
    bool setSampleRateHz(double sampleRateHz,
                         QString *errorMessage = nullptr);

    void resetDisplays();

    bool isReady() const { return m_adapter.isReady(); }
    double sampleRateHz() const { return m_adapter.sampleRateHz(); }

    /*
        Consume one tg_result_t returned by tg_process() or tg_flush().

        Required fields:
            result.processed_pcm_raw
            result.processed_pcm_raw_len
            result.processed_pcm_start_sample

        If processed_pcm_raw_len is zero, this is treated as a valid no-op.
    */
    bool appendResult(const tg_result_t &result,
                      QString *errorMessage = nullptr);

    bool setEventEnhancedAUs(float aUs, QString *errorMessage = nullptr);
    bool setEventEnhancedAlgorithm(EventEnhancedAlgorithm algorithm,
                                   QString *errorMessage = nullptr);

    SignalScopeFourQImageAdapter &innerAdapter() { return m_adapter; }
    const SignalScopeFourQImageAdapter &innerAdapter() const { return m_adapter; }

private:
    void clearPacketAssemblyState();
    bool appendRawPcmWindow(const float *pcm,
                            qsizetype sampleCount,
                            std::uint64_t firstSampleIndex);
    void appendDisplayEvents(const std::vector<DisplayEvent> &events);
    bool tryEmitAssembledPackets(QString *errorMessage);

    SignalScopeFourQImageAdapter m_adapter;
    PacketAssemblyOptions m_packetOptions;
    std::vector<float> m_pcmBuffer;
    std::uint64_t m_pcmBufferFirstSampleIndex = 0;
    bool m_havePcmBuffer = false;
    std::vector<DisplayEvent> m_eventBuffer;
    double m_lastBeatPeriodSeconds = 0.0;
};

} // namespace signalscope

/* Convenience alias for non-namespaced use in MainWindow.h if desired. */
using SignalScopeTimegrapherFourQImageAdapter =
    signalscope::SignalScopeTimegrapherFourQImageAdapter;
