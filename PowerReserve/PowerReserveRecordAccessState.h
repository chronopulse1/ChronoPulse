#ifndef POWERRESERVERECORDACCESSSTATE_H
#define POWERRESERVERECORDACCESSSTATE_H

namespace PowerReserve
{
struct RecordActivity
{
    bool hostActive = false;
    bool runActive = false;
    bool savePending = false; // Includes unsaved data and an in-flight checkpoint.
    bool saveFailed = false;
};

struct RecordAccessUpdate
{
    bool locked = false;
    bool refreshStoredData = false;
};

// Host shutdown and checkpoint completion are independent events. Both must
// feed this state, so neither event order can strand the report availability
// cache. Keep the refresh pending through failed saves and explicit retries.
class RecordAccessState
{
public:
    RecordAccessUpdate update(const RecordActivity& activity)
    {
        refreshPending_ = refreshPending_ || activity.runActive
            || activity.savePending || activity.saveFailed;
        const bool locked = activity.hostActive || activity.runActive
            || activity.savePending || activity.saveFailed;
        const bool refresh = refreshPending_ && !locked;
        if (refresh)
            refreshPending_ = false;
        return {locked, refresh};
    }

private:
    bool refreshPending_ = false;
};
} // namespace PowerReserve

#endif // POWERRESERVERECORDACCESSSTATE_H
