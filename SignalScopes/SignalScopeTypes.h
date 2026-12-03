#pragma once

/*
    SignalScopeTypes.h

    Shared types for the live signal-scope display system.

    The public display names are:

        Raw Signal Scope
        Smoothed Signal Scope
        Event Enhanced Signal Scope
        Rectified Event Enhanced Signal Scope

    The system is intended for live mechanical-watch acoustic visualization.
    These are display signals, not final A/C timing detectors.
*/

#include <cstddef>
#include <cstdint>

namespace signalscope {

enum class SignalDisplay : int {
    RawSignalScope = 0,
    SmoothedSignalScope = 1,
    EventEnhancedSignalScope = 2,
    RectifiedEventEnhancedSignalScope = 3,
    Count = 4
};

enum class EventEnhancedAlgorithm : int {
    /*
        Literal exponential rule:

            rising smoothed signal:
                display current value and reset T

            falling/non-rising smoothed signal:
                display V(T) * exp(-DeltaT / A)

        This is the default.
    */
    ExactExponential = 0,

    /*
        Practical display-safe variant:

            falling/non-rising smoothed signal:
                display max(current smoothed value, decayed hold)

        This prevents the event-enhanced display from dropping below the live
        smoothed envelope. It can look better for UI displays, but it is not
        the literal formula.
    */
    ProtectedExponential = 1
};

struct TracePair {
    float lower = 0.0f;
    float upper = 0.0f;
};

struct SignalScopeSample {
    TracePair display[static_cast<int>(SignalDisplay::Count)];
};

struct SignalScopeColumn {
    float yMin = 0.0f;
    float yMax = 0.0f;
};

struct SignalScopeConfig {
    /*
        Input sample rate. Supported range is 44,100 Hz through 384,000 Hz.
    */
    double sampleRateHz = 48000;

    /*
        Slow live DC-removal time constant. Disable with enableDcBlock=false.
    */
    float dcBlockTimeConstantUs = 250000.0f;

    /*
        Smoothing window for Smoothed Signal Scope and Event Enhanced Signal
        Scope. This is a causal moving average because live display cannot use
        centered lookahead without latency.
    */
    float smoothingWindowUs = 250.0f;

    /*
        The A constant used by Event Enhanced Signal Scope:

            displayed = V(T) * exp(-DeltaT / A)

        Value is in microseconds.

        Good starting points:
            500 us   = sharp / fast decay
            1000 us  = sharp but less abrupt
            1700 us  = practical starting point
            3000 us  = longer visible tail
            5000 us  = heavy smear
    */
    float eventEnhancedAUs = 1700.0f;

    /*
        ExactExponential is the default.
    */
    EventEnhancedAlgorithm eventEnhancedAlgorithm =
        EventEnhancedAlgorithm::ExactExponential;

    /*
        Rectified Event Enhanced Signal Scope uses a shorter smoothing window:
            rectifiedSmoothingWindow = smoothingWindowUs * rectifiedSmoothingMultiplier
    */
    float rectifiedSmoothingMultiplier = 0.5f;

    /*
        Parabolic hold duration for Rectified Event Enhanced Signal Scope.
    */
    float rectifiedParabolicHoldUs = 1600.0f;

    /*
        Optional live DC removal before all display signals.
    */
    bool enableDcBlock = true;

    /*
        Final display-only gain applied after DC removal and before the display
        signal calculations.
    */
    float displayGain = 1.0f;
};

const char *displayShortId(SignalDisplay display);
const char *displayName(SignalDisplay display);
const char *displayDescription(SignalDisplay display);

bool isSupportedSampleRate(double sampleRateHz);

} // namespace signalscope
