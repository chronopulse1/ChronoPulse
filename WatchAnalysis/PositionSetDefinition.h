#ifndef POSITIONSETDEFINITION_H
#define POSITIONSETDEFINITION_H

#include <QString>
#include <QStringList>

namespace WatchAnalysis
{

// One authoritative description of every supported watch-position set.
// Keeping the membership and analytical capabilities here prevents the UI,
// Radar Display, Reg Pins, trace selectors, and exports from drifting apart.
struct PositionSetDefinition
{
    int mode = 6;
    QString displayName;
    QStringList positions;
    QStringList horizontalPositions;
    QStringList verticalPositions;
    bool supportsRegPinsRecommendation = true;
    bool supportsDvmPhi = true;
    QString regPinsUnavailableReason;
};

inline bool isSupportedPositionMode(int mode)
{
    return mode == 3 || mode == 5 || mode == 6 || mode == 10;
}

inline int normalizePositionMode(int mode, int fallbackMode = 6)
{
    if (isSupportedPositionMode(mode))
        return mode;
    return isSupportedPositionMode(fallbackMode) ? fallbackMode : 6;
}

inline const PositionSetDefinition& positionSetDefinition(int mode)
{
    static const PositionSetDefinition threePositionSet = {
        3,
        QStringLiteral("3 positions"),
        { QStringLiteral("DU"), QStringLiteral("CD"), QStringLiteral("CL") },
        { QStringLiteral("DU") },
        { QStringLiteral("CD"), QStringLiteral("CL") },
        false,
        false,
        QStringLiteral(
            "Reg Pins is not computed for the 3-position set because the "
            "regulator-pin method requires both DU and DD to establish a Dial "
            "range. DD is not measured in this set.")
    };

    static const PositionSetDefinition fivePositionSet = {
        5,
        QStringLiteral("5 positions"),
        { QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
          QStringLiteral("CD"), QStringLiteral("CU") },
        { QStringLiteral("DU"), QStringLiteral("DD") },
        { QStringLiteral("CL"), QStringLiteral("CD"), QStringLiteral("CU") },
        true,
        false,
        QString()
    };

    static const PositionSetDefinition sixPositionSet = {
        6,
        QStringLiteral("6 positions"),
        { QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
          QStringLiteral("CD"), QStringLiteral("CR"), QStringLiteral("CU") },
        { QStringLiteral("DU"), QStringLiteral("DD") },
        { QStringLiteral("CL"), QStringLiteral("CD"),
          QStringLiteral("CR"), QStringLiteral("CU") },
        true,
        true,
        QString()
    };

    static const PositionSetDefinition tenPositionSet = {
        10,
        QStringLiteral("10 positions"),
        { QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
          QStringLiteral("CD-"), QStringLiteral("CD"), QStringLiteral("CD+"),
          QStringLiteral("CR"), QStringLiteral("CU+"), QStringLiteral("CU"),
          QStringLiteral("CU-") },
        { QStringLiteral("DU"), QStringLiteral("DD") },
        { QStringLiteral("CL"), QStringLiteral("CD-"), QStringLiteral("CD"),
          QStringLiteral("CD+"), QStringLiteral("CR"), QStringLiteral("CU+"),
          QStringLiteral("CU"), QStringLiteral("CU-") },
        true,
        true,
        QString()
    };

    switch (normalizePositionMode(mode))
    {
        case 3:  return threePositionSet;
        case 5:  return fivePositionSet;
        case 10: return tenPositionSet;
        case 6:
        default: return sixPositionSet;
    }
}

inline QString positionSetDescription(int mode)
{
    const PositionSetDefinition& definition = positionSetDefinition(mode);
    return QStringLiteral("%1: %2")
        .arg(definition.displayName,
             definition.positions.join(QStringLiteral(", ")));
}

} // namespace WatchAnalysis

#endif // POSITIONSETDEFINITION_H
