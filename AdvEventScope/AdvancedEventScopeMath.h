#pragma once

/**
 * @file AdvancedEventScopeMath.h
 * @brief Math helpers for Advanced Event Scope.
 *
 * Important amplitude convention:
 *   T1 is the A-to-C time in seconds.
 *   BPH is beats per hour.
 *   LiftAngle is degrees.
 *
 * The requested MainWindow::Amplitude() equation is preserved exactly in
 * AdvancedEventScopeAmplitudeExact().  The safe wrapper validates inputs
 * before calling it so the UI never displays NaN/Inf values.
 */

#include <cmath>

#ifndef M_PI
#define M_PI 3.141592653589793238462643383279502884
#endif

inline double AdvancedEventScopeAmplitudeExact(double LiftAngle, double T1, double BPH)
{
    double Amplitude;
    //Amplitude=(3600.00*LiftAngle)/(T1*M_PI*BPH);    // Other Equation 1
    //Amplitude=(LiftAngle*(7200.0/BPH))/(2*M_PI*T1); // Other Equation 2
    Amplitude=0.5*LiftAngle/sin((M_PI*T1)/(7200.0/BPH));
    return(Amplitude);
}

inline bool AdvancedEventScopeComputeAmplitudeDegrees(double liftAngleDegrees,
                                                             double t1Seconds,
                                                             double bph,
                                                             double* outAmplitudeDegrees)
{
    if (!outAmplitudeDegrees) {
        return false;
    }

    *outAmplitudeDegrees = 0.0;

    if (liftAngleDegrees <= 0.0 || t1Seconds <= 0.0 || bph <= 0.0) {
        return false;
    }

    const double beatHalfPeriodSeconds = 7200.0 / bph;
    if (beatHalfPeriodSeconds <= 0.0 || !std::isfinite(beatHalfPeriodSeconds)) {
        return false;
    }

    const double denominator = std::sin((M_PI * t1Seconds) / beatHalfPeriodSeconds);
    if (std::abs(denominator) < 1.0e-12) {
        return false;
    }

    const double amp = AdvancedEventScopeAmplitudeExact(liftAngleDegrees, t1Seconds, bph);
    if (!std::isfinite(amp)) {
        return false;
    }

    *outAmplitudeDegrees = amp;
    return true;
}
