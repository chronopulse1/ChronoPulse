#include "StreamingSignalScopeProcessor.h"

#include <algorithm>
#include <cmath>

namespace signalscope {

const char *displayShortId(SignalDisplay display) {
    switch (display) {
        case SignalDisplay::RawSignalScope: return "raw";
        case SignalDisplay::SmoothedSignalScope: return "smoothed";
        case SignalDisplay::EventEnhancedSignalScope: return "event_enhanced";
        case SignalDisplay::RectifiedEventEnhancedSignalScope: return "rectified_event_enhanced";
        default: return "?";
    }
}

const char *displayName(SignalDisplay display) {
    switch (display) {
        case SignalDisplay::RawSignalScope:
            return "Raw Signal Scope";
        case SignalDisplay::SmoothedSignalScope:
            return "Smoothed Signal Scope";
        case SignalDisplay::EventEnhancedSignalScope:
            return "Event Enhanced Signal Scope";
        case SignalDisplay::RectifiedEventEnhancedSignalScope:
            return "Rectified Event Enhanced Signal Scope";
        default:
            return "?";
    }
}

const char *displayDescription(SignalDisplay display) {
    switch (display) {
        case SignalDisplay::RawSignalScope:
            return "Signed live signal after optional DC removal.";
        case SignalDisplay::SmoothedSignalScope:
            return "Rectified raw signal through a causal moving average, mirrored around zero.";
        case SignalDisplay::EventEnhancedSignalScope:
            return "Smoothed envelope with configurable exponential falling-edge enhancement.";
        case SignalDisplay::RectifiedEventEnhancedSignalScope:
            return "One-sided rectified envelope with shorter smoothing and parabolic enhancement.";
        default:
            return "Unknown display.";
    }
}

bool isSupportedSampleRate(double sampleRateHz) {
    return std::isfinite(sampleRateHz) && sampleRateHz >= 44100.0 && sampleRateHz <= 384000.0;
}

std::size_t StreamingSignalScopeProcessor::usToSamples(float us,
                                                       double sampleRateHz,
                                                       std::size_t minimum) {
    const double samples = (static_cast<double>(us) *
                            static_cast<double>(sampleRateHz)) / 1000000.0;
    return std::max<std::size_t>(minimum, static_cast<std::size_t>(samples + 0.5));
}

bool StreamingSignalScopeProcessor::initialize(const SignalScopeConfig &config) {
    if (!isSupportedSampleRate(config.sampleRateHz)) {
        return false;
    }

    m_config = config;

    if (m_config.rectifiedSmoothingMultiplier <= 0.0f) {
        m_config.rectifiedSmoothingMultiplier = 0.5f;
    }

    if (m_config.displayGain == 0.0f) {
        m_config.displayGain = 1.0f;
    }

    if (m_config.eventEnhancedAUs < 1.0f) {
        m_config.eventEnhancedAUs = 1.0f;
    }

    m_smoothingWindowSamples =
        usToSamples(m_config.smoothingWindowUs,
                    m_config.sampleRateHz,
                    1);

    m_rectifiedSmoothingWindowSamples =
        usToSamples(m_config.smoothingWindowUs *
                        m_config.rectifiedSmoothingMultiplier,
                    m_config.sampleRateHz,
                    1);

    m_rectifiedHoldSamples =
        usToSamples(m_config.rectifiedParabolicHoldUs,
                    m_config.sampleRateHz,
                    1);

    m_smoothingRing.assign(m_smoothingWindowSamples, 0.0f);
    m_rectifiedSmoothingRing.assign(m_rectifiedSmoothingWindowSamples, 0.0f);

    recomputeCoefficients();

    m_initialized = true;
    reset();
    return true;
}

bool StreamingSignalScopeProcessor::setSampleRateHz(double sampleRateHz) {
    if (!isSupportedSampleRate(sampleRateHz)) {
        return false;
    }

    SignalScopeConfig newConfig = m_initialized ? m_config : SignalScopeConfig{};
    newConfig.sampleRateHz = sampleRateHz;

    /*
        initialize() recomputes coefficients, resizes time-based buffers, and
        clears live history through reset(). This is intentional because old
        moving-average state is not valid after sample-rate changes.
    */
    return initialize(newConfig);
}


void StreamingSignalScopeProcessor::reset() {
    if (!m_initialized) {
        return;
    }

    std::fill(m_smoothingRing.begin(), m_smoothingRing.end(), 0.0f);
    std::fill(m_rectifiedSmoothingRing.begin(), m_rectifiedSmoothingRing.end(), 0.0f);

    m_dcEstimate = 0.0f;

    m_smoothingRingPos = 0;
    m_rectifiedSmoothingRingPos = 0;
    m_smoothingRingCount = 0;
    m_rectifiedSmoothingRingCount = 0;
    m_smoothingSum = 0.0;
    m_rectifiedSmoothingSum = 0.0;

    m_eventLastInput = 0.0f;
    m_eventHeldValue = 0.0f;
    m_eventSamplesSinceHold = 0;

    m_rectifiedLastInput = 0.0f;
    m_rectifiedHeldValue = 0.0f;
    m_rectifiedSamplesSinceHold = m_rectifiedHoldSamples;

    m_absoluteSampleIndex = 0;
}

void StreamingSignalScopeProcessor::recomputeCoefficients() {
    const float dtSeconds = 1.0f / static_cast<float>(m_config.sampleRateHz);

    const float dcTauSeconds =
        std::max(m_config.dcBlockTimeConstantUs, 1.0f) / 1000000.0f;
    m_dcAlpha = 1.0f - std::exp(-dtSeconds / dcTauSeconds);

    const float eventTauSeconds =
        std::max(m_config.eventEnhancedAUs, 1.0f) / 1000000.0f;
    m_eventDecayPerSample = std::exp(-dtSeconds / eventTauSeconds);
}

bool StreamingSignalScopeProcessor::setEventEnhancedAUs(float aUs) {
    if (!m_initialized) {
        return false;
    }

    if (aUs < 1.0f) {
        aUs = 1.0f;
    }

    m_config.eventEnhancedAUs = aUs;
    recomputeCoefficients();
    return true;
}

bool StreamingSignalScopeProcessor::setEventEnhancedAlgorithm(EventEnhancedAlgorithm algorithm) {
    if (!m_initialized) {
        return false;
    }

    if (algorithm != EventEnhancedAlgorithm::ExactExponential &&
        algorithm != EventEnhancedAlgorithm::ProtectedExponential) {
        return false;
    }

    m_config.eventEnhancedAlgorithm = algorithm;
    return true;
}

float StreamingSignalScopeProcessor::pushMovingAverage(std::vector<float> &ring,
                                                       std::size_t &position,
                                                       std::size_t &count,
                                                       double &sum,
                                                       float value) {
    if (ring.empty() || ring.size() == 1) {
        return value;
    }

    if (count < ring.size()) {
        ring[position] = value;
        sum += static_cast<double>(value);
        position = (position + 1u) % ring.size();
        ++count;
    } else {
        sum -= static_cast<double>(ring[position]);
        ring[position] = value;
        sum += static_cast<double>(value);
        position = (position + 1u) % ring.size();
    }

    return static_cast<float>(sum / static_cast<double>(count));
}

float StreamingSignalScopeProcessor::processEventEnhanced(float smoothedValue) {
    float out = smoothedValue;

    if (m_config.eventEnhancedAlgorithm == EventEnhancedAlgorithm::ExactExponential) {
        /*
            Exact exponential algorithm.

            When the smoothed envelope rises, follow it immediately and set
            V(T). When it falls or remains flat, display:

                V(T) * exp(-DeltaT / A)

            Because this is a streaming implementation, repeated multiplication
            by exp(-dt/A) is equivalent to exp(-N*dt/A).
        */
        const bool firstSampleAfterReset = (m_absoluteSampleIndex == 0);

        if (firstSampleAfterReset || smoothedValue > m_eventLastInput) {
            m_eventHeldValue = smoothedValue;
            m_eventSamplesSinceHold = 0;
            out = smoothedValue;
        } else {
            ++m_eventSamplesSinceHold;
            m_eventHeldValue *= m_eventDecayPerSample;
            out = m_eventHeldValue;
        }
    } else {
        /*
            Protected display algorithm.

            Same exponential falling hold, but the output is not allowed to drop
            below the current smoothed envelope.
        */
        if (smoothedValue >= m_eventLastInput || smoothedValue >= m_eventHeldValue) {
            m_eventHeldValue = smoothedValue;
            m_eventSamplesSinceHold = 0;
            out = smoothedValue;
        } else {
            ++m_eventSamplesSinceHold;
            m_eventHeldValue *= m_eventDecayPerSample;
            out = std::max(m_eventHeldValue, smoothedValue);
        }
    }

    m_eventLastInput = smoothedValue;
    return out;
}

float StreamingSignalScopeProcessor::processRectifiedEnhanced(float rectifiedSmoothedValue) {
    float out = rectifiedSmoothedValue;

    if (rectifiedSmoothedValue >= m_rectifiedLastInput ||
        rectifiedSmoothedValue >= m_rectifiedHeldValue) {
        m_rectifiedHeldValue = rectifiedSmoothedValue;
        m_rectifiedSamplesSinceHold = 0;
        out = rectifiedSmoothedValue;
    } else {
        float parabolic = 0.0f;

        if (m_rectifiedSamplesSinceHold < m_rectifiedHoldSamples) {
            const float u = static_cast<float>(m_rectifiedSamplesSinceHold) /
                            static_cast<float>(m_rectifiedHoldSamples);
            parabolic = m_rectifiedHeldValue * (1.0f - u * u);
        }

        out = std::max(parabolic, rectifiedSmoothedValue);

        if (m_rectifiedSamplesSinceHold < m_rectifiedHoldSamples) {
            ++m_rectifiedSamplesSinceHold;
        }
    }

    m_rectifiedLastInput = rectifiedSmoothedValue;
    return out;
}

bool StreamingSignalScopeProcessor::processBlock(const float *input,
                                                 std::size_t sampleCount,
                                                 SignalScopeSample *output) {
    if (!m_initialized || !input || !output) {
        return false;
    }

    for (std::size_t i = 0; i < sampleCount; ++i) {
        float sample = input[i];

        if (m_config.enableDcBlock) {
            m_dcEstimate += m_dcAlpha * (sample - m_dcEstimate);
            sample -= m_dcEstimate;
        }

        sample *= m_config.displayGain;

        auto &raw = output[i].display[static_cast<int>(SignalDisplay::RawSignalScope)];
        raw.lower = sample;
        raw.upper = sample;

        const float rectified = std::fabs(sample);

        const float smoothed =
            pushMovingAverage(m_smoothingRing,
                              m_smoothingRingPos,
                              m_smoothingRingCount,
                              m_smoothingSum,
                              rectified);

        auto &smooth = output[i].display[static_cast<int>(SignalDisplay::SmoothedSignalScope)];
        smooth.lower = -smoothed;
        smooth.upper = smoothed;

        const float eventEnhanced = processEventEnhanced(smoothed);

        auto &event = output[i].display[static_cast<int>(SignalDisplay::EventEnhancedSignalScope)];
        event.lower = -eventEnhanced;
        event.upper = eventEnhanced;

        const float rectifiedSmoothed =
            pushMovingAverage(m_rectifiedSmoothingRing,
                              m_rectifiedSmoothingRingPos,
                              m_rectifiedSmoothingRingCount,
                              m_rectifiedSmoothingSum,
                              rectified);

        const float rectifiedEnhanced = processRectifiedEnhanced(rectifiedSmoothed);

        auto &rect = output[i].display[static_cast<int>(SignalDisplay::RectifiedEventEnhancedSignalScope)];
        rect.lower = 0.0f;
        rect.upper = rectifiedEnhanced;

        ++m_absoluteSampleIndex;
    }

    return true;
}

bool StreamingSignalScopeProcessor::makeColumns(const SignalScopeSample *samples,
                                                std::size_t sampleCount,
                                                SignalDisplay display,
                                                SignalScopeColumn *columns,
                                                std::size_t columnCount) {
    if (!samples || !columns || sampleCount == 0 || columnCount == 0) {
        return false;
    }

    const int displayIndex = static_cast<int>(display);
    if (displayIndex < 0 || displayIndex >= static_cast<int>(SignalDisplay::Count)) {
        return false;
    }

    for (std::size_t x = 0; x < columnCount; ++x) {
        std::size_t s0 = (x * sampleCount) / columnCount;
        std::size_t s1 = ((x + 1u) * sampleCount) / columnCount;

        if (s1 <= s0) {
            s1 = s0 + 1u;
        }

        if (s1 > sampleCount) {
            s1 = sampleCount;
        }

        float ymin = 1.0e30f;
        float ymax = -1.0e30f;

        for (std::size_t i = s0; i < s1; ++i) {
            const TracePair &trace = samples[i].display[displayIndex];
            ymin = std::min(ymin, trace.lower);
            ymin = std::min(ymin, trace.upper);
            ymax = std::max(ymax, trace.lower);
            ymax = std::max(ymax, trace.upper);
        }

        columns[x].yMin = ymin;
        columns[x].yMax = ymax;
    }

    return true;
}

} // namespace signalscope
