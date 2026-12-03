#ifndef POSITIONCHARACTERISTICCALCULATOR_H
#define POSITIONCHARACTERISTICCALCULATOR_H

#include <QVector>

#include "WatchDatabase.h"

namespace WatchAnalysis
{

// Balance centre-of-gravity (dynamic-poise) characteristic values.
// DVm is the theoretical maximum peak-to-peak vertical rate difference at
// 270 degrees amplitude.  Phi is the crown angle, measured clockwise from
// CR (12H), at which the fitted centre-of-gravity rate contribution is lowest.
struct DvmPhiResult
{
    bool valid = false;
    bool phiValid = false;
    double dvmSecondsPerDay = 0.0;
    double phiDegrees = 0.0;
};

DvmPhiResult calculateDvmPhi(
    const QVector<WatchPositionStatistics>& statistics);

// Exposed for documentation, diagnostics, and future tests.  The returned
// value is the J1(A)/A poise response normalized to 1.0 at 270 degrees.
double poiseAmplitudeFactor(double amplitudeDegrees);

} // namespace WatchAnalysis

#endif // POSITIONCHARACTERISTICCALCULATOR_H
