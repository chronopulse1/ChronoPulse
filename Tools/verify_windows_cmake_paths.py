#!/usr/bin/env python3
"""Reproduce the Windows SDK path escape error with CMake's own RC template.

Runs on any host with CMake; no Windows SDK, compiler or Qt is required. This
checks serialization/parsing, not a native Windows compile or PowerShell call.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


PROJECT = r'''cmake_minimum_required(VERSION 3.16)
project(ChronoPulseWindowsPathCheck LANGUAGES NONE)
set(expected_compiler "${CMAKE_RC_COMPILER}")
configure_file("${CMAKE_ROOT}/Modules/CMakeRCCompiler.cmake.in"
               "${CMAKE_CURRENT_BINARY_DIR}/CMakeRCCompiler.cmake" @ONLY)
include("${CMAKE_CURRENT_BINARY_DIR}/CMakeRCCompiler.cmake")
if(NOT CMAKE_RC_COMPILER STREQUAL expected_compiler)
    message(FATAL_ERROR "Compiler path changed while reading the generated file")
endif()
'''


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", default=shutil.which("cmake"))
    args = parser.parse_args()
    if not args.cmake:
        parser.error("CMake is required; pass --cmake /path/to/cmake")

    native_path = r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\\arm64\rc.exe"
    portable_path = "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/arm64/rc.exe"
    with tempfile.TemporaryDirectory(prefix="chronopulse-cmake-paths-") as temporary:
        root = Path(temporary)
        source = root / "source"
        source.mkdir()
        (source / "CMakeLists.txt").write_text(PROJECT, encoding="utf-8")
        for label, argument, expect_success in (
            ("legacy", f"-DCMAKE_RC_COMPILER={native_path}", False),
            ("corrected", f"-DCMAKE_RC_COMPILER:FILEPATH={portable_path}", True),
        ):
            result = subprocess.run(
                [args.cmake, "-S", str(source), "-B", str(root / label), argument],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                check=False,
            )
            if expect_success:
                if result.returncode != 0:
                    raise AssertionError(f"Corrected path failed:\n{result.stdout}")
            elif result.returncode == 0 or "Invalid character escape" not in result.stdout:
                raise AssertionError(f"Did not reproduce the reported path escape error:\n{result.stdout}")
    print("Reproduced the legacy RC path escape error; forward-slash FILEPATH round-trip passed.")


if __name__ == "__main__":
    main()
