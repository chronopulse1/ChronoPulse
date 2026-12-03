#pragma once

/*
    StreamingSignalScopeProcessor.h

    Live block processor for the four signal-scope displays.

    This class is pure C++ and has no Qt dependency. It can run in your audio
    processing layer and feed either QImage or removed legacy plot widgets.

    Realtime behavior:
        - allocate during initialize()
        - no allocation inside processBlock()
        - state preserved across blocks
        - block sizes may vary
*/

#include "SignalScopeTypes.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace signalscope {

class StreamingSignalScopeProcessor {
public:
    StreamingSignalScopeProcessor() = default;
    ~StreamingSignalScopeProcessor() = default;

    StreamingSignalScopeProcessor(const StreamingSignalScopeProcessor &) = delete;
    StreamingSignalScopeProcessor &operator=(const StreamingSignalScopeProcessor &) = delete;

    bool initialize(const SignalScopeConfig &config);
    void reset();

    bool isInitialized() const { return m_initialized; }

    const SignalScopeConfig &config() const { return m_config; }

    /*
        Change sample rate while preserving the rest of the current
        configuration.

        Changing sample rate changes all time-based coefficients and moving
        average buffer lengths, so this function reinitializes the processor and
        clears live filter history. It is equivalent to:

            SignalScopeConfig c = config();
            c.sampleRateHz = newRate;
            initialize(c);

        Return false if the sample rate is outside the supported range.
    */
    bool setSampleRateHz(double sampleRateHz);
    std::uint64_t absoluteSampleIndex() const { return m_absoluteSampleIndex; }

    /*
        Process one live PCM block.

        input:
            mono float PCM samples

        output:
            caller-owned array with at least sampleCount entries

        Return:
            false if not initialized or arguments are invalid.
    */
    bool processBlock(const float *input,
                      std::size_t sampleCount,
                      SignalScopeSample *output);

    /*
        Dynamic setter for the A constant used by Event Enhanced Signal Scope.

        This recalculates the per-sample exponential coefficient immediately.
        Do not call concurrently with processBlock() from another thread.
    */
    bool setEventEnhancedAUs(float aUs);

    /*
        Dynamic setter for exact/protected Event Enhanced behavior.

        For perfect visual A/B comparisons, call reset() after changing this.
        For ordinary UI use, changing between blocks is sufficient.
    */
    bool setEventEnhancedAlgorithm(EventEnhancedAlgorithm algorithm);

    /*
        Recompute display min/max columns from already-processed samples.
        Useful for QImage columns or any filled waveform renderer.
    */
    static bool makeColumns(const SignalScopeSample *samples,
                            std::size_t sampleCount,
                            SignalDisplay display,
                            SignalScopeColumn *columns,
                            std::size_t columnCount);

private:
    static std::size_t usToSamples(float us,
                                   double sampleRateHz,
                                   std::size_t minimum);

    float pushMovingAverage(std::vector<float> &ring,
                            std::size_t &position,
                            std::size_t &count,
                            double &sum,
                            float value);

    float processEventEnhanced(float smoothedValue);
    float processRectifiedEnhanced(float rectifiedSmoothedValue);
    void recomputeCoefficients();

    SignalScopeConfig m_config;
    bool m_initialized = false;

    float m_dcEstimate = 0.0f;
    float m_dcAlpha = 0.0f;

    std::size_t m_smoothingWindowSamples = 1;
    std::size_t m_rectifiedSmoothingWindowSamples = 1;
    std::size_t m_rectifiedHoldSamples = 1;

    std::vector<float> m_smoothingRing;
    std::vector<float> m_rectifiedSmoothingRing;

    std::size_t m_smoothingRingPos = 0;
    std::size_t m_rectifiedSmoothingRingPos = 0;
    std::size_t m_smoothingRingCount = 0;
    std::size_t m_rectifiedSmoothingRingCount = 0;

    double m_smoothingSum = 0.0;
    double m_rectifiedSmoothingSum = 0.0;

    float m_eventDecayPerSample = 1.0f;
    float m_eventLastInput = 0.0f;
    float m_eventHeldValue = 0.0f;
    std::size_t m_eventSamplesSinceHold = 0;

    float m_rectifiedLastInput = 0.0f;
    float m_rectifiedHeldValue = 0.0f;
    std::size_t m_rectifiedSamplesSinceHold = 0;

    std::uint64_t m_absoluteSampleIndex = 0;
};

} // namespace signalscope
