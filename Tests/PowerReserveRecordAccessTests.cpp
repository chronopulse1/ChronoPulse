#include "PowerReserve/PowerReserveRecordAccessState.h"

#include <iostream>
#include <stdexcept>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void expect(PowerReserve::RecordAccessState& state,
            const PowerReserve::RecordActivity& activity,
            bool locked, bool refresh, const char* message)
{
    const auto update = state.update(activity);
    require(update.locked == locked && update.refreshStoredData == refresh, message);
}

void completionOrders()
{
    // Simulate both notification orders, including repeated live callbacks.
    for (bool saveFirst : {false, true})
    {
        PowerReserve::RecordAccessState state;
        PowerReserve::RecordActivity activity;
        expect(state, activity, false, false, "idle startup refreshed history");
        activity.runActive = true;
        expect(state, activity, true, false, "run start before audio setup was not locked");
        activity.hostActive = true;
        activity.savePending = true;
        expect(state, activity, true, false, "active checkpoint refreshed history");
        activity.savePending = false;
        expect(state, activity, true, false, "intermediate checkpoint unlocked the record");
        expect(state, activity, true, false, "repeated live notification refreshed history");
        activity.runActive = false;
        activity.savePending = true;
        expect(state, activity, true, false, "final checkpoint was not locked");

        if (saveFirst)
            activity.savePending = false;
        else
            activity.hostActive = false;
        expect(state, activity, true, false, "first completion event unlocked or refreshed early");

        activity.savePending = false;
        activity.hostActive = false;
        expect(state, activity, false, true, "second completion event missed the history refresh");
        expect(state, activity, false, false, "duplicate completion refreshed history twice");

        activity.runActive = true;
        expect(state, activity, true, false, "second observation did not lock");
        activity.runActive = false;
        expect(state, activity, false, true, "second observation did not rearm the refresh");
    }
}

void failedSaveAndRetry()
{
    PowerReserve::RecordAccessState state;
    PowerReserve::RecordActivity activity;
    activity.hostActive = true;
    activity.runActive = true;
    expect(state, activity, true, false, "initial run did not lock");
    activity.runActive = false;
    activity.savePending = true;
    activity.saveFailed = true;
    expect(state, activity, true, false, "save failure during audio unlocked the record");
    activity.hostActive = false;
    expect(state, activity, true, false, "host shutdown bypassed the failed save");
    activity.savePending = false;
    expect(state, activity, true, false, "unresolved error alone did not retain the lock");
    activity.savePending = true;
    activity.saveFailed = false;
    expect(state, activity, true, false, "retry refreshed before committing");
    activity.savePending = false;
    expect(state, activity, false, true, "successful retry missed the refresh");
    expect(state, activity, false, false, "successful retry refreshed twice");
}

void unrelatedHostRun()
{
    PowerReserve::RecordAccessState state;
    PowerReserve::RecordActivity activity;
    activity.hostActive = true;
    expect(state, activity, true, false, "ordinary host run was not locked");
    activity.hostActive = false;
    expect(state, activity, false, false, "ordinary host run requested a Power Reserve refresh");
}
} // namespace

int main()
{
    try
    {
        completionOrders();
        failedSaveAndRetry();
        unrelatedHostRun();
        std::cout << "Power Reserve record access tests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
