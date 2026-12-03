#ifndef POSITIONPRESENTATION_H
#define POSITIONPRESENTATION_H

#include <QString>
#include <QStringList>

namespace WatchAnalysis
{

// Controls only how canonical watch positions are presented to the user.
// Database keys and all calculations continue to use the established crown
// identifiers (DU, DD, CL, CD-, CD, CD+, CR, CU+, CU, CU-).
enum class PositionNomenclature
{
    Crown,
    Dial
};

// One catalog row contains every user-facing representation of a canonical
// position. Dial labels identify the hour mark uppermost on a watch with its
// crown at 3 o'clock: CR is 12H, CD is 9H, CL is 6H, and CU is 3H.
// Keeping text and icon names together prevents individual tabs from
// developing their own mappings or allowing Crown and Dial labels to drift.
struct PositionPresentationEntry
{
    const char* canonicalId;
    const char* crownShortName;
    const char* crownLongName;
    const char* dialShortName;
    const char* dialLongName;
    const char* crownIconFile;
    const char* dialIconFile;
};

inline const PositionPresentationEntry* positionPresentationEntry(
    const QString& canonicalPosition)
{
    static const PositionPresentationEntry entries[] = {
        {"DU", "DU", "DU (Dial Up)",
         "DU", "DU (Dial Up)", "DU.svg", "DU.svg"},
        {"DD", "DD", "DD (Dial Down)",
         "DD", "DD (Dial Down)", "DD.svg", "DD.svg"},
        {"CL", "CL", "CL (Crown Left)",
         "6H", "6H (Crown Left)", "CL.svg", "H6.svg"},
        {"CD-", "CD-", "CD- (7:30H)",
         "7:30H", "7:30H", "CDm.svg", "H730.svg"},
        {"CD", "CD", "CD (Crown Down)",
         "9H", "9H (Crown Down)", "CD.svg", "H9.svg"},
        {"CD+", "CD+", "CD+ (10:30H)",
         "10:30H", "10:30H", "CDp.svg", "H1030.svg"},
        {"CR", "CR", "CR (Crown Right)",
         "12H", "12H (Crown Right)", "CR.svg", "H12.svg"},
        {"CU+", "CU+", "CU+ (1:30H)",
         "1:30H", "1:30H", "CUp.svg", "H130.svg"},
        {"CU", "CU", "CU (Crown Up)",
         "3H", "3H (Crown Up)", "CU.svg", "H3.svg"},
        {"CU-", "CU-", "CU- (4:30H)",
         "4:30H", "4:30H", "CUm.svg", "H430.svg"}
    };

    const QString normalized = canonicalPosition.trimmed().toUpper();
    for (const PositionPresentationEntry& entry : entries)
    {
        if (normalized == QString::fromLatin1(entry.canonicalId))
            return &entry;
    }
    return nullptr;
}

inline QString positionNomenclatureDatabaseValue(PositionNomenclature value)
{
    return value == PositionNomenclature::Dial
        ? QStringLiteral("dial")
        : QStringLiteral("crown");
}

inline PositionNomenclature positionNomenclatureFromDatabaseValue(
    const QString& value,
    PositionNomenclature fallback = PositionNomenclature::Crown)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QStringLiteral("dial"))
        return PositionNomenclature::Dial;
    if (normalized == QStringLiteral("crown"))
        return PositionNomenclature::Crown;
    return fallback;
}

inline QString shortPositionName(const QString& canonicalPosition,
                                 PositionNomenclature nomenclature)
{
    const PositionPresentationEntry* entry =
        positionPresentationEntry(canonicalPosition);
    if (!entry)
        return canonicalPosition.trimmed().toUpper();

    return QString::fromLatin1(
        nomenclature == PositionNomenclature::Dial
            ? entry->dialShortName
            : entry->crownShortName);
}

inline QString longPositionName(const QString& canonicalPosition,
                                PositionNomenclature nomenclature)
{
    const PositionPresentationEntry* entry =
        positionPresentationEntry(canonicalPosition);
    if (!entry)
        return canonicalPosition.trimmed().toUpper();

    return QString::fromLatin1(
        nomenclature == PositionNomenclature::Dial
            ? entry->dialLongName
            : entry->crownLongName);
}

inline QStringList displayedPositionNames(const QStringList& canonicalPositions,
                                          PositionNomenclature nomenclature)
{
    QStringList result;
    result.reserve(canonicalPositions.size());
    for (const QString& position : canonicalPositions)
        result.push_back(shortPositionName(position, nomenclature));
    return result;
}

inline QString positionListText(const QStringList& canonicalPositions,
                                PositionNomenclature nomenclature,
                                const QString& separator = QStringLiteral(", "))
{
    return displayedPositionNames(canonicalPositions, nomenclature).join(separator);
}

inline QString deltaRateLabel(PositionNomenclature nomenclature)
{
    // The calculation always uses CL - CU. Derive both displayed operands
    // from the catalog so the label cannot retain an obsolete dial mapping.
    return QStringLiteral("Delta Rate (%1 - %2)")
        .arg(shortPositionName(QStringLiteral("CL"), nomenclature),
             shortPositionName(QStringLiteral("CU"), nomenclature));
}

inline QString positionIconFileName(const QString& canonicalPosition,
                                    PositionNomenclature nomenclature)
{
    const PositionPresentationEntry* entry =
        positionPresentationEntry(canonicalPosition);
    if (!entry)
        return canonicalPosition.trimmed().toUpper() + QStringLiteral(".svg");

    return QString::fromLatin1(
        nomenclature == PositionNomenclature::Dial
            ? entry->dialIconFile
            : entry->crownIconFile);
}

} // namespace WatchAnalysis

#endif // POSITIONPRESENTATION_H
