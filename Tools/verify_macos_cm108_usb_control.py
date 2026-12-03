#!/usr/bin/env python3
"""Source-level contract checks for the macOS CM108 direct USB control path."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    protocol = (ROOT / "AppleCm108Uac1Protocol.h").read_text()
    usb = (ROOT / "AppleCm108UsbControl.mm").read_text()
    header = (ROOT / "AppleCm108UsbControl.h").read_text()
    apple = (ROOT / "AppleAudio.cpp").read_text()
    mainwindow = (ROOT / "MainWindow.cpp").read_text()
    cmake = (ROOT / "CMakeLists.txt").read_text()

    for literal in ("0x0d8c", "0x013c", "InputFeatureUnit = 10",
                    "VolumeControlSelector = 0x02",
                    "AutomaticGainControlSelector = 0x07"):
        require(literal in protocol, f"missing CM108 protocol contract: {literal}")

    require("enum class DeviceStatus" in header,
            "device discovery must expose structured status")
    require("startsWith(" not in usb and "devices with VID" not in usb.split("ProbeResult Probe()", 1)[1],
            "Probe must not infer device state by parsing diagnostic strings")

    require("MACH_PORT_NULL" in usb, "IOKit enumeration should use MACH_PORT_NULL")
    require("DeviceCapture" in usb and "DeviceSeize" in usb,
            "non-seizing safety comment must remain explicit")
    require("initWithIOService:selected" in usb,
            "CM108 transport must use ordinary IOUSBHostDevice access")

    require("SetAutomaticGainControl(\n                    false" in apple,
            "endpoint binding must immediately request CM108 AGC Off")
    require("CM108 hardware AGC set to %1 and verified" in usb,
            "AGC writes must be verified by readback")
    require("SetInputVolumeToMinimum" in apple
            and "scalar <= kGainChangeEpsilon" in apple,
            "0% microphone gain must request the CM108's exact GET_MIN value")
    require("getSignedDbControl(host.device(), Protocol::GetMin" in usb,
            "minimum gain must come from UAC1 GET_MIN")

    require("AppleCm108Uac1Protocol.h" in cmake,
            "protocol header missing from application sources")
    require("Cm108UsbProtocolTests" in cmake,
            "CM108 protocol CTest is not registered")

    stale = (
        "Binding is read-only for AGC/effects",
        "It must not alter AGC or enhancements",
        "selecting inputs is read-only",
    )
    for text in stale:
        require(text not in mainwindow, f"stale CM108 policy comment remains: {text}")

    print("macOS CM108 USB control integration verification passed.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
