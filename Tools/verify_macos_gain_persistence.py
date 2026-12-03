#!/usr/bin/env python3
"""Regression checks for simple macOS microphone-gain quantization handling."""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CPP = (ROOT / "MainWindow.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "MainWindow.h").read_text(encoding="utf-8")


def fail(message: str) -> None:
    raise AssertionError(message)


def extract_function(source: str, signature: str) -> str:
    start = source.find(signature)
    if start < 0:
        fail(f"Missing function: {signature}")
    brace = source.find("{", start)
    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    fail(f"Unterminated function: {signature}")


def main() -> int:
    # The quantization fix must remain stateless. A timer/generation state
    # machine is unnecessary for a small CoreAudio read-back difference.
    for token in (
        "mPendingMicrophoneGainTarget",
        "mMicrophoneGainApplyGeneration",
        "BeginMicrophoneGainApply",
        "MICROPHONE_GAIN_WRITE_SETTLE_MS",
    ):
        if token in HEADER or token in CPP:
            fail(f"Overengineered gain-write state returned: {token}")

    if "MICROPHONE_GAIN_READBACK_TOLERANCE" not in CPP:
        fail("Missing simple microphone read-back tolerance")

    bind_controls = extract_function(
        CPP, "void MainWindow::BindSelectedMicrophoneControls(void)")
    if "if (!SetGain(requestedGain))" not in bind_controls:
        fail("Saved gain is not applied directly")
    if "Only fall back to the hardware value when the requested write" not in bind_controls:
        fail("Successful writes may still replace the requested UI value")

    callback = extract_function(CPP, "void MainWindow::on_MicrophoneGainChanged(float gain)")
    for token in (
        "displayedGain",
        "std::fabs(actualGain - displayedGain)",
        "MICROPHONE_GAIN_READBACK_TOLERANCE",
        "return;",
    ):
        if token not in callback:
            fail(f"Quantized read-back tolerance is missing: {token}")

    slider = extract_function(
        CPP, "void MainWindow::on_MicrophoneGainHorizontalSlider_valueChanged(int position)")
    if "SetGain(gain)" not in slider:
        fail("Microphone slider no longer applies hardware gain")

    version = (ROOT / "ChronoPulseVersion").read_text(encoding="utf-8").strip()
    if tuple(map(int, version.split("."))) < (10, 9):
        fail(f"Simplified macOS gain persistence fix requires 10.9+, found {version}")

    print("Simple macOS microphone-gain persistence: PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
