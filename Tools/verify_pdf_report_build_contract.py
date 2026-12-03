#!/usr/bin/env python3
"""Verify the standalone PDF report model target's shared-header contract."""

from __future__ import annotations

from pathlib import Path
import re


ROOT = Path(__file__).resolve().parents[1]


def read(relative_path: str) -> str:
    return (ROOT / relative_path).read_text(encoding="utf-8")


cmake = read("CMakeLists.txt")
position_calculator = read(
    "WatchAnalysis/PositionCharacteristicCalculator.h")
report_model = read("WatchRecords/WatchRecordsPdfReportModel.h")
windows_builder = read("Packaging/Windows/build_windows_ifw_installer.ps1")

source_match = re.search(
    r"add_executable\(ChronoPulsePdfReportModelTests(?P<body>.*?)\n\s*\)",
    cmake,
    re.DOTALL,
)
assert source_match, "Missing ChronoPulsePdfReportModelTests executable"
source_body = source_match.group("body")
for required_source in (
    "Tests/PdfReportModelTests.cpp",
    "WatchRecords/WatchRecordsPdfReportModel.cpp",
    "WatchAnalysis/PositionCharacteristicCalculator.cpp",
):
    assert required_source in source_body, f"Missing test source: {required_source}"

include_match = re.search(
    r"target_include_directories\(ChronoPulsePdfReportModelTests\s+PRIVATE"
    r"(?P<body>.*?)\)",
    cmake,
    re.DOTALL,
)
assert include_match, "Missing PDF report model test include directories"
include_body = include_match.group("body")
for required_include in (
    '"${CMAKE_CURRENT_SOURCE_DIR}"',
    '"${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"',
    '"${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis"',
):
    assert required_include in include_body, (
        f"PDF report model test is missing include root: {required_include}")

# These assertions document why both the repository and module include roots
# are part of the target contract. A future include-style refactor may update
# the headers and this verifier together, but it must not silently break the
# standalone test target again.
assert '#include "WatchDatabase.h"' in position_calculator
assert '#include "WatchAnalysis/PositionCharacteristicCalculator.h"' in report_model
assert '"-DBUILD_TESTING=ON"' in windows_builder
assert "add_test(NAME PdfReportModelTests" in cmake

print("PDF report model build-contract verification passed.")
