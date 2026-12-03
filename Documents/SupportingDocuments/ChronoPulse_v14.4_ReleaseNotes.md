# ChronoPulse v14.4 — Run system-sleep protection

## Behavior

Every accepted Live, Playback or Simulation measurement run acquires a native
system-sleep inhibitor. This includes Normal, ISO and Tourbillon Polar runs.
Acquisition occurs in `PrepareMeasurementRun`, after validation/preparation
succeeds and before a worker or settling timer starts. The same assertion stays
active across Live settling and acquisition, and across ordinary measurement
resets. Merely viewing a tab or opening a file-selection dialog does not acquire
an assertion. The separate audio-clock calibration workflow is outside this
measurement-run change.

`StopMeasurementSequence` releases protection for manual stop, settling cancel,
automatic completion, playback EOF, worker failure and ISO/Polar interruption
stops. Duplicate cleanup is harmless. `aboutToQuit`, explicit MainWindow shutdown
and the guard's destructor provide exit cleanup, including exit during settling
when no worker exists. The operating system also reclaims the native resource
when the process terminates.

While a request is held, the status bar says **Sleep protection active**. If the
request fails, measurement remains available and the status bar persistently
says **Warning: system sleep NOT prevented**. Its tooltip and the application
log give the native error. Ordinary temporary status messages cannot overwrite
this indicator. A later run retries acquisition. Success denotes an accepted
inhibition request, not a guarantee against every form of forced sleep.

## Platform implementation

| Platform | Resource | Release |
| --- | --- | --- |
| macOS | IOKit `IOPMAssertionCreateWithName`, `kIOPMAssertionTypePreventUserIdleSystemSleep` | `IOPMAssertionRelease` |
| Windows | Private `PowerCreateRequest` handle, `PowerRequestSystemRequired` | `PowerClearRequest` and `CloseHandle` |
| Linux, including Raspberry Pi | System D-Bus `org.freedesktop.login1.Manager.Inhibit("sleep", "ChronoPulse", reason, "block")` | Close the retained `QDBusUnixFileDescriptor` |

These requests do not disable screen locking or ask to keep the display awake.
No global power settings, input simulation, external helper processes or
periodic keep-awake timers are used. Windows uses a private request object to
avoid overwriting another component's thread execution state. Linux's D-Bus
request has a two-second timeout and does not reenter the GUI event loop.

Linux needs a running logind/elogind-compatible login1 service and permission
to inhibit sleep. Service absence or refusal produces the warning described
above. CMake now requires Qt DBus on Linux; select it in the Qt installation
used to build the application. The existing Qt deployment process discovers
the linked DBus runtime. macOS explicitly links CoreFoundation in addition to
the existing IOKit framework. Windows uses Kernel32 APIs.

Forced sleep, lid-close policy, shutdown, critical battery/thermal conditions
and administrative overrides may still interrupt a run. On Windows Modern
Standby systems running on battery, Windows limits the lifetime of system and
execution power requests after the sleep timeout. For overnight measurements,
use external power and verify the machine's policy. Linux desktop policy may
allow an explicit sleep request to override an inhibitor. Screen lock itself
is permitted; this change does not diagnose the cause of any earlier pause.

The ISO epoch/invalidation safeguards from v14.3 remain in place. Sleep
prevention does not make it safe to continue an ISO run after an actual loss
of its fully-wound 0h reference. Database schema, stored measurements, signal
processing, decimation and histogram calculations are unchanged.

## Design and automated verification

`SystemSleepInhibitor.h` contains the noncopyable RAII owner and a small backend
interface. `SystemSleepInhibitor.cpp` contains all platform APIs and resource
ownership. MainWindow integrates the guard at the shared run boundary; no
sleep logic is placed in ISO, graphs or audio worker loops.

`Tests/SystemSleepInhibitorTests.cpp` exercises idle lifetime, one acquisition
across repeated starts, idempotent stop, acquisition failure, retry/error
clearing, destruction during an active run, and explicit exit cleanup followed
by destruction. The fake backend intentionally does not change host power
policy. The CTest target is `ChronoPulseSystemSleepInhibitorTests`.

Verification performed for this package:

- Standalone C++17 lifecycle tests compiled with `-Wall -Wextra -Wpedantic
  -Werror` and passed.
- Sleep integration source checks passed.
- Existing measurement timer, running reset and ISO source checks passed.
- Archive integrity and preservation of every v14.3 package file were checked.

Full Qt application builds and native power-policy tests were **not** performed
in the preparation environment: Qt, CMake and native Windows/macOS SDKs are
unavailable. The lifecycle tests do not validate native SDK compilation or
actual sleep behavior. Run the platform build and all CTest targets before
deployment. Included older Word/PDF manuals remain historical documents; this
release note documents the v14.4 addition.

## Native acceptance checks

1. Build the complete application and run CTest on each supported platform.
2. Start Live with nonzero settling. During settling, verify the ChronoPulse
   assertion with `pmset -g assertions` on macOS, `powercfg /requests` from an
   elevated Windows terminal, or `systemd-inhibit --list` on Linux. Repeat once
   acquisition starts; there should be one ChronoPulse sleep request.
3. Allow display sleep and lock the screen beyond the configured idle system
   sleep timeout. Verify acquisition remains continuous on unlock. Test an ISO
   run in Simulation as well as Live, and test Playback to EOF.
4. Check that cancellation during settling, manual stop, timed completion and
   application exit remove the ChronoPulse request. Repeat start/stop several
   times and ensure no request accumulates. Other applications may legitimately
   retain their own requests.
5. Verify startup/device failure and ISO interruption cleanup. On a Linux test
   environment with no accessible login1 service, verify the persistent warning,
   continued ability to measure, and successful retry after service availability
   is restored. Do not stop the login manager on a production desktop to test.
6. Test explicit sleep separately: if the OS permits it, existing ISO safeguards
   must still reject an invalid reference on resume.

## API references

- Apple: https://developer.apple.com/library/archive/qa/qa1340/_index.html
- Microsoft: https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-powercreaterequest
- Microsoft request semantics and Modern Standby limits: https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-powersetrequest
- logind inhibitor ownership: https://www.freedesktop.org/wiki/Software/systemd/inhibit/
