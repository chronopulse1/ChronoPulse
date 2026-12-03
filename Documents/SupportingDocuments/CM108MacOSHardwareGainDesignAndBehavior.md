# macOS CM108 Hardware AGC and Input-Gain Control

## Scope

ChronoPulse 12.9 contains a macOS-specific direct USB Audio Class 1.0 control
path for the known C-Media CM108 input identified by USB VID `0x0D8C` and PID
`0x013C` (normally reported as `USB PnP Sound Device`). No direct USB request is
issued for other devices.

## Why direct USB control is required

The exact CM108 descriptor exposes Automatic Gain Control and Volume on input
Feature Unit 10. CoreAudio does not expose the CM108 AGC selector used by this
device, so ChronoPulse uses IOUSBHost only for this exact VID/PID to prevent the
device-side AGC from increasing the signal before captured samples reach the
application.

The tested device reports a UAC1 input-volume range of 0.00 dB to +23.81 dB.
Therefore 0% Microphone Gain corresponds to the device's advertised 0.00 dB
minimum; the device exposes no negative hardware attenuation through this
Feature Unit. Software attenuation is not used as a substitute for preventing
pre-capture clipping.

## Binding and Live policy

When the selected CoreAudio endpoint looks like the known CM108, the USB helper
requires exactly one matching `0x0D8C:0x013C` device. It opens the USB service
without capture or seize options. If concurrent non-seizing access is denied,
ChronoPulse logs the failure and leaves the existing CoreAudio path intact.

For a reachable CM108, endpoint binding immediately reads Feature Unit 10 AGC.
If AGC is On, ChronoPulse writes Off and verifies the result by `GET_CUR`
readback. Live-start processing policy repeats the AGC-Off request as a second
safeguard. Other microphones retain the normal binding policy.

At 0% Microphone Gain, ChronoPulse queries Feature Unit 10 Volume with `GET_MIN`,
writes that exact signed 8.8-dB value with `SET_CUR`, and verifies it with
`GET_CUR`. Nonzero slider positions continue through the existing CoreAudio
gain path.

## Architecture

- `AppleCm108Uac1Protocol.h` contains pure C++ descriptor constants, USB request
  encoding, and signed 8.8-dB helpers.
- `AppleCm108UsbControl.mm` owns non-seizing IOUSBHost discovery and transfers.
- `AppleCm108UsbControl.h` exposes structured discovery status and the small AGC
  / minimum-volume API to the macOS microphone backend.
- `AppleAudio.cpp` gates the feature to the selected C-Media USB endpoint and
  exact USB VID/PID, disables CM108 AGC at binding, and invokes the exact minimum
  at 0% gain.

## Verification

`Cm108UsbProtocolTests` is a hardware-independent CTest covering the exact
VID/PID, interface/Feature Unit/selectors, request encoding, and signed 8.8-dB
round trips. `Tools/verify_macos_cm108_usb_control.py` checks source integration,
non-seizing safety, immediate bind-time AGC disable/readback, exact `GET_MIN`
behavior, and stale-policy comments. Native macOS hardware testing remains
required to verify IOUSBHost access and the CM108's runtime response.
