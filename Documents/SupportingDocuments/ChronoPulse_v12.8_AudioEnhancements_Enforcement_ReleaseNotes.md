# ChronoPulse v12.8.3 — Audio Enhancements Enforcement

Base: v12.7. Combines the Phase 0 / 0.1 diagnostics with the Phase 1
enforcement correction.

## The defect

Live Start requested Audio enhancements Off only when a control had been
detected. Detection is a read, and on Windows the master property
`PKEY_AudioEndpoint_Disable_SysFx` is created when first written and deleted
whenever an effects mode is selected. An endpoint running Windows default or
named effects therefore held no value in either property store and reported no
control — so the write was skipped, silently, on precisely the endpoints that
needed it.

Because the skipped write was also the only thing that would have created the
property, the condition sustained itself. It resolved only when some other
writer materialized the value first, which is why it appeared intermittent.

Field evidence: a USB Audio Device running Voice Clarity reported
`live capability: no` with both stores empty and no APO registrations, while
the effect was demonstrably active.

## What changed

**Enforcement is unconditional.** `ForceMicrophoneEnhancementsOff()` issues the
write with no capability test and no current-state test, returning `Applied`,
`Failed`, or `NotApplicable`. Live Start uses it. `SetMicrophoneEnhancements()`
remains gated and continues to serve the user-facing selector.

**The result is read back.** A store can accept a value a driver does not
honor, so the run is attributed to an observed state, not an assumed one. A
read-back still reporting enabled is logged as a warning.

**Absent no longer means unsupported.** A successful Fx-store read returning no
value now reports enhancements as enabled, because that is what absence means.

**The endpoint store is no longer consulted for state.** Windows does not keep
it in step with the Fx store; an endpoint running Voice Clarity still held the
disabled value there, producing a confident and incorrect Off. It remains
acceptable as capability evidence.

**Detection self-heals.** A successful write materializes the property, so an
endpoint that previously showed no selector becomes detectable. Availability is
re-evaluated immediately after a successful write rather than waiting for a
rebind.

**Diagnostics retained from Phase 0 / 0.1.** Property-store state is logged at
endpoint bind, Live Start, post-stabilization rebind, and before and after the
Live policy, including a dump of all eight APO registration keys from both
stores.

## Behavior changes to be aware of

- ChronoPulse now writes to endpoints it previously left untouched. On an
  endpoint with no effects this creates a value nothing consumes.
- A user's Voice Clarity or Device Default Effects selection is turned off by a
  Live run and is **not** restored afterward. This matched v12.7 behavior for
  detected endpoints; it now applies to all of them. Restore-on-stop was
  considered and deliberately deferred.
- Endpoints that previously showed no selector may now show one reading "Use
  Windows device effects".
- AGC handling is unchanged.

**Effect-pack capability signal (v12.8.1).** A virgin endpoint - one Windows has
never had its enhancements setting written on - holds no master value and no
per-endpoint APO registration, yet Windows 11 runs Voice Clarity and Voice Focus
on it. Under v12.8 the selector stayed hidden until the first Live run
materialized the property.

`hasAudioEnhancements()` now also accepts an effect-pack binding, read as a
top-level Fx-store value. It is checked **after** every documented signal and is
used for capability only, never for state.

This key is undocumented, derived from eleven registry exports on one machine,
and is not state-dependable: the same endpoint in the same mode was observed
both with and without it. The narrower relationship the code relies on held
without exception - whenever the master value was absent, this value was present
(7 of 7 such cases), which is exactly the condition under which every other
signal fails. Should it change in a future Windows release, only the
pre-first-run visibility of the selector is affected; the Live-start write stays
unconditional, so enforcement does not depend on it.

**Named effects nest under the master switch (v12.8.3).** Documentation and the
selector tooltip previously stated that Voice Focus was a separate Windows
Studio Effect outside this property's control. Field testing disproved it: after
ChronoPulse wrote `Disable_SysFx = 1`, the Voice Focus row disappeared from
Windows 11 Settings.

Windows 11 presents Audio enhancements as a parent control with named effects as
child rows, and the master state applies to the whole chain it presents - not
only to the adapter's own INF-installed APOs, which is all the documented scope
describes. Disabling the master state is therefore sufficient for the named
effects, and the per-effect sub-settings in unreachable registry subkeys do not
need to be reached.

This rests on observed behavior beyond the documented contract and is not
guaranteed for every driver. The runtime test matrix now includes confirming
that named-effect rows disappear once the master state is Off; a row that
survives means that driver honors the property only for its own APOs.

## Not included

- Restore of the pre-run enhancements state when a run ends.
- Recording the processing state in the measurement database.
- WASAPI exclusive-mode capture. Property writes remain a request to Windows;
  exclusive mode is the only mechanism that bypasses the effects chain
  structurally, and it is a separate architectural decision.
- The Voice Clarity Automatic/On/Off sub-setting, which lives in a registry
  subkey rather than a value and is unreachable through `IPropertyStore`. It
  does not need to be reachable: removing the parent removes the child.

## Unrelated: Windows MAX_PATH configure guard (v12.8.2)

Independent of the audio work. Five test targets generate AUTOGEN moc object
paths that exceed the Windows 260-character limit when the project sits in a
deep directory. The resulting failure is misleading: the compiler parses the
source, then cannot create its dependency file, and reports "No such file or
directory" against an unrelated source line.

`CMakeLists.txt` now computes the worst-case generated path at configure time
and warns when it would overflow, naming the real cause and the remedy. The
AUTOGEN hash directory is generated by CMake and cannot be shortened, so the
only practical fix is a shorter source or build directory; the build directory
must be deleted after moving, because `CMakeCache.txt` stores absolute paths.

The guard was verified to warn on a deep directory and stay silent on a short
one, and its arithmetic matches the observed failure exactly.

## Verification performed

- Static verifier passes from a fresh extract. Its Live-policy assertions were
  deliberately rewritten: they previously pinned the gated design in place.
  New invariants assert the enforcement path contains no capability test, does
  not use the gated setter, and that the unconditional writer does not
  reintroduce a gate of its own.
- Syntax-checked on both a Linux target and a mingw-w64 Windows target, the
  latter confirmed to genuinely compile the `Q_OS_WIN` branches.
- Zero new compiler warnings: eight warnings in `MainWindow.cpp` before and
  after, identical set, all pre-existing.
- Tree diff against pristine v12.7 confirms the changed-file list below.

**Not performed: compilation and linking.** The Qt version available in the
preparation environment is older than the 6.11 ChronoPulse targets, so there is
no link step, no moc pass, and no runtime. Build before use.

## Runtime test matrix

Three endpoints × {Off, Device Default Effects, Voice Clarity}. For each: start
a Live run, confirm the write is issued, confirm read-back reports disabled,
confirm Windows 11 Settings and the legacy checkbox agree.

The decisive case is the USB Audio Device in Voice Clarity with no prior write:
the write must be issued despite `live capability: no`, and after a restart the
endpoint must report `live capability: yes`.

## Files changed from v12.7

`MicrophoneControl.h`, `WindowsAudioApi.cpp`, `WindowsAudioQtController.h/.cpp`,
`LinuxAudio.cpp`, `AppleAudio.cpp`, `MainWindow.h/.cpp`,
`CMakeLists.txt`, `verification/verify_windows_enhancements_control.py`,
`WindowsAudioEnhancementsDesignAndBehavior.md`, `ChronoPulseVersion`, and this
document.
