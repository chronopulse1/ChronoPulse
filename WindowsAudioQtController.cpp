#include <QtGlobal>
#if defined(Q_OS_WIN)
#include "WindowsAudioQtController.h"
#include "WindowsAudioApi.h"
#include "MainWindow.h"
#include "MicrophoneControl.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <devicetopology.h>
#include <propsys.h>
#include <wrl/client.h>

#include <QDebug>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QStatusBar>

#include <atomic>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <memory>

using Microsoft::WRL::ComPtr;

static QString fromWide(const std::wstring& s)
{
    return QString::fromStdWString(s);
}

static std::wstring toWide(const QString& s)
{
    return s.toStdWString();
}

static AudioDeviceInfoQt toQtInfo(const WindowsAudio::AudioDeviceInfo& d)
{
    AudioDeviceInfoQt q;
    q.endpointId = fromWide(d.endpointId);
    q.endpointFriendlyName = fromWide(d.endpointFriendlyName);
    q.deviceName = fromWide(d.deviceName);
    q.adapterInterfaceName = fromWide(d.adapterInterfaceName);
    q.isCapture = d.isCapture;
    q.isDefault = d.isDefault;
    return q;
}

// COM callbacks never dereference the controller directly.  They post to this
// dispatcher, which lives until all callbacks have drained.  During controller
// teardown the owner is atomically cleared, so already queued work becomes a
// harmless no-op even if a system callback thread is delayed.
class CallbackDispatcher final : public QObject
{
public:
    explicit CallbackDispatcher(WindowsAudioQtController* ownerArg)
        : mOwner(ownerArg)
    {
    }

    void clearOwner() noexcept
    {
        mOwner.store(nullptr, std::memory_order_release);
    }

    void postRefresh()
    {
        QMetaObject::invokeMethod(this, [this]()
        {
            WindowsAudioQtController* const controller =
                mOwner.load(std::memory_order_acquire);
            if (controller)
                controller->refreshStatuses();
        }, Qt::QueuedConnection);
    }

    void postDeviceListChanged()
    {
        QMetaObject::invokeMethod(this, [this]()
        {
            WindowsAudioQtController* const controller =
                mOwner.load(std::memory_order_acquire);
            if (controller)
                emit controller->audioDeviceListChanged();
        }, Qt::QueuedConnection);
    }

private:
    std::atomic<WindowsAudioQtController*> mOwner { nullptr };
};

// COM may invoke audio notification callbacks from system-owned threads.  An
// unregister call prevents future notifications but is not a guarantee that a
// callback which already entered has returned.  This gate prevents new callback
// bodies from touching Private during teardown and lets teardown wait for every
// in-flight callback to leave before Private is destroyed.
class CallbackActivity final
{
public:
    bool tryEnter() noexcept
    {
        AcquireSRWLockExclusive(&mLock);
        const bool accepted = !mClosing;
        if (accepted)
            ++mActive;
        ReleaseSRWLockExclusive(&mLock);
        return accepted;
    }

    void leave() noexcept
    {
        AcquireSRWLockExclusive(&mLock);
        if (mActive > 0)
            --mActive;
        if (mActive == 0)
            WakeAllConditionVariable(&mIdle);
        ReleaseSRWLockExclusive(&mLock);
    }

    void beginShutdown() noexcept
    {
        AcquireSRWLockExclusive(&mLock);
        mClosing = true;
        ReleaseSRWLockExclusive(&mLock);
    }

    bool waitForIdle(DWORD timeoutMs) noexcept
    {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;

        AcquireSRWLockExclusive(&mLock);
        while (mActive != 0)
        {
            const ULONGLONG now = GetTickCount64();
            if (now >= deadline)
            {
                ReleaseSRWLockExclusive(&mLock);
                return false;
            }

            const ULONGLONG remaining64 = deadline - now;
            const DWORD remaining = remaining64 > MAXDWORD
                ? MAXDWORD
                : static_cast<DWORD>(remaining64);

            if (!SleepConditionVariableSRW(&mIdle, &mLock, remaining, 0))
            {
                const DWORD error = GetLastError();
                if (error == ERROR_TIMEOUT)
                {
                    ReleaseSRWLockExclusive(&mLock);
                    return false;
                }
            }
        }
        ReleaseSRWLockExclusive(&mLock);
        return true;
    }

private:
    SRWLOCK mLock = SRWLOCK_INIT;
    CONDITION_VARIABLE mIdle = CONDITION_VARIABLE_INIT;
    bool mClosing = false;
    ULONG mActive = 0;
};

class ScopedCallbackInvocation final
{
public:
    explicit ScopedCallbackInvocation(CallbackActivity& activity) noexcept
        : mActivity(activity), mEntered(activity.tryEnter())
    {
    }

    ~ScopedCallbackInvocation()
    {
        if (mEntered)
            mActivity.leave();
    }

    explicit operator bool() const noexcept
    {
        return mEntered;
    }

private:
    CallbackActivity& mActivity;
    bool mEntered = false;
};

// Same local property key used by WindowsAudioApi.cpp.
// Kept here so the notification callback can recognize the exact property.
static const PROPERTYKEY LOCAL_PKEY_AudioEndpoint_Disable_SysFx =
{
    { 0x1DA5D803, 0xD492, 0x4EDD, { 0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E } },
    5
};

static bool propertyKeyEquals(const PROPERTYKEY& a,
                              const PROPERTYKEY& b)
{
    return IsEqualGUID(a.fmtid, b.fmtid) && a.pid == b.pid;
}

struct WindowsAudioQtController::Private
{
    explicit Private(WindowsAudioQtController* ownerArg)
        : dispatcher(new CallbackDispatcher(ownerArg))
    {
    }

    CallbackDispatcher* dispatcher = nullptr;
    WindowsAudio::WindowsAudioApi api;

    QString selectedEndpointId;

    float lastGain = -1.0f;
    WindowsAudio::AudioBoolStatus lastAgc = WindowsAudio::AudioBoolStatus::Unknown;
    WindowsAudio::AudioBoolStatus lastEnhancements = WindowsAudio::AudioBoolStatus::Unknown;
    bool enhancementsCapabilityConfirmed = false;
    bool enhancementsUserSelectionValid = false;
    WindowsAudio::AudioBoolStatus userSelectedEnhancements =
        WindowsAudio::AudioBoolStatus::Unknown;

    bool comAvailable = false;
    bool ownsComInitialization = false;
    HRESULT comInitializationResult = CO_E_NOTINITIALIZED;
    DWORD comInitializationThreadId = 0;

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> selectedDevice;
    ComPtr<IAudioEndpointVolume> endpointGain;

    // Forward declarations.
    struct GainCallback;
    struct EndpointNotificationClient;
    struct ControlChangeCallback;

    GainCallback* gainCallback = nullptr;
    EndpointNotificationClient* endpointNotificationClient = nullptr;
    ControlChangeCallback* agcCallback = nullptr;

    std::vector<ComPtr<IPart>> registeredAgcParts;

    void queueRefresh()
    {
        if (dispatcher)
            dispatcher->postRefresh();
    }

    void queueDeviceListChanged()
    {
        if (dispatcher)
            dispatcher->postDeviceListChanged();
    }

    HRESULT createEnumerator()
    {
        return CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(enumerator.GetAddressOf()));
    }

    HRESULT openSelectedEndpoint()
    {
        selectedDevice.Reset();
        endpointGain.Reset();

        if (!enumerator)
            return E_POINTER;

        std::wstring id = selectedEndpointId.toStdWString();

        HRESULT hr = enumerator->GetDevice(id.c_str(), &selectedDevice);
        if (FAILED(hr) || !selectedDevice)
            return hr;

        hr = selectedDevice->Activate(
            __uuidof(IAudioEndpointVolume),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(endpointGain.GetAddressOf()));

        return hr;
    }

    bool unregisterCallbacks(DWORD drainTimeoutMs = 1500);
    void registerCallbacks();

    void initializeCom() noexcept
    {
        comInitializationThreadId = GetCurrentThreadId();
        comInitializationResult =
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        if (SUCCEEDED(comInitializationResult))
        {
            // S_OK and S_FALSE both add a COM initialization reference and
            // both require one matching CoUninitialize on this same thread.
            comAvailable = true;
            ownsComInitialization = true;
        }
        else if (comInitializationResult == RPC_E_CHANGED_MODE)
        {
            // COM is already initialized using another apartment model.  COM
            // can be used, but this object acquired no reference to release.
            comAvailable = true;
            ownsComInitialization = false;
        }
    }

    bool releaseCom() noexcept
    {
        if (!ownsComInitialization)
            return true;

        if (GetCurrentThreadId() != comInitializationThreadId)
        {
            qCritical() << "WindowsAudioQtController destroyed on a different thread; "
                           "leaving the COM initialization reference in place rather "
                           "than calling CoUninitialize on the wrong thread.";
            return false;
        }

        CoUninitialize();
        ownsComInitialization = false;
        comAvailable = false;
        return true;
    }

    void releaseComInterfaces() noexcept
    {
        registeredAgcParts.clear();
        endpointGain.Reset();
        selectedDevice.Reset();
        enumerator.Reset();
    }
};

struct WindowsAudioQtController::Private::GainCallback final
    : public IAudioEndpointVolumeCallback
{
    explicit GainCallback(Private* dArg)
        : d(dArg)
    {
    }

    volatile LONG refCount = 1;
    Private* d = nullptr;
    CallbackActivity activity;

    void beginShutdown() noexcept { activity.beginShutdown(); }
    bool waitForIdle(DWORD timeoutMs) noexcept { return activity.waitForIdle(timeoutMs); }
    void detach() noexcept { d = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject)
            return E_POINTER;

        *ppvObject = nullptr;

        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IAudioEndpointVolumeCallback))
        {
            *ppvObject = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refCount));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG value = InterlockedDecrement(&refCount);
        if (value == 0)
            delete this;
        return static_cast<ULONG>(value);
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueRefresh();

        return S_OK;
    }
};

struct WindowsAudioQtController::Private::EndpointNotificationClient final
    : public IMMNotificationClient
{
    explicit EndpointNotificationClient(Private* dArg)
        : d(dArg)
    {
    }

    volatile LONG refCount = 1;
    Private* d = nullptr;
    CallbackActivity activity;

    void beginShutdown() noexcept { activity.beginShutdown(); }
    bool waitForIdle(DWORD timeoutMs) noexcept { return activity.waitForIdle(timeoutMs); }
    void detach() noexcept { d = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject)
            return E_POINTER;

        *ppvObject = nullptr;

        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IMMNotificationClient))
        {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refCount));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG value = InterlockedDecrement(&refCount);
        if (value == 0)
            delete this;
        return static_cast<ULONG>(value);
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueDeviceListChanged();

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueDeviceListChanged();

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueDeviceListChanged();

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueDeviceListChanged();

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,
                                                    const PROPERTYKEY key) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d &&
            propertyKeyEquals(key, LOCAL_PKEY_AudioEndpoint_Disable_SysFx))
        {
            // Do the selected-endpoint check indirectly in the controller's
            // thread.  Reading QString state directly on this COM thread would
            // itself be a data race.
            d->queueRefresh();
        }

        return S_OK;
    }
};

struct WindowsAudioQtController::Private::ControlChangeCallback final
    : public IControlChangeNotify
{
    explicit ControlChangeCallback(Private* dArg)
        : d(dArg)
    {
    }

    volatile LONG refCount = 1;
    Private* d = nullptr;
    CallbackActivity activity;

    void beginShutdown() noexcept { activity.beginShutdown(); }
    bool waitForIdle(DWORD timeoutMs) noexcept { return activity.waitForIdle(timeoutMs); }
    void detach() noexcept { d = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject)
            return E_POINTER;

        *ppvObject = nullptr;

        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IControlChangeNotify))
        {
            *ppvObject = static_cast<IControlChangeNotify*>(this);
            AddRef();
            return S_OK;
        }

        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refCount));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG value = InterlockedDecrement(&refCount);
        if (value == 0)
            delete this;
        return static_cast<ULONG>(value);
    }

    HRESULT STDMETHODCALLTYPE OnNotify(DWORD, LPCGUID) override
    {
        ScopedCallbackInvocation invocation(activity);
        if (invocation && d)
            d->queueRefresh();

        return S_OK;
    }
};

static std::wstring partVisitedKey(IPart* part)
{
    if (!part)
        return L"";

    LPWSTR globalId = nullptr;
    std::wstring result;

    HRESULT hr = part->GetGlobalId(&globalId);
    if (SUCCEEDED(hr) && globalId)
    {
        result = globalId;
        CoTaskMemFree(globalId);
    }

    if (!result.empty())
        return result;

    UINT localId = 0;
    part->GetLocalId(&localId);

    return std::to_wstring(localId);
}

static void collectAgcPartsFromPart(IPart* part,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth);

static void collectAgcPartsFromList(IPart* part,
                                    bool outgoing,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth)
{
    if (!part || depth > 64)
        return;

    ComPtr<IPartsList> partsList;
    HRESULT hr = outgoing
        ? part->EnumPartsOutgoing(&partsList)
        : part->EnumPartsIncoming(&partsList);

    if (FAILED(hr) || !partsList)
        return;

    UINT count = 0;
    if (FAILED(partsList->GetCount(&count)))
        return;

    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IPart> nextPart;
        if (SUCCEEDED(partsList->GetPart(i, &nextPart)) && nextPart)
        {
            collectAgcPartsFromPart(nextPart.Get(), visited, outParts, depth + 1);
        }
    }
}

static void collectAgcPartsFromPart(IPart* part,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth)
{
    if (!part || depth > 64)
        return;

    std::wstring key = partVisitedKey(part);
    if (!key.empty())
    {
        if (visited.find(key) != visited.end())
            return;

        visited.insert(key);
    }

    ComPtr<IAudioAutoGainControl> agc;
    HRESULT hr = part->Activate(
        CLSCTX_ALL,
        __uuidof(IAudioAutoGainControl),
        reinterpret_cast<void**>(agc.GetAddressOf()));

    if (SUCCEEDED(hr) && agc)
    {
        ComPtr<IPart> keepAlive = part;
        outParts.push_back(keepAlive);
    }

    collectAgcPartsFromList(part, true, visited, outParts, depth);
    collectAgcPartsFromList(part, false, visited, outParts, depth);
}

static std::vector<ComPtr<IPart>> collectAgcParts(IMMDevice* device)
{
    std::vector<ComPtr<IPart>> outParts;

    if (!device)
        return outParts;

    ComPtr<IDeviceTopology> topology;
    HRESULT hr = device->Activate(
        __uuidof(IDeviceTopology),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(topology.GetAddressOf()));

    if (FAILED(hr) || !topology)
        return outParts;

    UINT connectorCount = 0;
    if (FAILED(topology->GetConnectorCount(&connectorCount)))
        return outParts;

    std::set<std::wstring> visited;

    for (UINT i = 0; i < connectorCount; ++i)
    {
        ComPtr<IConnector> endpointConnector;
        if (FAILED(topology->GetConnector(i, &endpointConnector)) || !endpointConnector)
            continue;

        ComPtr<IPart> endpointPart;
        if (SUCCEEDED(endpointConnector.As(&endpointPart)) && endpointPart)
            collectAgcPartsFromPart(endpointPart.Get(), visited, outParts, 0);

        ComPtr<IConnector> connectedConnector;
        if (SUCCEEDED(endpointConnector->GetConnectedTo(&connectedConnector)) && connectedConnector)
        {
            ComPtr<IPart> connectedPart;
            if (SUCCEEDED(connectedConnector.As(&connectedPart)) && connectedPart)
                collectAgcPartsFromPart(connectedPart.Get(), visited, outParts, 0);
        }
    }

    return outParts;
}

bool WindowsAudioQtController::Private::unregisterCallbacks(DWORD drainTimeoutMs)
{
    // Close every gate before unregistering any callback.  A callback already
    // in progress may finish, but no newly-entering callback can dereference
    // this Private object once teardown has started.
    if (gainCallback)
        gainCallback->beginShutdown();
    if (agcCallback)
        agcCallback->beginShutdown();
    if (endpointNotificationClient)
        endpointNotificationClient->beginShutdown();

    bool gainUnregistered = (gainCallback == nullptr);
    if (gainCallback)
    {
        gainUnregistered = endpointGain &&
            SUCCEEDED(endpointGain->UnregisterControlChangeNotify(gainCallback));
    }

    bool agcUnregistered = (agcCallback == nullptr);
    if (agcCallback)
    {
        agcUnregistered = true;
        for (const auto& part : registeredAgcParts)
        {
            if (part && FAILED(part->UnregisterControlChangeCallback(agcCallback)))
                agcUnregistered = false;
        }
    }

    bool endpointNotificationsUnregistered =
        (endpointNotificationClient == nullptr);
    if (endpointNotificationClient)
    {
        endpointNotificationsUnregistered = enumerator &&
            SUCCEEDED(enumerator->UnregisterEndpointNotificationCallback(
                endpointNotificationClient));
    }

    // Never wait forever for a system-owned callback thread.  Each gate gets
    // the same small, explicit upper bound.  If one fails to drain, the caller
    // must retain Private for process lifetime rather than freeing memory that
    // an in-flight callback may still be using.
    bool callbacksIdle = true;
    if (gainCallback && !gainCallback->waitForIdle(drainTimeoutMs))
        callbacksIdle = false;
    if (agcCallback && !agcCallback->waitForIdle(drainTimeoutMs))
        callbacksIdle = false;
    if (endpointNotificationClient &&
        !endpointNotificationClient->waitForIdle(drainTimeoutMs))
        callbacksIdle = false;

    if (!callbacksIdle)
    {
        qCritical() << "CoreAudio callback teardown exceeded"
                    << drainTimeoutMs
                    << "ms; retaining controller-private state for process lifetime.";
        return false;
    }

    registeredAgcParts.clear();

    if (gainCallback)
    {
        gainCallback->detach();
        if (gainUnregistered)
            gainCallback->Release();
        else
            qWarning("Unable to unregister the endpoint-gain callback; quarantining it for process lifetime.");
        gainCallback = nullptr;
    }

    if (agcCallback)
    {
        agcCallback->detach();
        if (agcUnregistered)
            agcCallback->Release();
        else
            qWarning("Unable to unregister an AGC callback; quarantining it for process lifetime.");
        agcCallback = nullptr;
    }

    if (endpointNotificationClient)
    {
        endpointNotificationClient->detach();
        if (endpointNotificationsUnregistered)
            endpointNotificationClient->Release();
        else
            qWarning("Unable to unregister the endpoint notification callback; quarantining it for process lifetime.");
        endpointNotificationClient = nullptr;
    }

    return true;
}

void WindowsAudioQtController::Private::registerCallbacks()
{
    if (!unregisterCallbacks())
    {
        qCritical() << "Unable to drain existing CoreAudio callbacks; "
                       "callback registration has been disabled for safety.";
        return;
    }

    if (!comAvailable)
        return;

    if (!enumerator)
    {
        const HRESULT hr = createEnumerator();
        if (FAILED(hr))
            return;
    }

    endpointNotificationClient = new EndpointNotificationClient(this);
    if (!enumerator || FAILED(enumerator->RegisterEndpointNotificationCallback(endpointNotificationClient)))
    {
        endpointNotificationClient->detach();
        endpointNotificationClient->Release();
        endpointNotificationClient = nullptr;
    }

    if (FAILED(openSelectedEndpoint()))
        return;

    if (endpointGain)
    {
        gainCallback = new GainCallback(this);
        if (FAILED(endpointGain->RegisterControlChangeNotify(gainCallback)))
        {
            gainCallback->detach();
            gainCallback->Release();
            gainCallback = nullptr;
        }
    }

    const auto candidateAgcParts = collectAgcParts(selectedDevice.Get());
    if (!candidateAgcParts.empty())
    {
        agcCallback = new ControlChangeCallback(this);

        for (const auto& part : candidateAgcParts)
        {
            if (part && SUCCEEDED(part->RegisterControlChangeCallback(
                            __uuidof(IAudioAutoGainControl), agcCallback)))
            {
                registeredAgcParts.push_back(part);
            }
        }

        if (registeredAgcParts.empty())
        {
            agcCallback->detach();
            agcCallback->Release();
            agcCallback = nullptr;
        }
    }
}

WindowsAudioQtController::WindowsAudioQtController(QObject* parent)
    : QObject(parent),
      d(new Private(this))
{
    qRegisterMetaType<WindowsAudio::AudioBoolStatus>("WindowsAudio::AudioBoolStatus");
    qRegisterMetaType<AudioDeviceInfoQt>("AudioDeviceInfoQt");

    d->initializeCom();
    if (!d->comAvailable)
    {
        emit errorOccurred(
            QStringLiteral("CoInitializeEx failed (HRESULT 0x%1).")
                .arg(static_cast<quint32>(d->comInitializationResult),
                     8, 16, QLatin1Char('0')));
        return;
    }

    const HRESULT enumeratorResult = d->createEnumerator();
    if (FAILED(enumeratorResult))
    {
        emit errorOccurred(
            QStringLiteral("Unable to create the Windows audio device enumerator (HRESULT 0x%1).")
                .arg(static_cast<quint32>(enumeratorResult),
                     8, 16, QLatin1Char('0')));
    }
}

WindowsAudioQtController::~WindowsAudioQtController()
{
    if (!d)
        return;

    // Already queued callback work is routed through a separate dispatcher.
    // Clear its owner before draining callbacks so no delayed notification can
    // dereference this controller while it is being destroyed.
    if (d->dispatcher)
        d->dispatcher->clearOwner();

    if (!d->unregisterCallbacks())
    {
        // An in-flight callback still owns a path into Private.  Retain the
        // complete Private object and its COM initialization reference for the
        // remaining process lifetime.  This is bounded and memory-safe; it is
        // preferable to either hanging shutdown or freeing callback state in
        // use by another thread.
        d = nullptr;
        return;
    }

    delete d->dispatcher;
    d->dispatcher = nullptr;

    // Release every persistent COM interface before balancing CoInitializeEx.
    d->releaseComInterfaces();
    d->releaseCom();

    delete d;
    d = nullptr;
}

QList<AudioDeviceInfoQt>
WindowsAudioQtController::listAudioDevices(bool captureOnly) const
{
    QList<AudioDeviceInfoQt> result;

    for (const auto& d0 : d->api.listAudioDevices(captureOnly))
        result.append(toQtInfo(d0));

    return result;
}

bool WindowsAudioQtController::selectMicByEndpointId(const QString& endpointId)
{
    auto mic = d->api.findMicByEndpointId(toWide(endpointId));
    if (!mic)
        return false;

    const bool sameEndpoint = d->selectedEndpointId == endpointId;
    d->selectedEndpointId = endpointId;

    // A Windows property change can rebind the same Qt endpoint while the
    // active effects-store representation is temporarily incomplete. Retain
    // only capability already confirmed for that exact endpoint; a genuinely
    // different endpoint always starts from fresh detection.
    if (!sameEndpoint)
        d->enhancementsCapabilityConfirmed = false;

    // A newly selected endpoint establishes a new callback baseline. Reset
    // cached values so the first refresh reads the new microphone rather than
    // comparing it with the previously controlled endpoint.
    d->lastGain = -1.0f;
    d->lastAgc = WindowsAudio::AudioBoolStatus::Unknown;
    d->lastEnhancements = WindowsAudio::AudioBoolStatus::Unknown;
    d->enhancementsUserSelectionValid = false;
    d->userSelectedEnhancements =
        WindowsAudio::AudioBoolStatus::Unknown;

    d->registerCallbacks();
    refreshStatuses();
    emit selectedMicChanged(endpointId);

    return true;
}

bool WindowsAudioQtController::selectMicByExactEndpointFriendlyName(const QString& endpointFriendlyName)
{
    auto mic = d->api.findMicByExactEndpointFriendlyName(toWide(endpointFriendlyName));
    if (!mic)
        return false;

    return selectMicByEndpointId(fromWide(mic->endpointId));
}

QList<AudioDeviceInfoQt>
WindowsAudioQtController::findMicBySubstring(const QString& micSubstring,
                                             const QString& deviceSubstring) const
{
    QList<AudioDeviceInfoQt> result;

    for (const auto& d0 : d->api.findMicBySubstring(toWide(micSubstring), toWide(deviceSubstring)))
        result.append(toQtInfo(d0));

    return result;
}

QString WindowsAudioQtController::selectedEndpointId() const
{
    return d->selectedEndpointId;
}

float WindowsAudioQtController::micGainPercent() const
{
    if (d->selectedEndpointId.isEmpty())
        return -1.0f;

    auto v = d->api.getMicGainPercent(toWide(d->selectedEndpointId));
    return v.value_or(-1.0f);
}

WindowsAudio::AudioBoolStatus WindowsAudioQtController::agcStatus() const
{
    if (d->selectedEndpointId.isEmpty())
        return WindowsAudio::AudioBoolStatus::Unknown;

    return d->api.getAgcStatus(toWide(d->selectedEndpointId));
}

bool WindowsAudioQtController::hasAudioEnhancements() const
{
    if (d->selectedEndpointId.isEmpty())
        return false;

    if (d->api.hasAudioEnhancements(toWide(d->selectedEndpointId)))
        d->enhancementsCapabilityConfirmed = true;

    return d->enhancementsCapabilityConfirmed;
}

WindowsAudio::AudioBoolStatus WindowsAudioQtController::audioEnhancementsStatus() const
{
    if (d->selectedEndpointId.isEmpty())
        return WindowsAudio::AudioBoolStatus::Unknown;

    // A successful explicit write is the effective state for this endpoint
    // binding. Windows can report the pre-restart value through queued
    // property notifications, so exposing that stale value to callers would
    // make the UI contradict the operation that just succeeded.
    if (d->enhancementsUserSelectionValid)
        return d->userSelectedEnhancements;

    return d->api.getAudioEnhancementsStatus(toWide(d->selectedEndpointId));
}

QString WindowsAudioQtController::audioEnhancementsDebugString() const
{
    if (d->selectedEndpointId.isEmpty())
        return QStringLiteral("No selected endpoint.");

    return fromWide(d->api.getAudioEnhancementsDebugString(toWide(d->selectedEndpointId)));
}

QString WindowsAudioQtController::audioEnhancementsDiagnostics() const
{
    if (d->selectedEndpointId.isEmpty())
        return QStringLiteral("No selected endpoint.");

    // Query the stateless API directly. Calling this class's
    // hasAudioEnhancements() would latch enhancementsCapabilityConfirmed and
    // destroy the distinction between a live detection and a retained one.
    const bool liveCapability =
        d->api.hasAudioEnhancements(toWide(d->selectedEndpointId));

    QString text;
    text += QStringLiteral("endpoint=") + d->selectedEndpointId;
    text += QStringLiteral(" | ");
    text += fromWide(
        d->api.getAudioEnhancementsDebugString(toWide(d->selectedEndpointId)));
    text += QStringLiteral(" | live capability: ")
        + (liveCapability ? QStringLiteral("yes") : QStringLiteral("no"));
    text += QStringLiteral(" | retained capability: ")
        + (d->enhancementsCapabilityConfirmed ? QStringLiteral("yes")
                                              : QStringLiteral("no"));
    text += QStringLiteral(" | write authority: ")
        + (d->enhancementsUserSelectionValid ? QStringLiteral("held")
                                             : QStringLiteral("none"));
    text += QStringLiteral(" | authoritative value: ")
        + QString::fromWCharArray(
              WindowsAudio::toString(d->userSelectedEnhancements));
    text += QStringLiteral(" | COM: ")
        + (d->comAvailable ? QStringLiteral("available")
                           : QStringLiteral("unavailable"));

    return text;
}

bool WindowsAudioQtController::setMicGainPercent(float percent)
{
    if (d->selectedEndpointId.isEmpty())
        return false;

    auto r = d->api.setMicGainPercent(toWide(d->selectedEndpointId), percent);
    if (!r.ok)
        emit errorOccurred(fromWide(r.message));

    refreshStatuses();
    return r.ok;
}

bool WindowsAudioQtController::setAgcEnabled(bool enabled)
{
    if (d->selectedEndpointId.isEmpty())
        return false;

    auto r = d->api.setAgcStatus(toWide(d->selectedEndpointId), enabled);
    if (!r.ok)
        emit errorOccurred(fromWide(r.message));

    refreshStatuses();
    return r.ok;
}

bool WindowsAudioQtController::setAudioEnhancementsEnabled(bool enabled)
{
    if (d->selectedEndpointId.isEmpty())
        return false;

    auto r = d->api.setAudioEnhancementsStatus(
        toWide(d->selectedEndpointId), enabled);
    if (!r.ok)
    {
        emit errorOccurred(fromWide(r.message));
        refreshStatuses();
        return false;
    }

    // SetPropertyValue/Commit success is authoritative for this endpoint
    // binding. Windows can immediately restart/re-enumerate the endpoint and
    // deliver callbacks containing the old property value. Retain the user's
    // explicit selection for this binding so those stale callbacks cannot
    // make a just-clicked checkbox turn itself off.
    const WindowsAudio::AudioBoolStatus requested = enabled
        ? WindowsAudio::AudioBoolStatus::Enabled
        : WindowsAudio::AudioBoolStatus::Disabled;
    d->enhancementsUserSelectionValid = true;
    d->userSelectedEnhancements = requested;
    d->lastEnhancements = requested;

    return true;
}

void WindowsAudioQtController::refreshStatuses()
{
    if (d->selectedEndpointId.isEmpty())
        return;

    const float gain = micGainPercent();
    constexpr float kGainPercentChangeEpsilon = 0.05f;
    if (gain >= 0.0f &&
        (d->lastGain < 0.0f ||
         std::fabs(gain - d->lastGain) > kGainPercentChangeEpsilon))
    {
        d->lastGain = gain;
        emit micGainChanged(d->selectedEndpointId, gain);
    }

    const auto agc = agcStatus();
    if (agc != d->lastAgc)
    {
        d->lastAgc = agc;
        emit agcStatusChanged(d->selectedEndpointId, agc);
    }

    // audioEnhancementsStatus() keeps a successful explicit selection
    // authoritative for this binding while still reading Windows on an
    // initial bind.
    const auto enhancements = audioEnhancementsStatus();
    if (enhancements != d->lastEnhancements)
    {
        d->lastEnhancements = enhancements;
        emit audioEnhancementsChanged(d->selectedEndpointId, enhancements);
    }
}

namespace
{

std::unique_ptr<WindowsAudioQtController> gMicrophoneController;
QPointer<MainWindow> gMicrophoneCallbackWindow;
bool gSuppressMicrophoneCallbacks = false;

bool statusIsSupported(WindowsAudio::AudioBoolStatus status)
{
    return status == WindowsAudio::AudioBoolStatus::Enabled
        || status == WindowsAudio::AudioBoolStatus::Disabled;
}

void ensureMicrophoneController()
{
    if (gMicrophoneController)
        return;

    gMicrophoneController = std::make_unique<WindowsAudioQtController>();

    QObject::connect(
        gMicrophoneController.get(),
        &WindowsAudioQtController::micGainChanged,
        gMicrophoneController.get(),
        [](const QString&, float percent) {
            if (gSuppressMicrophoneCallbacks || !gMicrophoneCallbackWindow)
                return;

            const float normalized =
                std::clamp(percent / 100.0f, 0.0f, 1.0f);
            emit gMicrophoneCallbackWindow->MicrophoneGainChanged(normalized);
        });

    QObject::connect(
        gMicrophoneController.get(),
        &WindowsAudioQtController::agcStatusChanged,
        gMicrophoneController.get(),
        [](const QString&, WindowsAudio::AudioBoolStatus status) {
            if (gSuppressMicrophoneCallbacks ||
                !gMicrophoneCallbackWindow ||
                !statusIsSupported(status)) {
                return;
            }

            emit gMicrophoneCallbackWindow->MicrophoneAgcStatusChanged(
                status == WindowsAudio::AudioBoolStatus::Enabled);
        });

    QObject::connect(
        gMicrophoneController.get(),
        &WindowsAudioQtController::audioEnhancementsChanged,
        gMicrophoneController.get(),
        [](const QString&, WindowsAudio::AudioBoolStatus status) {
            if (gSuppressMicrophoneCallbacks ||
                !gMicrophoneCallbackWindow ||
                !statusIsSupported(status)) {
                return;
            }

            emit gMicrophoneCallbackWindow->
                MicrophoneEnhancementsStatusChanged(
                    status == WindowsAudio::AudioBoolStatus::Enabled);
        });

    QObject::connect(
        gMicrophoneController.get(),
        &WindowsAudioQtController::errorOccurred,
        gMicrophoneController.get(),
        [](const QString& message) {
            qWarning() << "Windows microphone control:" << message;
            if (gMicrophoneCallbackWindow &&
                gMicrophoneCallbackWindow->statusBar())
            {
                gMicrophoneCallbackWindow->statusBar()->showMessage(
                    message, 8000);
            }
        });
}

} // namespace

void SetMicrophoneCallbackContext(MainWindow *window)
{
    gMicrophoneCallbackWindow = window;
}

bool ControlMicrophone(QString Name, const QByteArray& DeviceId)
{
    if (Name.isEmpty() && DeviceId.isEmpty()) {
        qWarning() << "No Windows input identity was provided.";
        return false;
    }

    const QString endpointId = QString::fromUtf8(DeviceId);
    const bool reselectingSameEndpoint =
        gMicrophoneController
        && !endpointId.isEmpty()
        && gMicrophoneController->selectedEndpointId() == endpointId;

    // Reuse the controller for an automatic rebind of the same exact endpoint
    // so a capability confirmed before a Windows effects-mode transition is
    // not discarded. Selecting another endpoint still performs full teardown.
    if (!reselectingSameEndpoint)
        ReleaseMicrophone();

    ensureMicrophoneController();

    // Selecting an endpoint reads the initial state of every supported control.
    // Suppress those baseline reads; callbacks are reserved for later changes.
    gSuppressMicrophoneCallbacks = true;

    // QAudioDevice::id() is the most specific identity Qt exposes.  Use it
    // first, then fall back to the exact friendly name for multimedia backends
    // whose device id is not the Windows endpoint id.
    bool selected = !endpointId.isEmpty() &&
        gMicrophoneController->selectMicByEndpointId(endpointId);
    if (!selected) {
        selected =
            gMicrophoneController->selectMicByExactEndpointFriendlyName(Name);
    }

    gSuppressMicrophoneCallbacks = false;

    if (!selected) {
        qWarning() << "Windows capture endpoint could not be mapped from"
                      " QMediaDevices:" << Name;
    }

    return selected;
}

bool MicrophoneHasGain()
{
    return gMicrophoneController
        && gMicrophoneController->micGainPercent() >= 0.0f;
}

bool MicrophoneHasAGC()
{
    return gMicrophoneController
        && statusIsSupported(gMicrophoneController->agcStatus());
}

bool MicrophoneHasEnhancements()
{
    return gMicrophoneController
        && gMicrophoneController->hasAudioEnhancements();
}

bool SetGain(float gain)
{
    if (!MicrophoneHasGain())
        return false;

    const float percent = std::clamp(gain, 0.0f, 1.0f) * 100.0f;
    return gMicrophoneController->setMicGainPercent(percent);
}

bool SetMicrophoneAGC(bool enabled)
{
    return MicrophoneHasAGC()
        && gMicrophoneController->setAgcEnabled(enabled);
}

bool SetMicrophoneEnhancements(bool enabled)
{
    return MicrophoneHasEnhancements()
        && gMicrophoneController->setAudioEnhancementsEnabled(enabled);
}

float GetGain()
{
    if (!MicrophoneHasGain())
        return -1.0f;

    return std::clamp(
        gMicrophoneController->micGainPercent() / 100.0f,
        0.0f,
        1.0f);
}

bool GetMicrophoneAGC()
{
    return MicrophoneHasAGC()
        && gMicrophoneController->agcStatus() ==
            WindowsAudio::AudioBoolStatus::Enabled;
}

bool GetMicrophoneEnhancements()
{
    return MicrophoneHasEnhancements()
        && gMicrophoneController->audioEnhancementsStatus() ==
            WindowsAudio::AudioBoolStatus::Enabled;
}

MicrophoneProcessingWrite ForceMicrophoneEnhancementsOff()
{
    if (!gMicrophoneController)
        return MicrophoneProcessingWrite::NotApplicable;

    if (gMicrophoneController->selectedEndpointId().isEmpty())
        return MicrophoneProcessingWrite::NotApplicable;

    // Intentionally no hasAudioEnhancements() test. On Windows the master
    // property PKEY_AudioEndpoint_Disable_SysFx is created when it is first
    // written and deleted whenever an effects mode is selected, so an endpoint
    // running Windows default or named effects reports no detectable control.
    // Testing capability here would skip the write on exactly the endpoints
    // that most need it, and would leave the property absent so that the next
    // detection attempt fails identically.
    //
    // Writing to an endpoint that genuinely has no effects is harmless: the
    // value is created but nothing consumes it.
    return gMicrophoneController->setAudioEnhancementsEnabled(false)
        ? MicrophoneProcessingWrite::Applied
        : MicrophoneProcessingWrite::Failed;
}

QString MicrophoneEnhancementsDiagnostics()
{
    if (!gMicrophoneController)
        return QStringLiteral("No Windows microphone controller is active.");

    return gMicrophoneController->audioEnhancementsDiagnostics();
}

void ReleaseMicrophone()
{
    if (!gMicrophoneController)
        return;

    gSuppressMicrophoneCallbacks = true;
    gMicrophoneController.reset();
    gSuppressMicrophoneCallbacks = false;
}

#endif
