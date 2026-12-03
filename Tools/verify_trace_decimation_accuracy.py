#!/usr/bin/env python3
"""Static contract checks for Dial Trace and Total Trace reduction."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def source(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    cmake = source("CMakeLists.txt")
    database_h = source("WatchRecords/WatchDatabase.h")
    database_cpp = source("WatchRecords/WatchDatabase.cpp")
    dial_cpp = source("WatchAnalysis/DialPositionTraceWidget.cpp")
    total_cpp = source("WatchAnalysis/TotalTraceWidget.cpp")
    decimator = source("WatchAnalysis/TraceDecimator.h")
    smoother = source("WatchAnalysis/TraceSmoother.h")
    tests = source("Tests/TraceDecimatorTests.cpp")
    loader = source("WatchAnalysis/TraceLoader.cpp")
    pyramid = source("WatchAnalysis/TracePyramid.h")

    for path in (
        "WatchAnalysis/TraceDecimator.h",
        "WatchAnalysis/TraceSmoother.h",
        "WatchAnalysis/WatchTraceReduction.h",
        "Tests/TraceDecimatorTests.cpp",
    ):
        require(path in cmake, f"CMake does not include {path}")

    require("TraceEnvelope" in database_h,
            "database API has no explicit trace-envelope strategy")
    require("setForwardOnly(true)" in database_cpp,
            "large stored traces are not read through forward-only cursors")
    require("collectExtremaPreservingSamples" in database_cpp,
            "stored traces do not use streaming extrema preservation")
    require("smoothingWindowMilliseconds" in database_cpp,
            "database smoothing is not applied before reduction")

    for widget, name in ((dial_cpp, "Dial Trace"), (total_cpp, "Total Trace")):
        require("kLivePlotRefreshMilliseconds = 1000" in widget,
                f"{name} does not bound live refresh requests")
        require("mLoader->request" in widget and "mLoader->cancel" in widget,
                f"{name} does not use cancellable background preparation")
        require("mLiveSamples" not in widget and "compactMeasurementSamples" not in widget,
                f"{name} still processes full live history on the GUI thread")
        require("mDatabase->traceSources" not in widget and "mDatabase->positionSummaries" not in widget,
                f"{name} still reads history synchronously")
    require("QSQLITE_OPEN_READONLY" in loader and "LIMIT 2048" in loader,
            "trace worker needs an independent read-only, paged SQL connection")
    require("generation.load() != generation" in loader and "Qt::QueuedConnection" in loader,
            "obsolete worker results can reach the GUI")
    require("request.pixelWidth * 4" in loader and "Pyramid raw, smooth" in loader,
            "worker is missing screen-sized budgets or independent summary levels")
    require("mSmoother{2000}" in pyramid and "void coarsen()" in pyramid,
            "raw-first physical-time smoothing or bounded cache growth is missing")
    for path in ("WatchAnalysis/TraceLoader.cpp", "WatchAnalysis/TracePyramid.h",
                 "Tests/TraceLoaderTests.cpp"):
        require(path in cmake, f"CMake does not include {path}")

    require("Equal-duration buckets" in decimator
            and "minimumIndex" in decimator
            and "maximumIndex" in decimator,
            "decimator does not retain real local extrema by time bucket")
    require("mPendingCenters" in smoother
            and "mRadiusMilliseconds" in smoother,
            "smoother is not a centered physical-time window")
    require("verifyRepeatedCompactionRetainsReality" in tests
            and "verifyAlignedVectorsUseOneIndexSet" in tests
            and "verifyCenteredPhysicalTimeSmoothing" in tests,
            "trace regression coverage is incomplete")

    require((ROOT / "Documents/SupportingDocuments/TraceDecimationDesignAndBehavior.md").is_file(),
            "trace reduction design document is missing")
    require((ROOT / "Documents/SupportingDocuments/ChronoPulse_v14.1_Trace_Decimation_Accuracy_ReleaseNotes.md").is_file(),
            "v14.1 trace release notes are missing")

    print("Trace decimation accuracy contract: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
