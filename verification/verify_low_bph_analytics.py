#!/usr/bin/env python3
"""Compile and run the low-BPH simulator-to-analytics regression test."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CXX = shutil.which("g++") or shutil.which("clang++")
if not CXX:
    print("FAIL: no C++ compiler found for the low-BPH regression test")
    sys.exit(1)

sources = [
    ROOT / "verification" / "low_bph_analytics_regression.cpp",
    ROOT / "TgwSynth.cpp",
    ROOT / "ChronoAnalytics.cpp",
    ROOT / "TimeGrapher" / "Timegrapher.cpp",
    ROOT / "TimeGrapher" / "Detector.cpp",
    ROOT / "TimeGrapher" / "Bph.cpp",
    ROOT / "TimeGrapher" / "Dsp.cpp",
]

with tempfile.TemporaryDirectory(prefix="chronopulse-low-bph-") as temp_dir:
    executable = Path(temp_dir) / "low_bph_analytics_regression"
    compile_command = [
        CXX,
        "-std=c++17",
        "-O2",
        "-Wall",
        "-Wextra",
        "-pedantic",
        f"-I{ROOT}",
        *(str(source) for source in sources),
        "-lm",
        "-o",
        str(executable),
    ]
    subprocess.run(compile_command, check=True)
    subprocess.run([str(executable)], check=True)

print("Low-BPH analytics regression passed.")
