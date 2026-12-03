#ifndef TOURBILLONPOLARPOSITIONS_H
#define TOURBILLONPOLARPOSITIONS_H

#include <QString>

#include <array>

namespace TourbillonPolar
{

/*
 * Tourbillon Polar uses only the four cardinal vertical watch orientations.
 * This shared contract is consumed by both MainWindow and the Polar widget so
 * UI population, right-rail filtering, synchronization, and run validation
 * cannot diverge as the feature evolves.
 */
inline constexpr std::array<const char*, 4> kVerticalCardinalPositions{
    "CU", "CR", "CD", "CL"
};

inline bool isVerticalCardinalPosition(const QString& position)
{
    const QString normalized = position.trimmed().toUpper();
    for (const char* allowed : kVerticalCardinalPositions)
    {
        if (normalized == QString::fromLatin1(allowed))
            return true;
    }
    return false;
}

} // namespace TourbillonPolar

#endif // TOURBILLONPOLARPOSITIONS_H
