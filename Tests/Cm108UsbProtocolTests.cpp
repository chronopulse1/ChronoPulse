#include "AppleCm108Uac1Protocol.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace Protocol = AppleCm108Uac1Protocol;

namespace
{

bool expect(bool condition, const char *message)
{
    if (condition)
        return true;
    std::cerr << "FAIL: " << message << '\n';
    return false;
}

bool nearlyEqual(double lhs, double rhs, double tolerance = 1.0e-12)
{
    return std::fabs(lhs - rhs) <= tolerance;
}

} // namespace

int main()
{
    bool ok = true;

    ok &= expect(Protocol::VendorId == 0x0d8c, "CM108 vendor ID changed");
    ok &= expect(Protocol::ProductId == 0x013c, "CM108 product ID changed");
    ok &= expect(Protocol::AudioControlInterface == 0,
                 "CM108 AudioControl interface changed");
    ok &= expect(Protocol::InputFeatureUnit == 10,
                 "CM108 input Feature Unit changed");
    ok &= expect(Protocol::VolumeControlSelector == 0x02,
                 "UAC1 Volume selector must be 0x02");
    ok &= expect(Protocol::AutomaticGainControlSelector == 0x07,
                 "UAC1 AGC selector must be 0x07");

    ok &= expect(Protocol::controlValue(Protocol::VolumeControlSelector) == 0x0200,
                 "Volume wValue encoding is incorrect");
    ok &= expect(Protocol::controlValue(Protocol::AutomaticGainControlSelector) == 0x0700,
                 "AGC wValue encoding is incorrect");
    ok &= expect(Protocol::controlIndex() == 0x0a00,
                 "Feature Unit/interface wIndex encoding is incorrect");

    const std::array<std::uint8_t, 2> plus23_8125 {{0xd0, 0x17}};
    const std::int16_t positiveRaw = Protocol::decodeSignedDb(plus23_8125);
    ok &= expect(positiveRaw == 6096, "positive signed-8.8 decode is incorrect");
    ok &= expect(nearlyEqual(Protocol::decibelsFromRaw(positiveRaw), 23.8125),
                 "positive signed-8.8 dB conversion is incorrect");
    ok &= expect(Protocol::encodeSignedDb(positiveRaw) == plus23_8125,
                 "positive signed-8.8 encode round-trip failed");

    const std::array<std::uint8_t, 2> minus6 {{0x00, 0xfa}};
    const std::int16_t negativeRaw = Protocol::decodeSignedDb(minus6);
    ok &= expect(negativeRaw == -1536, "negative signed-8.8 decode is incorrect");
    ok &= expect(nearlyEqual(Protocol::decibelsFromRaw(negativeRaw), -6.0),
                 "negative signed-8.8 dB conversion is incorrect");
    ok &= expect(Protocol::encodeSignedDb(negativeRaw) == minus6,
                 "negative signed-8.8 encode round-trip failed");

    ok &= expect(Protocol::SetCur == 0x01 && Protocol::GetCur == 0x81,
                 "UAC1 current-value request codes changed");
    ok &= expect(Protocol::GetMin == 0x82 && Protocol::GetMax == 0x83
                 && Protocol::GetRes == 0x84,
                 "UAC1 range request codes changed");
    ok &= expect(Protocol::ClassInterfaceOut == 0x21
                 && Protocol::ClassInterfaceIn == 0xa1,
                 "UAC1 request direction/type constants changed");

    if (!ok)
        return 1;

    std::cout << "CM108 UAC1 protocol contract tests passed.\n";
    return 0;
}
