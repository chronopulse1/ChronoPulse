#ifndef APPLECM108USBCONTROL_H
#define APPLECM108USBCONTROL_H

#include "AppleCm108Uac1Protocol.h"

#include <QString>

namespace AppleCm108UsbControl
{

constexpr unsigned short VendorId = AppleCm108Uac1Protocol::VendorId;
constexpr unsigned short ProductId = AppleCm108Uac1Protocol::ProductId;

/*
 * Structured result for exact-device discovery and non-seizing IOUSBHost
 * access. Keeping this state explicit avoids inferring device presence from
 * human-readable diagnostic strings.
 */
enum class DeviceStatus
{
    NotPresent,
    MultipleMatches,
    EnumerationFailed,
    AccessDenied,
    Ready
};

struct ProbeResult
{
    DeviceStatus deviceStatus = DeviceStatus::NotPresent;
    bool agcReadable = false;
    bool agcEnabled = false;
    bool volumeRangeReadable = false;
    double volumeCurrentDb = 0.0;
    double volumeMinimumDb = 0.0;
    double volumeMaximumDb = 0.0;
    double volumeResolutionDb = 0.0;
    QString diagnostics;

    bool directControlAvailable() const noexcept
    {
        return deviceStatus == DeviceStatus::Ready;
    }
};

/*
 * Probe the C-Media CM108 USB Audio Class 1.0 control endpoint.
 *
 * This helper deliberately requests ordinary, non-seizing access. It never
 * captures or resets the USB device and therefore never detaches Apple's USB
 * audio driver. If macOS refuses concurrent access, direct control is simply
 * reported unavailable and ChronoPulse falls back to its existing CoreAudio
 * path.
 */
ProbeResult Probe();

/* Read or write Feature Unit 10's UAC1 Automatic Gain Control selector. */
bool GetAutomaticGainControl(bool *enabled, QString *diagnostics = nullptr);
bool SetAutomaticGainControl(bool enabled, QString *diagnostics = nullptr);

/*
 * Set Feature Unit 10's master Volume control to the exact GET_MIN value that
 * the device advertises. This is used only for CM108 gain == 0 so the lowest
 * ChronoPulse setting cannot be rounded upward by a normalized scalar mapping.
 */
bool SetInputVolumeToMinimum(double *minimumDb = nullptr,
                             QString *diagnostics = nullptr);

} // namespace AppleCm108UsbControl

#endif // APPLECM108USBCONTROL_H
