#include "SystemSleepInhibitor.h"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

namespace {
struct State {
    int acquisitions = 0;
    int releases = 0;
    bool available = true;
    bool releaseSucceeds = true;
    bool healthy = true;
};

class FakeBackend final : public SystemSleepInhibitor::Backend
{
public:
    explicit FakeBackend(State &state) : mState(state) {}
    bool acquire(std::string &error) override
    {
        ++mState.acquisitions;
        if (!mState.available)
            error = "injected service failure";
        return mState.available;
    }
    bool release() noexcept override
    {
        ++mState.releases;
        return mState.releaseSucceeds;
    }
    bool healthy(std::string &error) const override
    {
        if (!mState.healthy)
            error = "injected service loss";
        return mState.healthy;
    }
private:
    State &mState;
};

void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
} // namespace

int main()
{
    std::string error;
    State state;
    {
        SystemSleepInhibitor guard(std::make_unique<FakeBackend>(state));
        require(!guard.isActive(), "idle construction must not inhibit sleep");
        guard.release();
        require(state.releases == 0, "idle stop must not release a resource");
        require(guard.acquire(error) && guard.isActive(), "start must acquire");
        require(guard.acquire(error) && state.acquisitions == 1,
                "settling to acquisition must retain one assertion");
        guard.release();
        guard.release();
        require(state.releases == 1 && !guard.isActive(),
                "cancel/stop followed by completion must release only once");

        state.available = false;
        require(!guard.acquire(error) && !error.empty() && !guard.isActive(),
                "backend failure must be reported without claiming protection");
        guard.release();
        require(state.releases == 2, "failed start must clean up partial initialization once");

        state.available = true;
        require(guard.acquire(error) && error.empty(),
                "a subsequent run must retry and clear the old error");
        // Simulates exit while settling or measuring, without explicit Stop.
    }
    require(state.acquisitions == 3 && state.releases == 3,
            "exit must release the remaining assertion");
    {
        SystemSleepInhibitor guard(std::make_unique<FakeBackend>(state));
        require(guard.acquire(error), "new run must acquire again");
        guard.release(); // aboutToQuit followed by MainWindow destruction
    }
    require(state.releases == 4, "explicit exit cleanup and RAII must be idempotent");

    State failure;
    {
        SystemSleepInhibitor guard(std::make_unique<FakeBackend>(failure));
        require(guard.acquire(error), "failure test start");
        failure.releaseSucceeds = false;
        require(!guard.release() && guard.cleanupPending() && !guard.isActive(),
                "failed release must retain ownership without claiming active protection");
        require(!guard.acquire(error) && !error.empty() && failure.acquisitions == 1,
                "pending cleanup must prevent overwriting the resource on a new start");
        failure.releaseSucceeds = true;
        require(guard.acquire(error) && failure.acquisitions == 2,
                "successful cleanup retry must permit a fresh acquisition");
        failure.healthy = false;
        require(!guard.checkHealth(error) && !error.empty() && !guard.isActive(),
                "service loss must invalidate protection and provide a warning");
        const int calls = failure.releases;
        require(!guard.checkHealth(error) && failure.releases == calls,
                "service loss must be latched, without repeated cleanup or retries");
        failure.healthy = true;
        require(guard.acquire(error) && guard.checkHealth(error),
                "the next run can reacquire after service recovery");
        failure.releaseSucceeds = false;
        require(!guard.release(), "inject final stop failure");
        failure.releaseSucceeds = true; // Destruction must retry the failed stop.
    }
    require(failure.releases == 6, "destruction must retry pending cleanup");

    State partial;
    partial.available = false;
    partial.releaseSucceeds = false;
    {
        SystemSleepInhibitor guard(std::make_unique<FakeBackend>(partial));
        require(!guard.acquire(error) && guard.cleanupPending(),
                "failed acquisition and rollback must retain partial resource ownership");
        partial.available = true;
        require(!guard.acquire(error) && partial.acquisitions == 1,
                "a retained partial resource must not be overwritten");
        partial.releaseSucceeds = true;
        require(guard.acquire(error) && partial.acquisitions == 2,
                "rollback retry must allow recovery");
    }
    std::cout << "System sleep inhibitor lifecycle tests passed\n";
}
