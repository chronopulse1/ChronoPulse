#ifndef MOVEMENTTYPE_H
#define MOVEMENTTYPE_H

/*
 * MovementType is watch metadata, not a measurement-mode selector.
 *
 * It is stored per watch record so switching between records cannot change
 * the interpretation of previously recorded data. A saved Tourbillon record
 * makes the Polar Display available; a Tourbillon watch may still be measured
 * with the normal ChronoPulse run. Tourbillon Polar remains a separate run type
 * chosen when Run is started from the Polar tab.
 */
namespace ChronoPulse {

enum class MovementType : int
{
    Standard = 0,
    Tourbillon = 1
};

constexpr int movementTypeStorageValue(MovementType type)
{
    return static_cast<int>(type);
}

constexpr bool isValidMovementTypeStorageValue(int value)
{
    return value == movementTypeStorageValue(MovementType::Standard)
        || value == movementTypeStorageValue(MovementType::Tourbillon);
}

/*
 * Database/application-setting compatibility is fail-safe: unknown values are
 * interpreted as Standard rather than silently enabling Tourbillon behavior.
 */
constexpr MovementType movementTypeFromStorageValue(int value)
{
    return value == movementTypeStorageValue(MovementType::Tourbillon)
        ? MovementType::Tourbillon
        : MovementType::Standard;
}

} // namespace ChronoPulse

#endif // MOVEMENTTYPE_H
