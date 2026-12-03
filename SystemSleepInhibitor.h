#ifndef SYSTEMSLEEPINHIBITOR_H
#define SYSTEMSLEEPINHIBITOR_H

#include <memory>
#include <string>
#include <utility>

// One assertion for the whole measurement run, including mechanical settling.
// Own this on the GUI thread; do not copy it or move it between worker threads.
// It deliberately does not request display/keyboard activity or disable locking.
class SystemSleepInhibitor final
{
public:
    // Native resources stay behind this small interface. Tests can exercise
    // ownership and failure/retry without altering the host's power policy.
    class Backend
    {
    public:
        virtual ~Backend() = default;
        virtual bool acquire(std::string &error) = 0;
        // False retains ownership for another cleanup attempt. Failed acquire
        // may also leave a partially created resource requiring release.
        virtual bool release() noexcept = 0;
        virtual bool healthy(std::string &error) const { (void)error; return true; }
    };

    SystemSleepInhibitor();
    explicit SystemSleepInhibitor(std::unique_ptr<Backend> backend)
        : mBackend(std::move(backend)) {}
    ~SystemSleepInhibitor() { release(); }
    SystemSleepInhibitor(const SystemSleepInhibitor &) = delete;
    SystemSleepInhibitor &operator=(const SystemSleepInhibitor &) = delete;

    bool acquire(std::string &error)
    {
        error.clear();
        if (mActive)
            return true;
        if (!mBackend)
        {
            error = "System sleep prevention is unavailable on this platform.";
            return false;
        }
        if (!release())
        {
            error = "Previous sleep resource cleanup is still pending.";
            return false;
        }
        mCleanupPending = true;
        mActive = mBackend->acquire(error);
        if (!mActive)
            release(); // Includes partial initialization, not just active locks.
        return mActive;
    }

    // Stop, worker completion and shutdown may all arrive for the same run.
    // Idempotence prevents double-closing a native handle or file descriptor.
    bool release() noexcept
    {
        mActive = false;
        if (mCleanupPending)
        {
            if (!mBackend->release())
                return false;
            mCleanupPending = false;
        }
        return true;
    }
    bool isActive() const noexcept { return mActive; }
    bool cleanupPending() const noexcept { return mCleanupPending; }

    // Nonblocking observation only. A loss is latched until the next run;
    // never perform a potentially blocking reacquisition inside audio updates.
    bool checkHealth(std::string &error)
    {
        error.clear();
        if (!mActive)
            return false;
        if (mBackend->healthy(error))
            return true;
        release();
        return false;
    }

private:
    std::unique_ptr<Backend> mBackend;
    bool mActive = false;
    bool mCleanupPending = false;
};

#endif
