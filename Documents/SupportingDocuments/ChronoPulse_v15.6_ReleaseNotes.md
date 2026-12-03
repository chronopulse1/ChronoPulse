# ChronoPulse 15.6 — Power Reserve continues through BPH changes

**Revised implementation:** rebuilt from the supplied `ChronoPulse_v15.5_prelim.zip`.
This package supersedes the earlier v15.6 implementation that held nominal BPH.
There is no BPH lock. `Timegrapher.cpp`, its header, and the entire `TimeGrapher/`
directory are unchanged from the attachment.

## Windows ARM64 build correction (September 21, 2026)

**x64 Qt discovery follow-up:** failure messages now show examples matching the
host architecture and report searched locations and individual kit rejections.
Discovery accepts Qt locations supplied by `QTDIR` or `windeployqt.exe` on `PATH`,
along with the existing default roots. The bounded search accepts kit, bin,
version and installation directories. Explicit `-QtRoot`/`QT_ROOT` remains
authoritative. MinGW import-library recognition accepts both `.a` and `.dll.a`;
qconfig parsing accepts leading whitespace and trailing comments.

The Qt 6.11 minimum is retained because the application uses callback-based
audio capture. The reported generic error does not reveal whether the user's
kit is missing, older, incomplete, of another architecture or outside the
searched locations; the new diagnostics distinguish these cases. No application
or detector source changed. PowerShell grammar and both Windows packaging
source checks passed. The discovery, import-library, diagnostic and PE fixtures
also passed under PowerShell 7.4.6 on Linux using synthetic ARM64, MSVC x64 and
MinGW x64 kits. The Windows path/cache and cmd.exe setup portions of the full
fixture suite were not run. Native Windows PowerShell 5.1, compiler, deployment
and installer acceptance remain unverified for this follow-up.

**Qt deployment follow-up:** the installer previously relied on automatic
`windeployqt` scanning but required a fixed list of DLLs afterward. The reported
build reached that check with `Qt6PrintSupport.dll` missing. One shared module
list now drives both explicit deployment options (including `--printsupport`)
and the required-DLL checks. Each source DLL is checked for existence and target
architecture, and `--qtpaths` selects the same Qt kit as the build. Qt remains
responsible for deploying module dependencies and plugins; the script retains
its staged-file, multimedia-backend and architecture checks.

The updated deployment source contract rejects the previous implicit-only
script and accepts the corrected request. Both Windows packaging source checks
and the installer PowerShell grammar check passed. Real `windeployqt` execution
and installer acceptance remain to be verified on Windows. Rerun the installer
script after replacing it; this packaging correction does not require `-Clean`.

**Trace-decimator lambda follow-up:** both the streaming reducer's
`maximumCandidatesPerBucket` and the aligned reducer's `metricCount` are now
`static constexpr`. Their lambdas can read these immutable bounds without
capturing automatic local variables, addressing both reported MSVC C3493 sites
in `TraceDecimator.h`. The first patch covered only the streaming reducer;
this update also covers the aligned-vector lambda. The remaining local constant
in the header is not referenced by a lambda.

The streaming test explicitly converts its integer timestamps to the reducer's
`long double` parameters, addressing the reported C4244 warnings. These small
fixture timestamps are exactly representable even with 64-bit floating point.
The bounds, sample selection and ordering are unchanged; no detector files or
Power Reserve policies were modified. Replace the updated header and test, then
rerun the installer script; this source change does not require `-Clean`.

The existing `TraceDecimatorTests` and `PowerReserveReportPolicyTests` compiled
and passed with GCC 13.3, C++17 and `-O2 -Wall -Wextra -Wpedantic -Werror`.
These cover streaming and aligned-vector reduction, endpoints, extrema and
long report histories.
MSVC/ARM64 compilation remains to be verified on Windows.

**CMake SDK path follow-up:** all five path cache arguments now use forward
slashes and explicit `FILEPATH`/`PATH` types. This fixes `Invalid character
escape '\P'` when CMake reloads the generated `CMakeRCCompiler.cmake` containing
the Windows SDK resource-compiler path. Source/build directory arguments use
the same path conversion. Old caches with backslashes in these entries trigger
the existing clean-build procedure automatically. A portable test exercises
CMake's real RC compiler template to reproduce the old error and validate the
corrected representation; Windows fixtures cover conversion/cache migration.
The reproduction and corrected-path round trip passed with CMake 3.30.9 on
Linux. PowerShell grammar and both Windows packaging source checks also passed;
native Windows fixture execution and the complete ARM64 build remain unverified.

**Cache-key follow-up:** the first ARM64 script sent a composite
`Qt path|compiler path|architecture` cache key to `GetFullPath`, which rejects
the pipe characters on Windows. The script now normalizes the two paths
separately and hashes the composite as opaque text. Windows regression fixtures
cover the reported paths, normalization and isolation between toolchains. The
source contract prevents routing a composed key through path normalization.
This follow-up changes packaging helpers, tests and documentation only; C++
sources, including the entire TimeGrapher directory, are unchanged.

**Setup quoting follow-up:** the first ARM64 package used PowerShell's native
argument binding for a nested `cmd /c` string, which failed at `C:\Program Files`.
Visual Studio setup now uses `ProcessStartInfo` with an explicit command line,
a child-only variable for the script path, and Unicode environment capture.
The helper checks setup success and target architecture before importing the
environment. Windows fixtures now exercise the actual `cmd.exe` boundary with
fake setup scripts; they are supplied for native execution and were not run
in the Linux environment. PowerShell grammar and source-contract checks passed.

The Windows installer script now selects Qt 6.11+ MSVC ARM64 kits on Snapdragon,
initializes Visual Studio's compiler/SDK environment, and uses Ninja explicitly.
The existing MinGW x64 path remains available, with MSVC x64 supported as well.
Qt kit/compiler/architecture have separate local build caches. The application,
deployed DLLs/plugins and setup bootstrap are checked for the selected PE
architecture. MSVC packages include and execute the official architecture-matched
Visual C++ Redistributable; the outer setup bootstrap uses the static CRT.

`ChronoAnalytics.cpp` now uses a C++17 `constexpr` pi value instead of relying
on `M_PI` being defined by the compiler. MSVC builds explicitly use UTF-8 and
large object sections and disable Windows min/max macros. These are build
portability changes; detector files, watch calculations, Power Reserve policy
and database schema are unchanged. The source version remains 15.6.

`WindowsBuildTools.ps1` separates kit/toolchain discovery from packaging, and
fixture tests document the architecture/version/error cases. See the Windows
packaging README for Snapdragon commands. This correction still requires native
Windows ARM64 compilation, CTest and install/upgrade acceptance; Linux source
and numerical checks cannot establish those results.

Checks executed for this build correction: Power Reserve BPH-change and
Deviation numerical suites (GCC C++17 with warnings as errors); six source
contracts (Windows IFW, Windows CMake workspace, Power Reserve, Deviation, PDF
build wiring and report layout); PowerShell grammar parsing for all three
scripts; and simulated IFW component-operation checks for MinGW, MSVC ARM64
and MSVC x64. All eight detector files were compared byte for byte with the
previous revised v15.6 package. PowerShell fixture execution itself, Visual
Studio compilation and actual IFW installation were not available here.

## Behavior

During Power Reserve, a new Auto BPH estimate no longer requests a fresh
measurement epoch or interrupts the observation. A small host helper adopts
the new nominal value, clears the affected calculation window and restarts
credible-beat qualification. Manual BPH behavior is unchanged.

The detector is not reset or recreated, pending audio is not discarded, and
the current detector result is processed normally. Run ID, start time, source
offset, elapsed observation, saved trends, coverage, accumulated gain/loss and
live cumulative Deviation statistics remain intact. A gap separates readings
across the changed calculation window, and new measurements must warm up.
Completed-beat deduplication resets so a reused fit-local index does not cause
the first new measurement to disappear.

The BPH change itself never renews the last credible beat or resets the stop
countdown. Four fresh accepted, synchronized beats are required after each
change. Repeated changes do not combine partial qualification sequences.
Confirmation remains **180 seconds of analyzed audio without credible beats**;
detected reserve ends at the last credible beat. No initial ticking cannot
certify exhaustion. Late returning events cannot erase a completed interval.

Normal, ISO and Tourbillon retain their existing BPH-change policy. The new
analytics API is opt-in and has one production caller, inside the Power
Reserve-only host helper. Existing `setBph` behavior is unchanged.

## Diagnostics and compatibility

Real audio failure remains an interruption. Saved reasons distinguish ring
overruns/dropped sample counts, backwards/reset sample counters, packet gaps,
stale packet delivery and startup with no audio. Existing detector-processing,
clock/suspend, storage, shutdown and user-stop safeguards remain.

Database schema is still 50. No database migration or report-field changes are
needed; existing observations are not modified or marked completed. The
attached baseline's PDF text-normalization fix, earlier report helpers and
record-access timing fix are retained. Application/build/installer versions
derive from `ChronoPulseVersion`, now **15.6**.

Supporting Markdown design and test documentation is updated. Bundled older
Word/PDF manuals are unchanged. See `PowerReserveDesignAndBehavior.md` for
policy details and `Tests/README.md` for reproducible commands and native
acceptance steps.

## Installation

Use the complete revised source package, or apply the small update to a
**fresh extraction of the attached v15.5 preliminary ZIP**. Do not overlay
the small update onto the earlier BPH-lock v15.6 source: that rejected version
modified detector files, which this patch deliberately does not replace.
Reconfigure and rebuild with Qt 6.11 or newer, then run CTest.

## Validation scope

Executed successfully for this revised release:

- Eight portable C++17 tests with GCC `-O2 -Wall -Wextra -Wpedantic -Werror`:
  PowerReserveBphChange, PowerReserveRecordAccess, PowerReserveReportPolicy,
  DeviationNumerical, IsochronismModel, IsochronismCurveAggregator,
  TourbillonPolarModel and TraceDecimator.
- The BPH-change suite also passed AddressSanitizer and UndefinedBehaviorSanitizer.
  Leak detection was disabled because this environment uses ptrace; leak
  checking is not claimed.
- Five source checks: Power Reserve BPH continuation, Deviation correctness,
  Isochronism, PDF report build wiring, and Watch Records PDF/action layout.
- All eight `TimeGrapher/` files compared byte for byte with the attached ZIP;
  none changed. The source comparison has no whitespace errors.

`PowerReserveBphChangeTests` covers actual synthetic PCM, analytics and the
reserve model. The Qt controller/persistence suite additionally checks
run/history preservation, gap storage and reused beat indices. Host source
checks verify the Power Reserve-only branch and unchanged detector files.

Native Qt compilation, controller/database/GUI/PDF tests and real hardware
rundown acceptance require the platform toolchains and are not claimed by
portable or source-level checks. The existing noise qualification limitations
remain documented; synthetic clicks do not establish immunity to every noise
source.
