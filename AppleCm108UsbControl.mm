#include "AppleCm108UsbControl.h"
#include "AppleCm108Uac1Protocol.h"

#if defined(Q_OS_APPLE)

#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>

#include <QtGlobal>
#include <QStringList>

#include <array>
#include <cstdint>

namespace AppleCm108UsbControl
{
namespace
{

namespace Protocol = AppleCm108Uac1Protocol;

QString describeNSError(NSError *error)
{
    if (!error)
        return QStringLiteral("unknown IOUSBHost error");

    return QStringLiteral("%1 (code %2)")
        .arg(QString::fromNSString(error.localizedDescription))
        .arg(error.code);
}

class ScopedUsbHostDevice
{
public:
    ScopedUsbHostDevice() = default;
    ~ScopedUsbHostDevice()
    {
        close();
    }

    ScopedUsbHostDevice(const ScopedUsbHostDevice&) = delete;
    ScopedUsbHostDevice& operator=(const ScopedUsbHostDevice&) = delete;

    DeviceStatus open(QString *diagnostics)
    {
        close();

        @autoreleasepool {
            CFMutableDictionaryRef matching =
                [IOUSBHostDevice createMatchingDictionaryWithVendorID:
                    [NSNumber numberWithUnsignedInt:VendorId]
                    productID:[NSNumber numberWithUnsignedInt:ProductId]
                    bcdDevice:nil
                    deviceClass:nil
                    deviceSubclass:nil
                    deviceProtocol:nil
                    speed:nil
                    productIDArray:nil];

            if (!matching) {
                setDiagnostics(diagnostics,
                    QStringLiteral("CM108 USB matching dictionary could not be created."));
                return DeviceStatus::EnumerationFailed;
            }

            io_iterator_t iterator = IO_OBJECT_NULL;
            const kern_return_t matchStatus = IOServiceGetMatchingServices(
                MACH_PORT_NULL, matching, &iterator);
            if (matchStatus != KERN_SUCCESS || iterator == IO_OBJECT_NULL) {
                setDiagnostics(diagnostics,
                    QStringLiteral("CM108 USB enumeration failed (IOReturn 0x%1).")
                        .arg(static_cast<unsigned int>(matchStatus), 8, 16, QLatin1Char('0')));
                return DeviceStatus::EnumerationFailed;
            }

            io_service_t selected = IO_OBJECT_NULL;
            unsigned int count = 0;
            for (;;) {
                io_service_t service = IOIteratorNext(iterator);
                if (service == IO_OBJECT_NULL)
                    break;

                ++count;
                if (selected == IO_OBJECT_NULL)
                    selected = service;
                else
                    IOObjectRelease(service);
            }
            IOObjectRelease(iterator);

            if (count == 0) {
                setDiagnostics(diagnostics,
                    QStringLiteral("No USB device with VID 0x0D8C / PID 0x013C is connected."));
                return DeviceStatus::NotPresent;
            }

            if (count != 1) {
                if (selected != IO_OBJECT_NULL)
                    IOObjectRelease(selected);
                setDiagnostics(diagnostics,
                    QStringLiteral("%1 CM108 devices with VID 0x0D8C / PID 0x013C are connected; "
                                   "direct control is disabled to avoid changing the wrong device.")
                        .arg(count));
                return DeviceStatus::MultipleMatches;
            }

            NSError *error = nil;
            // IMPORTANT: use default/non-seizing access only. Do not use
            // DeviceCapture or DeviceSeize; those options can terminate the
            // system USB-audio driver and interrupt capture.
            mDevice = [[IOUSBHostDevice alloc]
                initWithIOService:selected
                queue:nil
                error:&error
                interestHandler:nil];
            IOObjectRelease(selected);

            if (!mDevice) {
                setDiagnostics(diagnostics,
                    QStringLiteral("CM108 was found, but macOS denied non-seizing access to its "
                                   "USB control endpoint: %1. No driver capture was attempted.")
                        .arg(describeNSError(error)));
                return DeviceStatus::AccessDenied;
            }

            setDiagnostics(diagnostics,
                QStringLiteral("CM108 direct USB control endpoint opened without seizing the device."));
            return DeviceStatus::Ready;
        }
    }

    IOUSBHostDevice *device() const { return mDevice; }

private:
    static void setDiagnostics(QString *target, const QString& text)
    {
        if (target)
            *target = text;
    }

    void close()
    {
        if (!mDevice)
            return;

        @autoreleasepool {
            [mDevice destroy];
            [mDevice release];
            mDevice = nil;
        }
    }

    IOUSBHostDevice *mDevice = nil;
};

std::uint16_t controlValue(std::uint8_t selector)
{
    return Protocol::controlValue(selector);
}

std::uint16_t controlIndex()
{
    return Protocol::controlIndex();
}

bool transfer(IOUSBHostDevice *device,
              std::uint8_t requestType,
              std::uint8_t requestCode,
              std::uint8_t selector,
              NSMutableData *data,
              QString *diagnostics)
{
    if (!device || !data)
        return false;

    IOUSBDeviceRequest request {};
    request.bmRequestType = requestType;
    request.bRequest = requestCode;
    request.wValue = controlValue(selector);
    request.wIndex = controlIndex();
    request.wLength = static_cast<std::uint16_t>(data.length);

    NSError *error = nil;
    NSUInteger bytesTransferred = 0;
    const BOOL ok = [device sendDeviceRequest:request
                                          data:data
                              bytesTransferred:&bytesTransferred
                                         error:&error];
    if (!ok || bytesTransferred != data.length) {
        if (diagnostics) {
            *diagnostics = QStringLiteral(
                "CM108 UAC1 request failed (selector 0x%1, request 0x%2): %3; "
                "%4/%5 bytes transferred.")
                .arg(selector, 2, 16, QLatin1Char('0'))
                .arg(requestCode, 2, 16, QLatin1Char('0'))
                .arg(describeNSError(error))
                .arg(bytesTransferred)
                .arg(data.length);
        }
        return false;
    }

    return true;
}

bool getByteControl(IOUSBHostDevice *device,
                    std::uint8_t selector,
                    std::uint8_t requestCode,
                    std::uint8_t *value,
                    QString *diagnostics)
{
    if (!value)
        return false;

    @autoreleasepool {
        NSMutableData *data = [NSMutableData dataWithLength:1];
        if (!transfer(device, Protocol::ClassInterfaceIn, requestCode,
                      selector, data, diagnostics)) {
            return false;
        }

        const auto *bytes = static_cast<const std::uint8_t *>(data.bytes);
        *value = bytes[0];
        return true;
    }
}

bool setByteControl(IOUSBHostDevice *device,
                    std::uint8_t selector,
                    std::uint8_t value,
                    QString *diagnostics)
{
    @autoreleasepool {
        NSMutableData *data = [NSMutableData dataWithBytes:&value length:1];
        return transfer(device, Protocol::ClassInterfaceOut, Protocol::SetCur,
                        selector, data, diagnostics);
    }
}

bool getSignedDbControl(IOUSBHostDevice *device,
                        std::uint8_t requestCode,
                        std::int16_t *rawValue,
                        QString *diagnostics)
{
    if (!rawValue)
        return false;

    @autoreleasepool {
        NSMutableData *data = [NSMutableData dataWithLength:2];
        if (!transfer(device, Protocol::ClassInterfaceIn, requestCode,
                      Protocol::VolumeControlSelector, data, diagnostics)) {
            return false;
        }

        const auto *bytes = static_cast<const std::uint8_t *>(data.bytes);
        *rawValue = Protocol::decodeSignedDb({{bytes[0], bytes[1]}});
        return true;
    }
}

bool setSignedDbControl(IOUSBHostDevice *device,
                        std::int16_t rawValue,
                        QString *diagnostics)
{
    const std::array<std::uint8_t, 2> bytes = Protocol::encodeSignedDb(rawValue);

    @autoreleasepool {
        NSMutableData *data = [NSMutableData dataWithBytes:bytes.data()
                                                    length:bytes.size()];
        return transfer(device, Protocol::ClassInterfaceOut, Protocol::SetCur,
                        Protocol::VolumeControlSelector, data, diagnostics);
    }
}

double dbFromRaw(std::int16_t raw)
{
    return Protocol::decibelsFromRaw(raw);
}

} // namespace

ProbeResult Probe()
{
    ProbeResult result;

    @autoreleasepool {
        QString openDiagnostics;
        ScopedUsbHostDevice host;
        result.deviceStatus = host.open(&openDiagnostics);
        if (result.deviceStatus != DeviceStatus::Ready) {
            result.diagnostics = openDiagnostics;
            return result;
        }

        QStringList notes;
        notes << openDiagnostics;

        std::uint8_t agc = 0;
        QString agcDiagnostics;
        if (getByteControl(host.device(), Protocol::AutomaticGainControlSelector,
                           Protocol::GetCur, &agc, &agcDiagnostics)) {
            result.agcReadable = true;
            result.agcEnabled = agc != 0;
            notes << QStringLiteral("UAC1 Feature Unit 10 AGC=%1.")
                         .arg(result.agcEnabled ? QStringLiteral("On")
                                                : QStringLiteral("Off"));
        } else {
            notes << agcDiagnostics;
        }

        std::int16_t current = 0;
        std::int16_t minimum = 0;
        std::int16_t maximum = 0;
        std::int16_t resolution = 0;
        QString volumeDiagnostics;
        if (getSignedDbControl(host.device(), Protocol::GetCur, &current, &volumeDiagnostics)
            && getSignedDbControl(host.device(), Protocol::GetMin, &minimum, &volumeDiagnostics)
            && getSignedDbControl(host.device(), Protocol::GetMax, &maximum, &volumeDiagnostics)
            && getSignedDbControl(host.device(), Protocol::GetRes, &resolution, &volumeDiagnostics)) {
            result.volumeRangeReadable = true;
            result.volumeCurrentDb = dbFromRaw(current);
            result.volumeMinimumDb = dbFromRaw(minimum);
            result.volumeMaximumDb = dbFromRaw(maximum);
            result.volumeResolutionDb = dbFromRaw(resolution);
            notes << QStringLiteral(
                "UAC1 Feature Unit 10 volume: current=%1 dB, min=%2 dB, max=%3 dB, step=%4 dB.")
                .arg(result.volumeCurrentDb, 0, 'f', 2)
                .arg(result.volumeMinimumDb, 0, 'f', 2)
                .arg(result.volumeMaximumDb, 0, 'f', 2)
                .arg(result.volumeResolutionDb, 0, 'f', 2);
        } else if (!volumeDiagnostics.isEmpty()) {
            notes << volumeDiagnostics;
        }

        result.diagnostics = notes.join(QLatin1Char(' '));
        return result;
    }
}

bool GetAutomaticGainControl(bool *enabled, QString *diagnostics)
{
    if (!enabled)
        return false;

    @autoreleasepool {
        ScopedUsbHostDevice host;
        QString openDiagnostics;
        if (host.open(&openDiagnostics) != DeviceStatus::Ready) {
            if (diagnostics)
                *diagnostics = openDiagnostics;
            return false;
        }

        std::uint8_t raw = 0;
        QString requestDiagnostics;
        if (!getByteControl(host.device(), Protocol::AutomaticGainControlSelector,
                            Protocol::GetCur, &raw, &requestDiagnostics)) {
            if (diagnostics)
                *diagnostics = requestDiagnostics;
            return false;
        }

        *enabled = raw != 0;
        if (diagnostics) {
            *diagnostics = QStringLiteral("CM108 hardware AGC read back %1.")
                .arg(*enabled ? QStringLiteral("On") : QStringLiteral("Off"));
        }
        return true;
    }
}

bool SetAutomaticGainControl(bool enabled, QString *diagnostics)
{
    @autoreleasepool {
        ScopedUsbHostDevice host;
        QString openDiagnostics;
        if (host.open(&openDiagnostics) != DeviceStatus::Ready) {
            if (diagnostics)
                *diagnostics = openDiagnostics;
            return false;
        }

        QString writeDiagnostics;
        if (!setByteControl(host.device(), Protocol::AutomaticGainControlSelector,
                            enabled ? 1 : 0, &writeDiagnostics)) {
            if (diagnostics)
                *diagnostics = writeDiagnostics;
            return false;
        }

        std::uint8_t readback = 0xff;
        QString readDiagnostics;
        if (!getByteControl(host.device(), Protocol::AutomaticGainControlSelector,
                            Protocol::GetCur, &readback, &readDiagnostics)) {
            if (diagnostics) {
                *diagnostics = QStringLiteral("CM108 AGC write was accepted, but readback failed: %1")
                    .arg(readDiagnostics);
            }
            return false;
        }

        const bool matches = (readback != 0) == enabled;
        if (diagnostics) {
            *diagnostics = matches
                ? QStringLiteral("CM108 hardware AGC set to %1 and verified.")
                      .arg(enabled ? QStringLiteral("On") : QStringLiteral("Off"))
                : QStringLiteral("CM108 AGC readback did not match the requested state.");
        }
        return matches;
    }
}

bool SetInputVolumeToMinimum(double *minimumDb, QString *diagnostics)
{
    @autoreleasepool {
        ScopedUsbHostDevice host;
        QString openDiagnostics;
        if (host.open(&openDiagnostics) != DeviceStatus::Ready) {
            if (diagnostics)
                *diagnostics = openDiagnostics;
            return false;
        }

        std::int16_t minimum = 0;
        QString minDiagnostics;
        if (!getSignedDbControl(host.device(), Protocol::GetMin,
                                &minimum, &minDiagnostics)) {
            if (diagnostics)
                *diagnostics = minDiagnostics;
            return false;
        }

        if (!setSignedDbControl(host.device(), minimum, diagnostics))
            return false;

        std::int16_t readback = 0;
        QString readDiagnostics;
        if (!getSignedDbControl(host.device(), Protocol::GetCur,
                                &readback, &readDiagnostics)) {
            if (diagnostics) {
                *diagnostics = QStringLiteral(
                    "CM108 minimum-volume write was accepted, but readback failed: %1")
                    .arg(readDiagnostics);
            }
            return false;
        }

        const double minDb = dbFromRaw(minimum);
        if (minimumDb)
            *minimumDb = minDb;

        if (readback != minimum) {
            if (diagnostics) {
                *diagnostics = QStringLiteral(
                    "CM108 volume minimum requested (%1 dB), but readback was %2 dB.")
                    .arg(minDb, 0, 'f', 2)
                    .arg(dbFromRaw(readback), 0, 'f', 2);
            }
            return false;
        }

        if (diagnostics) {
            *diagnostics = QStringLiteral(
                "CM108 UAC1 input volume forced to its advertised minimum of %1 dB and verified.")
                .arg(minDb, 0, 'f', 2);
        }
        return true;
    }
}

} // namespace AppleCm108UsbControl

#endif // Q_OS_APPLE
