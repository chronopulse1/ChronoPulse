#include "SystemSleepInhibitor.h"

#include <QDebug>
#include <QtGlobal>

#if defined(Q_OS_MACOS)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#elif defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusServiceWatcher>
#endif

namespace {
class NativeSleepBackend final : public SystemSleepInhibitor::Backend
{
public:
    ~NativeSleepBackend() override
    {
        // Final bounded attempt if ordinary stop and owner destruction failed.
        if (!release())
            qCritical() << "Sleep resource cleanup still pending at process exit";
    }

    bool acquire(std::string &error) override
    {
#if defined(Q_OS_MACOS)
        const IOReturn result = IOPMAssertionCreateWithName(
            kIOPMAssertionTypePreventUserIdleSystemSleep,
            kIOPMAssertionLevelOn,
            CFSTR("ChronoPulse measurement or settling in progress"),
            &mAssertion);
        if (result != kIOReturnSuccess)
        {
            error = "macOS rejected the sleep assertion (IOKit "
                + std::to_string(result) + ").";
            return false;
        }
#elif defined(Q_OS_WIN)
        // A private request handle cannot overwrite another Qt component's
        // thread execution requirements. It also names the request in powercfg.
        wchar_t reason[] = L"ChronoPulse measurement or settling in progress";
        REASON_CONTEXT context{};
        context.Version = POWER_REQUEST_CONTEXT_VERSION;
        context.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
        context.Reason.SimpleReasonString = reason;
        mRequest = PowerCreateRequest(&context);
        if (mRequest == INVALID_HANDLE_VALUE)
        {
            error = "Windows could not create a power request (error "
                + std::to_string(GetLastError()) + ").";
            return false;
        }
        if (!PowerSetRequest(mRequest, PowerRequestSystemRequired))
        {
            const DWORD code = GetLastError();
            error = "Windows rejected the system sleep request (error "
                + std::to_string(code) + ").";
            return false;
        }
        mRequestSet = true;
#elif defined(Q_OS_LINUX)
        // logind (or a compatible elogind service) owns the inhibition lock.
        // Keeping the reply's shared FD alive keeps the lock alive; assigning an
        // empty descriptor releases it, and process termination closes it too.
        // Request sleep only: never inhibit the screensaver, lock or display.
        const auto bus = QDBusConnection::systemBus();
        if (!bus.isConnected())
        {
            error = "The system D-Bus is unavailable: "
                + bus.lastError().message().toStdString();
            return false;
        }
        mServiceChanged = false;
        mWatcher = std::make_unique<QDBusServiceWatcher>(
            QStringLiteral("org.freedesktop.login1"), bus,
            QDBusServiceWatcher::WatchForOwnerChange);
        QObject::connect(mWatcher.get(), &QDBusServiceWatcher::serviceOwnerChanged,
                         mWatcher.get(), [this](const QString &, const QString &oldOwner,
                                               const QString &) {
            // Initial activation is normal. Replacement or loss of an existing
            // owner invalidates our confidence in the retained inhibition FD.
            if (!oldOwner.isEmpty())
                mServiceChanged = true;
        });
        auto request = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.login1"),
            QStringLiteral("/org/freedesktop/login1"),
            QStringLiteral("org.freedesktop.login1.Manager"),
            QStringLiteral("Inhibit"));
        request << QStringLiteral("sleep") << QStringLiteral("ChronoPulse")
                << QStringLiteral("Measurement or settling in progress")
                << QStringLiteral("block");
        // Bounded, non-reentrant setup before any settling timer or worker is
        // started. A missing service must not hang the application indefinitely.
        const QDBusReply<QDBusUnixFileDescriptor> reply =
            bus.call(request, QDBus::Block, 2000);
        if (!reply.isValid() || !reply.value().isValid())
        {
            error = "Unable to obtain a logind sleep inhibitor: "
                + (reply.isValid() ? std::string("invalid file descriptor")
                                   : reply.error().message().toStdString());
            return false;
        }
        mDescriptor = reply.value();
#else
        error = "System sleep prevention is unavailable on this platform.";
        return false;
#endif
        qInfo() << "System sleep prevention acquired for measurement/settling";
        return true;
    }

    bool release() noexcept override
    {
#if defined(Q_OS_MACOS)
        if (mAssertion == kIOPMNullAssertionID)
            return true;
        const IOReturn result = IOPMAssertionRelease(mAssertion);
        if (result != kIOReturnSuccess)
        {
            qWarning() << "Unable to release macOS sleep assertion:" << result;
            return false; // Retain the ID; never claim release on failure.
        }
        mAssertion = kIOPMNullAssertionID;
#elif defined(Q_OS_WIN)
        if (mRequest == INVALID_HANDLE_VALUE)
            return true;
        if (mRequestSet)
        {
            if (PowerClearRequest(mRequest, PowerRequestSystemRequired))
                mRequestSet = false;
            else
                qWarning() << "Unable to clear Windows sleep request:" << GetLastError();
        }
        // Closing the private handle also destroys any outstanding request.
        // If close fails, retain both handle and request count state for retry.
        if (!CloseHandle(mRequest))
        {
            qWarning() << "Unable to close Windows sleep handle:" << GetLastError();
            return false;
        }
        mRequest = INVALID_HANDLE_VALUE;
        mRequestSet = false;
#elif defined(Q_OS_LINUX)
        const bool hadResource = mDescriptor.isValid();
        mWatcher.reset(); // Disconnect callbacks before destroying their state.
        // QDBusUnixFileDescriptor owns close; do not manually close its shared
        // descriptor or retry POSIX close on a potentially reused descriptor.
        mDescriptor = QDBusUnixFileDescriptor();
        mServiceChanged = false;
        if (!hadResource)
            return true;
#endif
        qInfo() << "System sleep prevention released";
        return true;
    }

    bool healthy(std::string &error) const override
    {
#if defined(Q_OS_LINUX)
        if (mServiceChanged || !mWatcher || !mWatcher->connection().isConnected()
            || !mDescriptor.isValid())
        {
            error = "Linux sleep protection can no longer be verified: the login1 "
                    "service or system bus changed. Protection will retry on the next run.";
            return false;
        }
#else
        Q_UNUSED(error);
#endif
        return true;
    }

private:
#if defined(Q_OS_MACOS)
    IOPMAssertionID mAssertion = kIOPMNullAssertionID;
#elif defined(Q_OS_WIN)
    HANDLE mRequest = INVALID_HANDLE_VALUE;
    bool mRequestSet = false;
#elif defined(Q_OS_LINUX)
    QDBusUnixFileDescriptor mDescriptor;
    std::unique_ptr<QDBusServiceWatcher> mWatcher;
    bool mServiceChanged = false;
#endif
};
} // namespace

SystemSleepInhibitor::SystemSleepInhibitor()
    : SystemSleepInhibitor(std::make_unique<NativeSleepBackend>())
{
}
