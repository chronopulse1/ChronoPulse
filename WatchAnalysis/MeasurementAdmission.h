#ifndef CHRONOPULSE_MEASUREMENT_ADMISSION_H
#define CHRONOPULSE_MEASUREMENT_ADMISSION_H

#include "ChronoAnalytics.h"
#include <cmath>

namespace WatchAnalysis
{
// Admission describes how much source history exists, independently of badge
// colour. A noisy but valid, fully populated window remains a complete result.
// The host also checks its no-data/stabilization gate and fresh completed beat.
inline bool isTraceMeasurement(const chrono::Result& result)
{
    return result.valid && !result.rate_warming
        && std::isfinite(result.rate)
        && std::isfinite(result.beat_err_ms) && result.beat_err_ms >= 0.0
        && std::isfinite(result.amplitude_deg) && result.amplitude_deg > 0.0;
}

inline bool isCompleteMeasurement(const chrono::Result& result)
{
    return isTraceMeasurement(result) && result.full_window;
}
} // namespace WatchAnalysis
#endif
