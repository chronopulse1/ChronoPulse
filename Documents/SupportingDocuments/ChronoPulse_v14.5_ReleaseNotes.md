# ChronoPulse v14.5 — Sleep protection cleanup and monitoring

This release builds on v14.4. Its before-settling acquisition boundary remains
unchanged for Live, Playback and Simulation measurements. It corrects the macOS
release weakness as well as Windows cleanup and Linux service-loss reporting.

## Ownership and cleanup

The portable `SystemSleepInhibitor` now distinguishes an active protection
request from a resource still owned for cleanup. Backend release returns a
success flag. A failed release retains ownership and stops reporting active
protection. Further cleanup calls, the next run start, and application shutdown
retry. A new acquisition cannot overwrite a resource whose cleanup still fails.
Acquisition failure also invokes cleanup: partially created resources receive
the same protection as fully active requests.

Retries are bounded to lifecycle calls, not a tight loop. The owner destructor
attempts cleanup and the native backend destructor makes a final attempt if a
resource remains. Persistent native failures are logged; the operating system
ultimately reclaims process-owned resources at process termination. ChronoPulse
does not claim an OS release succeeded when the native release failed.

### macOS

`IOPMAssertionRelease` failure retains the assertion ID and returns failure.
The ID is cleared only after success. This fixes v14.4's discarded ID and
misleading success log. Later cleanup and exit can retry the same assertion.

### Windows

Both the private request handle and whether its request count is still set are
tracked. Successful `PowerClearRequest` clears the count state immediately;
a later retry after a failed `CloseHandle` does not decrement it twice.
`CloseHandle` is checked. Failure retains the handle for retry. If clearing the
request fails but closing the handle succeeds, object destruction completes
cleanup; the clear failure remains in the log. Failed `PowerSetRequest` leaves
its newly created handle owned until rollback successfully closes it.

### Linux

A `QDBusServiceWatcher` watches login1 ownership from before the acquisition
request. Initial service activation is allowed. Losing or replacing an existing
owner marks protection unverified. The regular measurement timer checks that
flag, the retained descriptor's validity, and the bus connection's local
connection state during settling and measuring. Checks do not make synchronous
D-Bus method calls. Notifications and timer checks require the GUI event loop
to run; this is not a guarantee of instantaneous detection.

Loss is latched, the watcher and descriptor are released, and the status bar
shows **Warning: sleep protection lost**, with a detailed tooltip and log entry.
This conservatively treats an owner replacement as loss even if a service could
preserve inhibitors across restart. Protection is retried on the next run.
There is no blocking mid-run reacquisition, automatic measurement reset or
automatic interruption solely because the inhibitor service changes. The user
can stop and restart after restoring the service. Actual signal/epoch loss
continues to use the existing ISO safeguards.

Qt retains sole ownership of the shared Linux descriptor. ChronoPulse never
manually closes or retries closing its numeric FD, avoiding double-close and
descriptor reuse hazards. The watcher is destroyed before its callback state
is reset; queued callbacks cannot address a destroyed backend through it.

## UI and scope

A cleanup failure at stop shows **Warning: sleep cleanup pending** instead of
hiding the indicator. Successful later cleanup clears it. A new run that cannot
finish old cleanup reports unavailable protection and does not allocate another
native resource; measurement itself remains available under v14.4's warning
policy. Native failure details are in the application log.

Screen locking and display sleep remain available. Forced sleep, administrative
policy, critical battery/thermal events and Windows Modern Standby battery
limits can still override a request. See the v14.4 release notes for those
platform limits and native acceptance commands. No database schema, ISO
endpoint rule, audio calculation, histogram or trace-decimation change is made.
Existing Word/PDF manuals remain historical; this note describes v14.5.

## Verification

The portable fake-backend test now covers:

- successful/idempotent lifecycle and destruction;
- release failure with retained ownership, retry, and blocked resource overwrite;
- partial acquisition plus rollback failure and later recovery;
- health loss, one-time cleanup, no repeated automatic reacquisition, and next-run recovery;
- final destruction retry after a failed explicit stop.

The standalone test compiles with C++17, `-Wall -Wextra -Wpedantic -Werror`, and
passes. Sleep integration, measurement-timer, running-reset and ISO source
checks pass. The ZIP is checked for integrity and preservation of every v14.4
entry; unchanged files remain byte-identical.

Full native builds and OS power-policy testing were not performed in this
environment, which lacks Qt/CMake and Windows/macOS SDKs. Fake-backend tests
verify the ownership state machine, not actual IOKit/Win32 failure behavior or
D-Bus notification delivery. Before deployment, build each platform, run CTest,
and perform the v14.4 native acceptance steps. On an isolated Linux test machine,
also replace/restart the login1 service while settling and while measuring:
verify the warning, continued measurement, cleanup, and next-run recovery. Do
not restart the login manager on a production desktop just to test this.

References:

- Qt service watcher: https://doc.qt.io/qt-6/qdbusservicewatcher.html
- Windows handle cleanup: https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle
- Apple assertion API context: https://developer.apple.com/library/archive/qa/qa1340/_index.html
