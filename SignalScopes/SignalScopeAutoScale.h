#pragma once

/*
    SignalScopeAutoScale.h

    Small, Qt-independent helper for Signal Scope vertical auto scaling.

    The Advanced Event Scope derives its Y scale from the waveform currently
    being displayed. Signal Scopes use the same peak-driven idea, with two
    additions that make a continuously updating live display easier to read:

      - immediate expansion so a newly larger signal is never visually clipped;
      - hysteresis plus a gradual release so small peak changes do not make the
        graph pump vertically from packet to packet.

    This helper intentionally has no absolute maximum full-scale value. The
    displayed range follows the data, including signals larger than 0.5 in
    normalized PCM units. Vertical zoom is applied separately by the adapter.
*/

#include <algorithm>
#include <cmath>

namespace signalscope {

inline double nextAutoAmplitudeFullScale(double observedPeak,
                                         double currentFullScale,
                                         double headroom,
                                         double minimumFullScale,
                                         double release,
                                         double hysteresis) noexcept
{
    const double safePeak = std::isfinite(observedPeak)
        ? std::max(0.0, observedPeak)
        : 0.0;
    const double safeHeadroom = std::isfinite(headroom)
        ? std::max(1.0, headroom)
        : 1.0;
    const double safeMinimum = std::isfinite(minimumFullScale)
        ? std::max(1.0e-12, minimumFullScale)
        : 1.0e-12;

    const double target = std::max(safeMinimum, safePeak * safeHeadroom);

    if (!std::isfinite(currentFullScale) || currentFullScale <= 0.0) {
        return target;
    }

    // Expand immediately so larger incoming peaks cannot be clipped by a
    // stale Y scale from the preceding packet.
    if (target >= currentFullScale) {
        return target;
    }

    // Ignore small downward changes. This is the hysteresis band that keeps a
    // steady signal from visibly breathing as individual beat peaks vary.
    const double safeHysteresis = std::clamp(hysteresis, 0.0, 0.95);
    if (target >= currentFullScale * (1.0 - safeHysteresis)) {
        return currentFullScale;
    }

    // Contract smoothly toward the new peak-derived target. release=1 snaps
    // immediately; release=0 holds the existing scale indefinitely.
    const double alpha = std::clamp(release, 0.0, 1.0);
    return currentFullScale + (target - currentFullScale) * alpha;
}

} // namespace signalscope
