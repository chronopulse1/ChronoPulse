#ifndef APPLECM108UAC1PROTOCOL_H
#define APPLECM108UAC1PROTOCOL_H

#include <array>
#include <cstdint>

/*
 * USB Audio Class 1.0 protocol constants for the known C-Media CM108 input
 * used by ChronoPulse (VID 0x0D8C / PID 0x013C).
 *
 * Keep this header pure C++: the macOS IOUSBHost transport lives in
 * AppleCm108UsbControl.mm, while these deterministic request/encoding helpers
 * are exercised by a platform-independent CTest.
 */
namespace AppleCm108Uac1Protocol
{

constexpr std::uint16_t VendorId = 0x0d8c;
constexpr std::uint16_t ProductId = 0x013c;

// Exact AudioControl descriptor for 0D8C:013C:
//   Interface 0: AudioControl
//   Feature Unit 10: master Mute + Volume + Automatic Gain Control
constexpr std::uint8_t AudioControlInterface = 0;
constexpr std::uint8_t InputFeatureUnit = 10;
constexpr std::uint8_t MasterChannel = 0;
constexpr std::uint8_t VolumeControlSelector = 0x02;
constexpr std::uint8_t AutomaticGainControlSelector = 0x07;

// USB Audio Class 1.0 class-specific request codes.
constexpr std::uint8_t SetCur = 0x01;
constexpr std::uint8_t GetCur = 0x81;
constexpr std::uint8_t GetMin = 0x82;
constexpr std::uint8_t GetMax = 0x83;
constexpr std::uint8_t GetRes = 0x84;

// Class-specific Interface request types: Host->Device and Device->Host.
constexpr std::uint8_t ClassInterfaceOut = 0x21;
constexpr std::uint8_t ClassInterfaceIn = 0xA1;

constexpr std::uint16_t controlValue(std::uint8_t selector) noexcept
{
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(selector) << 8) | MasterChannel);
}

constexpr std::uint16_t controlIndex() noexcept
{
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(InputFeatureUnit) << 8)
        | AudioControlInterface);
}

// UAC1 Volume transfers are little-endian signed 8.8 dB values.
constexpr std::int16_t decodeSignedDb(
    const std::array<std::uint8_t, 2>& bytes) noexcept
{
    const std::uint16_t packed = static_cast<std::uint16_t>(bytes[0])
        | (static_cast<std::uint16_t>(bytes[1]) << 8);
    return static_cast<std::int16_t>(packed);
}

constexpr std::array<std::uint8_t, 2> encodeSignedDb(
    std::int16_t rawValue) noexcept
{
    const std::uint16_t packed = static_cast<std::uint16_t>(rawValue);
    return {{
        static_cast<std::uint8_t>(packed & 0xffu),
        static_cast<std::uint8_t>((packed >> 8) & 0xffu)
    }};
}

constexpr double decibelsFromRaw(std::int16_t rawValue) noexcept
{
    return static_cast<double>(rawValue) / 256.0;
}

} // namespace AppleCm108Uac1Protocol

#endif // APPLECM108UAC1PROTOCOL_H
