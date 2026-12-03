#include <QtGlobal>
#if defined(Q_OS_APPLE)

#include "AppleAudio.h"
#include "AppleCm108UsbControl.h"
#include "MainWindow.h"

#include <CoreAudio/CoreAudio.h>

#include <QAudioDevice>
#include <QDebug>
#include <QMediaDevices>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <vector>

namespace
{

constexpr AudioObjectPropertySelector kVirtualMasterGainSelector =
    static_cast<AudioObjectPropertySelector>(0x766d766c); // 'vmvl'
constexpr float kGainChangeEpsilon = 0.0005f;

class CallbackGate
{
public:
    bool enter()
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (!mAccepting)
            return false;
        ++mActiveCallbacks;
        return true;
    }

    void leave()
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mActiveCallbacks > 0)
            --mActiveCallbacks;
        if (mActiveCallbacks == 0)
            mIdle.notify_all();
    }

    void start()
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mAccepting = true;
    }

    void stopAndWait()
    {
        std::unique_lock<std::mutex> lock(mMutex);
        mAccepting = false;
        mIdle.wait(lock, [this] { return mActiveCallbacks == 0; });
    }

private:
    std::mutex mMutex;
    std::condition_variable mIdle;
    bool mAccepting = false;
    unsigned int mActiveCallbacks = 0;
};

class ScopedCallback final
{
public:
    explicit ScopedCallback(CallbackGate& gate)
        : mGate(gate), mEntered(gate.enter())
    {
    }

    ~ScopedCallback()
    {
        if (mEntered)
            mGate.leave();
    }

    explicit operator bool() const { return mEntered; }

private:
    CallbackGate& mGate;
    bool mEntered = false;
};

struct AppleMicrophoneState
{
    std::atomic<MainWindow*> callbackWindow { nullptr };
    CallbackGate callbackGate;
    AudioObjectID deviceId = kAudioObjectUnknown;
    AudioObjectPropertyAddress gainAddress {
        kAudioDevicePropertyVolumeScalar,
        kAudioDevicePropertyScopeInput,
        kAudioObjectPropertyElementMain
    };
    std::array<AudioObjectPropertyAddress, 2> listenerAddresses {};
    std::size_t listenerCount = 0;
    bool hasGain = false;
    bool cm108DirectControl = false;
    bool cm108AgcControl = false;
    QString cm108Diagnostics;
    std::atomic<float> lastGain { 0.0f };
    std::atomic_bool haveLastGain { false };
};

AppleMicrophoneState gMicrophone;

bool findUniqueQMediaInput(const QString& description,
                           QAudioDevice *matchedDevice)
{
    if (!matchedDevice)
        return false;

    bool found = false;
    for (const QAudioDevice& device : QMediaDevices::audioInputs()) {
        if (device.description() != description)
            continue;

        // ControlMicrophone() prefers the exact Qt device ID. This is only a
        // conservative fallback; refuse an ambiguous name instead of silently
        // controlling the wrong physical microphone.
        if (found)
            return false;

        *matchedDevice = device;
        found = true;
    }

    return found;
}

AudioObjectID findInputDeviceByUid(const QByteArray& targetUid)
{
    if (targetUid.isEmpty())
        return kAudioObjectUnknown;

    const AudioObjectPropertyAddress devicesAddress {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    UInt32 bytes = 0;
    OSStatus status = AudioObjectGetPropertyDataSize(
        kAudioObjectSystemObject,
        &devicesAddress,
        0,
        nullptr,
        &bytes);
    if (status != noErr || bytes < sizeof(AudioObjectID))
        return kAudioObjectUnknown;

    std::vector<AudioObjectID> devices(bytes / sizeof(AudioObjectID));
    status = AudioObjectGetPropertyData(
        kAudioObjectSystemObject,
        &devicesAddress,
        0,
        nullptr,
        &bytes,
        devices.data());
    if (status != noErr)
        return kAudioObjectUnknown;

    const AudioObjectPropertyAddress uidAddress {
        kAudioDevicePropertyDeviceUID,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    const QString requestedUid = QString::fromUtf8(targetUid);
    for (AudioObjectID deviceId : devices) {
        CFStringRef deviceUid = nullptr;
        UInt32 uidBytes = sizeof(deviceUid);
        status = AudioObjectGetPropertyData(
            deviceId,
            &uidAddress,
            0,
            nullptr,
            &uidBytes,
            &deviceUid);
        if (status != noErr || !deviceUid)
            continue;

        const QString currentUid = QString::fromCFString(deviceUid);
        CFRelease(deviceUid);
        if (currentUid == requestedUid)
            return deviceId;
    }

    return kAudioObjectUnknown;
}

AudioObjectID findInputDeviceByName(const QString& targetName)
{
    const AudioObjectPropertyAddress devicesAddress {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    UInt32 bytes = 0;
    OSStatus status = AudioObjectGetPropertyDataSize(
        kAudioObjectSystemObject,
        &devicesAddress,
        0,
        nullptr,
        &bytes);
    if (status != noErr || bytes < sizeof(AudioObjectID))
        return kAudioObjectUnknown;

    std::vector<AudioObjectID> devices(bytes / sizeof(AudioObjectID));
    status = AudioObjectGetPropertyData(
        kAudioObjectSystemObject,
        &devicesAddress,
        0,
        nullptr,
        &bytes,
        devices.data());
    if (status != noErr)
        return kAudioObjectUnknown;

    const AudioObjectPropertyAddress nameAddress {
        kAudioObjectPropertyName,
        kAudioDevicePropertyScopeInput,
        kAudioObjectPropertyElementMain
    };

    for (AudioObjectID deviceId : devices) {
        CFStringRef deviceName = nullptr;
        UInt32 nameBytes = sizeof(deviceName);
        status = AudioObjectGetPropertyData(
            deviceId,
            &nameAddress,
            0,
            nullptr,
            &nameBytes,
            &deviceName);
        if (status != noErr || !deviceName)
            continue;

        const QString currentName = QString::fromCFString(deviceName);
        CFRelease(deviceName);
        if (currentName == targetName)
            return deviceId;
    }

    return kAudioObjectUnknown;
}

bool propertyIsReadableAndSettable(
    AudioObjectID deviceId,
    const AudioObjectPropertyAddress& address)
{
    if (!AudioObjectHasProperty(deviceId, &address))
        return false;

    Boolean settable = false;
    return AudioObjectIsPropertySettable(deviceId, &address, &settable) == noErr
        && settable;
}

bool readUInt32Property(AudioObjectID deviceId,
                        const AudioObjectPropertyAddress& address,
                        UInt32 *value)
{
    if (!value || !AudioObjectHasProperty(deviceId, &address))
        return false;

    UInt32 bytes = sizeof(*value);
    return AudioObjectGetPropertyData(
        deviceId, &address, 0, nullptr, &bytes, value) == noErr;
}

bool readStringProperty(AudioObjectID deviceId,
                        const AudioObjectPropertyAddress& address,
                        QString *value)
{
    if (!value || !AudioObjectHasProperty(deviceId, &address))
        return false;

    CFStringRef text = nullptr;
    UInt32 bytes = sizeof(text);
    const OSStatus status = AudioObjectGetPropertyData(
        deviceId, &address, 0, nullptr, &bytes, &text);
    if (status != noErr || !text)
        return false;

    *value = QString::fromCFString(text);
    CFRelease(text);
    return true;
}

bool selectedCoreAudioDeviceLooksLikeCm108(AudioObjectID deviceId,
                                              const QString& deviceName)
{
    // The exact 0D8C:013C descriptor reports this USB product string. Requiring
    // it in addition to USB transport + C-Media manufacturer avoids touching a
    // different C-Media interface when several USB audio products are present.
    if (deviceName.compare(QStringLiteral("USB PnP Sound Device"),
                           Qt::CaseInsensitive) != 0) {
        return false;
    }

    const AudioObjectPropertyAddress transportAddress {
        kAudioDevicePropertyTransportType,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    UInt32 transport = 0;
    if (!readUInt32Property(deviceId, transportAddress, &transport)
        || transport != kAudioDeviceTransportTypeUSB) {
        return false;
    }

    const AudioObjectPropertyAddress manufacturerAddress {
        kAudioObjectPropertyManufacturer,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    QString manufacturer;
    if (!readStringProperty(deviceId, manufacturerAddress, &manufacturer))
        return false;

    return manufacturer.contains(QStringLiteral("C-Media"),
                                 Qt::CaseInsensitive);
}

bool findGainAddress(AudioObjectID deviceId,
                       AudioObjectPropertyAddress *address)
{
    if (!address || deviceId == kAudioObjectUnknown)
        return false;

    const std::array<AudioObjectPropertyAddress, 3> candidates {{
        { kAudioDevicePropertyVolumeScalar,
          kAudioDevicePropertyScopeInput,
          kAudioObjectPropertyElementMain },
        { kVirtualMasterGainSelector,
          kAudioDevicePropertyScopeInput,
          kAudioObjectPropertyElementMain },
        { kAudioDevicePropertyVolumeScalar,
          kAudioDevicePropertyScopeInput,
          1 }
    }};

    for (const AudioObjectPropertyAddress& candidate : candidates) {
        if (!propertyIsReadableAndSettable(deviceId, candidate))
            continue;

        if (candidate.mSelector == kAudioDevicePropertyVolumeScalar &&
            candidate.mElement == 1) {
            AudioObjectPropertyAddress channel2 = candidate;
            channel2.mElement = 2;
            if (AudioObjectHasProperty(deviceId, &channel2) &&
                !propertyIsReadableAndSettable(deviceId, channel2)) {
                continue;
            }
        }

        *address = candidate;
        return true;
    }

    return false;
}

bool readGainAtAddress(AudioObjectID deviceId,
                         const AudioObjectPropertyAddress& address,
                         float *gain)
{
    if (!gain || deviceId == kAudioObjectUnknown)
        return false;

    Float32 scalar = 0.0f;
    UInt32 bytes = sizeof(scalar);
    const OSStatus status = AudioObjectGetPropertyData(
        deviceId,
        &address,
        0,
        nullptr,
        &bytes,
        &scalar);
    if (status != noErr)
        return false;

    *gain = std::clamp(static_cast<float>(scalar), 0.0f, 1.0f);
    return true;
}

void publishGainIfChanged(float gain)
{
    if (gain < 0.0f)
        return;

    const bool hadPrevious = gMicrophone.haveLastGain.exchange(true);
    const float previous = gMicrophone.lastGain.exchange(gain);
    if (hadPrevious && std::fabs(previous - gain) <= kGainChangeEpsilon)
        return;

    MainWindow * const window =
        gMicrophone.callbackWindow.load(std::memory_order_acquire);
    if (window)
        emit window->MicrophoneGainChanged(gain);
}

OSStatus gainChangeListener(AudioObjectID,
                              UInt32,
                              const AudioObjectPropertyAddress[],
                              void*)
{
    ScopedCallback callback(gMicrophone.callbackGate);
    if (!callback)
        return noErr;

    publishGainIfChanged(GetGain());
    return noErr;
}

void stopGainListening()
{
    if (gMicrophone.deviceId == kAudioObjectUnknown)
        return;

    for (std::size_t i = 0; i < gMicrophone.listenerCount; ++i) {
        AudioObjectRemovePropertyListener(
            gMicrophone.deviceId,
            &gMicrophone.listenerAddresses[i],
            gainChangeListener,
            nullptr);
    }
    gMicrophone.listenerCount = 0;
}

void startGainListening()
{
    if (!gMicrophone.hasGain ||
        gMicrophone.deviceId == kAudioObjectUnknown) {
        return;
    }

    gMicrophone.listenerCount = 0;
    gMicrophone.listenerAddresses[gMicrophone.listenerCount++] =
        gMicrophone.gainAddress;

    if (gMicrophone.gainAddress.mSelector ==
            kAudioDevicePropertyVolumeScalar &&
        gMicrophone.gainAddress.mElement == 1) {
        AudioObjectPropertyAddress channel2 = gMicrophone.gainAddress;
        channel2.mElement = 2;
        if (AudioObjectHasProperty(gMicrophone.deviceId, &channel2))
            gMicrophone.listenerAddresses[gMicrophone.listenerCount++] = channel2;
    }

    std::size_t successful = 0;
    for (std::size_t i = 0; i < gMicrophone.listenerCount; ++i) {
        if (AudioObjectAddPropertyListener(
                gMicrophone.deviceId,
                &gMicrophone.listenerAddresses[i],
                gainChangeListener,
                nullptr) == noErr) {
            gMicrophone.listenerAddresses[successful++] =
                gMicrophone.listenerAddresses[i];
        }
    }
    gMicrophone.listenerCount = successful;
}

} // namespace

void SetMicrophoneCallbackContext(MainWindow *window)
{
    gMicrophone.callbackWindow.store(window, std::memory_order_release);
}

bool ControlMicrophone(QString Name, const QByteArray& DeviceId)
{
    ReleaseMicrophone();

    // Qt's macOS device id normally carries the CoreAudio device UID.  Prefer
    // that stable identifier, then retain exact-name lookup as a conservative
    // fallback for Qt multimedia backends that expose a different id format.
    AudioObjectID deviceId = findInputDeviceByUid(DeviceId);
    if (deviceId == kAudioObjectUnknown) {
        QAudioDevice qMediaDevice;
        if (Name.isEmpty() || !findUniqueQMediaInput(Name, &qMediaDevice)) {
            qWarning() << "Unable to resolve a unique CoreAudio input:"
                       << Name;
            return false;
        }
        deviceId = findInputDeviceByUid(qMediaDevice.id());
    }
    if (deviceId == kAudioObjectUnknown)
        deviceId = findInputDeviceByName(Name);

    if (deviceId == kAudioObjectUnknown) {
        qWarning() << "CoreAudio input device was not found:" << Name;
        return false;
    }

    gMicrophone.deviceId = deviceId;

    // The CM108 (0D8C:013C) advertises a UAC1 Automatic Gain Control on its
    // input Feature Unit, but Apple's USB-audio/CoreAudio layer does not expose
    // that selector. Probe it directly only when the selected CoreAudio device
    // is a C-Media USB input. The USB helper itself additionally requires one
    // and only one exact VID/PID match and never seizes the device.
    if (selectedCoreAudioDeviceLooksLikeCm108(deviceId, Name)) {
        const AppleCm108UsbControl::ProbeResult cm108 =
            AppleCm108UsbControl::Probe();
        gMicrophone.cm108DirectControl = cm108.directControlAvailable();
        gMicrophone.cm108AgcControl =
            gMicrophone.cm108DirectControl && cm108.agcReadable;
        gMicrophone.cm108Diagnostics = cm108.diagnostics;

        qInfo().noquote() << "CM108 USB input probe:"
                          << gMicrophone.cm108Diagnostics;

        // Unlike ordinary endpoint binding, the CM108 must not be left with
        // its device-side UAC1 AGC enabled.  This AGC lives in the USB audio
        // device itself and can raise the signal before ChronoPulse receives
        // the samples.  Disable it as soon as this exact VID/PID is selected,
        // verify the write by readback, and keep the existing Live-start
        // policy as a second safeguard.
        if (gMicrophone.cm108AgcControl && cm108.agcEnabled) {
            QString agcDiagnostics;
            if (AppleCm108UsbControl::SetAutomaticGainControl(
                    false, &agcDiagnostics)) {
                qInfo().noquote() << agcDiagnostics;
                if (!gMicrophone.cm108Diagnostics.isEmpty())
                    gMicrophone.cm108Diagnostics += QLatin1Char(' ');
                gMicrophone.cm108Diagnostics += agcDiagnostics;
            } else {
                qWarning().noquote()
                    << "CM108 AGC could not be disabled during endpoint bind:"
                    << agcDiagnostics;
                if (!gMicrophone.cm108Diagnostics.isEmpty())
                    gMicrophone.cm108Diagnostics += QLatin1Char(' ');
                gMicrophone.cm108Diagnostics +=
                    QStringLiteral("AGC bind-disable failed: ") + agcDiagnostics;
            }
        }
    }

    gMicrophone.hasGain =
        findGainAddress(deviceId, &gMicrophone.gainAddress);

    if (gMicrophone.hasGain) {
        const float initialGain = GetGain();
        if (initialGain < 0.0f) {
            // Capability means the control is both writable and readable.
            gMicrophone.hasGain = false;
        }
        else {
            gMicrophone.lastGain.store(initialGain);
            gMicrophone.haveLastGain.store(true);
            gMicrophone.callbackGate.start();
            startGainListening();
        }
    }

    return true;
}

bool MicrophoneHasGain()
{
    return gMicrophone.deviceId != kAudioObjectUnknown
        && gMicrophone.hasGain;
}

bool MicrophoneHasAGC()
{
    return gMicrophone.deviceId != kAudioObjectUnknown
        && gMicrophone.cm108AgcControl;
}

bool MicrophoneHasEnhancements()
{
    return false;
}

bool SetGain(float gain)
{
    if (!MicrophoneHasGain())
        return false;

    const Float32 scalar = std::clamp(gain, 0.0f, 1.0f);
    const OSStatus status = AudioObjectSetPropertyData(
        gMicrophone.deviceId,
        &gMicrophone.gainAddress,
        0,
        nullptr,
        sizeof(scalar),
        &scalar);
    if (status != noErr)
        return false;

    if (gMicrophone.gainAddress.mSelector ==
            kAudioDevicePropertyVolumeScalar &&
        gMicrophone.gainAddress.mElement == 1) {
        AudioObjectPropertyAddress channel2 = gMicrophone.gainAddress;
        channel2.mElement = 2;
        if (AudioObjectHasProperty(gMicrophone.deviceId, &channel2)) {
            const OSStatus channelStatus = AudioObjectSetPropertyData(
                gMicrophone.deviceId,
                &channel2,
                0,
                nullptr,
                sizeof(scalar),
                &scalar);
            if (channelStatus != noErr)
                return false;
        }
    }

    // For the known CM108 input, make 0% unambiguous: ask the device for the
    // UAC1 Volume GET_MIN value and write that exact signed 8.8-dB value back.
    // This is not software attenuation; it is the device's hardware USB-audio
    // control. Failure is logged but does not invalidate the successful
    // CoreAudio write above.
    if (gMicrophone.cm108DirectControl && scalar <= kGainChangeEpsilon) {
        double minimumDb = 0.0;
        QString diagnostics;
        if (AppleCm108UsbControl::SetInputVolumeToMinimum(
                &minimumDb, &diagnostics)) {
            qInfo().noquote() << diagnostics;
        } else {
            qWarning().noquote()
                << "CM108 exact minimum-volume request failed:" << diagnostics;
        }
    }

    // CoreAudio normally sends a property notification for this write.  Read
    // back immediately as well so the public setter has deterministic callback
    // behavior; the listener's duplicate suppression prevents a second event.
    publishGainIfChanged(GetGain());
    return true;
}

bool SetMicrophoneAGC(bool enabled)
{
    if (!MicrophoneHasAGC())
        return false;

    QString diagnostics;
    const bool ok = AppleCm108UsbControl::SetAutomaticGainControl(
        enabled, &diagnostics);
    if (ok)
        qInfo().noquote() << diagnostics;
    else
        qWarning().noquote() << "CM108 AGC request failed:" << diagnostics;
    return ok;
}

bool SetMicrophoneEnhancements(bool)
{
    return false;
}

float GetGain()
{
    if (!MicrophoneHasGain())
        return -1.0f;

    float first = 0.0f;
    if (!readGainAtAddress(
            gMicrophone.deviceId,
            gMicrophone.gainAddress,
            &first)) {
        return -1.0f;
    }

    if (gMicrophone.gainAddress.mSelector !=
            kAudioDevicePropertyVolumeScalar ||
        gMicrophone.gainAddress.mElement != 1) {
        return first;
    }

    AudioObjectPropertyAddress channel2 = gMicrophone.gainAddress;
    channel2.mElement = 2;
    float second = 0.0f;
    if (!AudioObjectHasProperty(gMicrophone.deviceId, &channel2) ||
        !readGainAtAddress(gMicrophone.deviceId, channel2, &second)) {
        return first;
    }

    return (first + second) * 0.5f;
}

bool GetMicrophoneAGC()
{
    if (!MicrophoneHasAGC())
        return false;

    bool enabled = false;
    QString diagnostics;
    if (!AppleCm108UsbControl::GetAutomaticGainControl(
            &enabled, &diagnostics)) {
        qWarning().noquote() << "CM108 AGC read failed:" << diagnostics;
        return false;
    }

    return enabled;
}

bool GetMicrophoneEnhancements()
{
    return false;
}

MicrophoneProcessingWrite ForceMicrophoneEnhancementsOff()
{
    // CoreAudio exposes no master system-effects property to write.
    return MicrophoneProcessingWrite::NotApplicable;
}

QString MicrophoneEnhancementsDiagnostics()
{
    // CoreAudio exposes no master system-effects property equivalent to the
    // Windows Disable_SysFx model. Include the independent CM108 USB probe
    // result when applicable so a Mac test log shows whether the device's UAC1
    // AGC and true dB volume range were reachable.
    QString diagnostics = QStringLiteral(
        "CoreAudio exposes no microphone enhancements control.");
    if (!gMicrophone.cm108Diagnostics.isEmpty())
        diagnostics += QStringLiteral(" CM108: ") + gMicrophone.cm108Diagnostics;
    return diagnostics;
}

void ReleaseMicrophone()
{
    // Close the callback gate before unregistering listeners. Any callback
    // already in progress is allowed to finish before selected-device state is
    // cleared, so teardown cannot race a CoreAudio system thread.
    gMicrophone.callbackGate.stopAndWait();
    stopGainListening();
    gMicrophone.deviceId = kAudioObjectUnknown;
    gMicrophone.hasGain = false;
    gMicrophone.cm108DirectControl = false;
    gMicrophone.cm108AgcControl = false;
    gMicrophone.cm108Diagnostics.clear();
    gMicrophone.listenerCount = 0;
    gMicrophone.haveLastGain.store(false);
}

#endif // Q_OS_APPLE
