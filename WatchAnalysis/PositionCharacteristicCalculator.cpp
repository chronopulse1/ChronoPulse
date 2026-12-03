#include "PositionCharacteristicCalculator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kReferenceAmplitudeDegrees = 270.0;
constexpr double kMinimumUsableDenominator = 1.0e-6;
constexpr double kMinimumDirectionalMagnitude = 1.0e-9;

QString normalizedPosition(const QString& position)
{
    return position.trimmed().toUpper();
}

const WatchPositionStatistics* findValidPosition(
    const QVector<WatchPositionStatistics>& statistics,
    const QString& position)
{
    const QString wanted = normalizedPosition(position);
    const auto it = std::find_if(
        statistics.cbegin(), statistics.cend(),
        [&wanted](const WatchPositionStatistics& value)
        {
            return value.sampleCount > 0
                && normalizedPosition(value.position) == wanted
                && std::isfinite(value.averageRateSecondsPerDay)
                && std::isfinite(value.averageAmplitudeDegrees)
                && value.averageAmplitudeDegrees > 0.0;
        });

    return it == statistics.cend() ? nullptr : &(*it);
}

// First-order Bessel function J1(x), evaluated by its power series:
//
//   J1(x) = sum[k=0..inf] (-1)^k (x/2)^(2k+1) / (k! (k+1)!)
//
// Watch balance amplitudes normally keep x within about 0..2*pi, where this
// series converges quickly and avoids platform differences in support for
// std::cyl_bessel_j (not uniform across all supported Qt toolchains).
double besselJ1(double x)
{
    if (!std::isfinite(x))
        return std::numeric_limits<double>::quiet_NaN();

    const long double xl = static_cast<long double>(x);
    long double term = xl / 2.0L;
    long double sum = term;

    for (int k = 1; k < 80; ++k)
    {
        term *= -(xl * xl / 4.0L)
              / (static_cast<long double>(k)
                 * static_cast<long double>(k + 1));
        sum += term;

        const long double scale = std::max(1.0L, std::abs(sum));
        if (std::abs(term)
            <= 8.0L * std::numeric_limits<long double>::epsilon() * scale)
        {
            break;
        }
    }

    return static_cast<double>(sum);
}

double wrapDegrees360(double degrees)
{
    double wrapped = std::fmod(degrees, 360.0);
    if (wrapped < 0.0)
        wrapped += 360.0;
    return wrapped;
}
}

namespace WatchAnalysis
{

double poiseAmplitudeFactor(double amplitudeDegrees)
{
    if (!std::isfinite(amplitudeDegrees) || amplitudeDegrees <= 0.0)
        return std::numeric_limits<double>::quiet_NaN();

    const double amplitudeRadians = amplitudeDegrees * kPi / 180.0;
    const double referenceRadians =
        kReferenceAmplitudeDegrees * kPi / 180.0;

    const double response = besselJ1(amplitudeRadians) / amplitudeRadians;
    const double referenceResponse =
        besselJ1(referenceRadians) / referenceRadians;

    if (!std::isfinite(response)
        || !std::isfinite(referenceResponse)
        || std::abs(referenceResponse) < kMinimumUsableDenominator)
    {
        return std::numeric_limits<double>::quiet_NaN();
    }

    return response / referenceResponse;
}

DvmPhiResult calculateDvmPhi(
    const QVector<WatchPositionStatistics>& statistics)
{
    DvmPhiResult result;

    // The four cardinal vertical positions, named by the uppermost dial mark:
    //   3H = CU, 6H = CL, 9H = CD, 12H = CR.
    const WatchPositionStatistics* cr = findValidPosition(statistics, QStringLiteral("CR"));
    const WatchPositionStatistics* cd = findValidPosition(statistics, QStringLiteral("CD"));
    const WatchPositionStatistics* cl = findValidPosition(statistics, QStringLiteral("CL"));
    const WatchPositionStatistics* cu = findValidPosition(statistics, QStringLiteral("CU"));
    if (!cr || !cd || !cl || !cu)
        return result;

    const double fCr = poiseAmplitudeFactor(cr->averageAmplitudeDegrees);
    const double fCd = poiseAmplitudeFactor(cd->averageAmplitudeDegrees);
    const double fCl = poiseAmplitudeFactor(cl->averageAmplitudeDegrees);
    const double fCu = poiseAmplitudeFactor(cu->averageAmplitudeDegrees);
    if (!std::isfinite(fCr) || !std::isfinite(fCd)
        || !std::isfinite(fCl) || !std::isfinite(fCu))
    {
        return result;
    }

    const double horizontalDenominator = fCr + fCl;
    const double verticalDenominator = fCd + fCu;
    if (std::abs(horizontalDenominator) < kMinimumUsableDenominator
        || std::abs(verticalDenominator) < kMinimumUsableDenominator)
    {
        // Near the approximately 220-degree zero of J1(A)/A, the poise
        // contribution carries too little information for a stable solution.
        return result;
    }

    // P and Q are the two orthogonal half-range components normalized to
    // 270 degrees amplitude.  The signs are chosen so atan2(Q, P) gives the
    // crown angle of the minimum rate contribution, measured from CR (12H).
    const double p =
        (cl->averageRateSecondsPerDay - cr->averageRateSecondsPerDay)
        / horizontalDenominator;
    const double q =
        (cu->averageRateSecondsPerDay - cd->averageRateSecondsPerDay)
        / verticalDenominator;

    const double directionalMagnitude = std::hypot(p, q);
    result.dvmSecondsPerDay = 2.0 * directionalMagnitude;
    result.valid = std::isfinite(result.dvmSecondsPerDay);

    if (result.valid && directionalMagnitude > kMinimumDirectionalMagnitude)
    {
        result.phiDegrees = wrapDegrees360(
            std::atan2(q, p) * 180.0 / kPi);
        result.phiValid = std::isfinite(result.phiDegrees);
    }

    return result;
}

} // namespace WatchAnalysis
