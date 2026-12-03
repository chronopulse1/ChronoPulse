# Windows Audio Enhancements: Design and Behavior

## Purpose and scope

ChronoPulse needs an unprocessed microphone signal for watch measurements, but
Windows 11 presents device audio effects as a selector rather than as a simple
Boolean checkbox. Device-specific entries can include names such as **Voice
Clarity**, and different drivers can expose different choices.

ChronoPulse therefore provides a Windows-only master selector in Input Setup:

- **Off** disables the selected endpoint's master system-effects state.
- **Use Windows device effects** enables the master state and delegates the
  specific effect choice to Windows and the device driver.

ChronoPulse does not list or select the individual Windows effect names. The
documented `IAudioSystemEffectsPropertyStore` interface that exposes the full
Windows system-effects property model requires the restricted
`audioDeviceConfiguration` application capability. ChronoPulse is an ordinary
desktop application and does not claim that capability.

## Windows 11 and legacy control relationship

The selector reads and writes `PKEY_AudioEndpoint_Disable_SysFx` for the exact
Windows capture endpoint corresponding to the selected Qt input device.

| ChronoPulse selection | Master property | Windows 11 result | Legacy result |
| --- | --- | --- | --- |
| **Off** | `ENDPOINT_SYSFX_DISABLED` | Audio enhancements is Off | Enable audio enhancements is cleared |
| **Use Windows device effects** | `ENDPOINT_SYSFX_ENABLED` | Windows/device effects may run | Enable audio enhancements is selected |

The property is written to both the endpoint store and active effects store.
Drivers differ in which representation they honor, and either store may reject
a non-elevated write. The operation succeeds when at least one store accepts
and commits the value.

**Use Windows device effects** is intentionally not named **Voice Clarity** or
**On**. It restores the master permission for Windows effects; Windows retains
ownership of the particular supported effect and its presentation.

## Named effects are children of the master switch

Windows 11 presents Audio enhancements as a parent control, with the named
effects it offers - **Voice Clarity**, **Voice Focus** - shown as rows beneath
it, each with its own sub-setting. That nesting is not only presentational.
Setting the master to Off removes the child rows along with the effect chain.

This was verified on a capture endpoint where Voice Focus was active: after
ChronoPulse wrote `Disable_SysFx = 1`, the Voice Focus row was gone from
Windows 11 Settings.

The behavior is broader than the documented scope of the property, which
describes it as governing the local-effects and global-effects APOs installed
by the audio adapter's .inf file. Voice Focus is Microsoft-supplied and is
neither vendor- nor INF-installed on a class-compliant USB microphone, yet the
master switch takes it out. Windows 11 evidently applies the master state to
the whole effect chain it presents, not only to the adapter's own APOs.

Two consequences follow. Disabling the master state is sufficient for the named
effects, so ChronoPulse does not need to reach each one individually. And the
per-effect sub-settings that live in registry subkeys and cannot be enumerated
through `IPropertyStore` do not need to be reachable, because removing the
parent removes the child.

This rests on observed behavior beyond the documented contract, so it is not
guaranteed for every driver. A driver that honored the property only for its
own APOs would leave a Microsoft effect running. The read-back after the write
is what would surface that; the effect rows disappearing from Windows Settings
is the confirming observation.

## Visibility and endpoint identity

ChronoPulse maps `QAudioDevice::id()` to an exact Windows endpoint ID before it
uses a friendly-name fallback. This prevents duplicate device names from
selecting the wrong microphone.

The Windows selector is shown only when the selected endpoint exposes either:

- a recognized master effects state in the active effects store or endpoint
  store; or
- an active stream, mode, endpoint, or composite Audio Processing Object
  registration in the active effects store.

Windows can move the recognized master state between those stores when the
Windows 11 selector changes from **Off** to a named mode such as **Voice
Clarity**. Accepting both master-state locations prevents that mode change from
making the ChronoPulse selector disappear. Registrations found only in the
general endpoint store remain ignored because they can be stale or inactive.
Capability and current state remain separate: the selector stays visible when
its current state is Off or when a named Windows effect is active.

After capability has been positively identified, the controller retains that
fact across an automatic rebind of the same exact endpoint. This covers the
brief property-store transition Windows generates while changing effects
modes. The confirmation is discarded when a different endpoint is selected,
so it cannot leak from one microphone to another.

The Windows selector and label are compiled from the shared Qt UI but are
revealed only on Windows. Linux and Apple continue to use the pre-existing
checkbox and microphone-control implementations; their behavior is unchanged.

## Lifecycle and persistence

The Windows selector is deliberately not stored in the ChronoPulse database.

- Mapping the first endpoint reads and displays its existing Windows AGC and
  Audio enhancements states without modifying either property.
- Manually selecting a different input device is also read-only for AGC and
  Audio enhancements. Returning to a previously selected device therefore
  shows the state that device already has instead of a ChronoPulse-imposed
  default.
- An automatic idle refresh/rebind of the same physical endpoint reasserts only
  the enhancement selection that was visible immediately before the refresh.
  This narrow recovery path prevents a transient Windows property-store view
  from reversing a selection that Windows already accepted. It is never used
  for a manual selection or a genuinely different endpoint, and it does not
  write AGC.
- A genuine idle microphone addition or removal is different: ChronoPulse
  reruns `PreferredAudioDevices` and selects the highest-priority available
  input. That newly selected endpoint is observed without changing its AGC or
  Audio enhancements state. Logical device-set comparison distinguishes this
  from a Windows re-enumeration that changed only opaque endpoint IDs.
- During an active run, the capture endpoint remains locked even if the device
  list changes.
- Accepting Live Start immediately requests AGC Off and issues an
  **unconditional** Audio enhancements Off write. This is the only automatic
  processing-state policy used for a new measurement.
- The audio worker binds the locked endpoint again after stabilization and
  immediately reasserts both controls Off before capture begins.

The source reflects this separation directly:

- `BindSelectedMicrophoneControls()` maps the endpoint, discovers capabilities,
  applies the persistent microphone-gain preference, and mirrors AGC/effects
  state. It contains no AGC or effects write.
- `RestoreMicrophoneEnhancementsAfterAutomaticRebind()` owns the narrowly
  scoped same-device Windows recovery described above.
- `EnforceLiveMicrophoneProcessingPolicy()` owns the automatic AGC/effects Off
  writes used by Live measurement startup.

After a successful write, the requested state is authoritative for the current
endpoint binding. Windows can restart or re-enumerate an endpoint and deliver a
queued notification containing its old state; that stale notification must not
reverse a selection that Windows already accepted. Authority is cleared when a
different endpoint is selected or a new Live session begins.

## Diagnostics

Capability detection tracks the *active* effects-store view, which is also what
the Windows 11 Settings selector uses to decide whether to show its row. The
legacy **Enable audio enhancements** checkbox is instead tied to the driver's
static declaration of enhancement support, so it can remain visible after the
Windows 11 row and the ChronoPulse selector have both disappeared. The two
controls are therefore expected to diverge, and a missing ChronoPulse selector
is not on its own evidence of a detection fault.

Because `EnforceLiveMicrophoneProcessingPolicy()` issues no enhancements write
when capability is undetected, and none when the current state already reads
Off, a run can proceed with an unverified processing state. The application
records property-store evidence at each point where that state is observed or
changed:

- `MicrophoneEnhancementsDiagnostics()` is the cross-platform accessor.
- `WindowsAudioQtController::audioEnhancementsDiagnostics()` composes the raw
  values from both stores with the controller's cached flags. It queries
  `WindowsAudioApi::hasAudioEnhancements()` directly rather than the class
  method, so reading the diagnostic cannot latch
  `enhancementsCapabilityConfirmed` and mask the condition under study.
- `MainWindow::LogMicrophoneEnhancementsDiagnostics()` writes one log line per
  observation point: endpoint bind, Live Start accepted, post-stabilization
  rebind, and both before and after the Live policy on every exit path.

The two paths that issue no write are logged explicitly, so an absent write is
distinguishable in the log from a write that succeeded.

## Why the enhancements write is unconditional

Capability detection is a read. On Windows the master property is created when
it is first written and deleted whenever an effects mode is selected, so an
endpoint running Windows default or named effects holds no value in either
store and reports no detectable control.

Gating the write on that read produced a self-sustaining failure: the write
that would create the property was suppressed because the property did not
exist. It resolved only when some other writer - the legacy checkbox or the
Windows 11 selector - materialized the value first, which is why the behavior
appeared intermittent across endpoints and sessions.

`ForceMicrophoneEnhancementsOff()` therefore issues the write with no
capability test and no current-state test, and reports one of three outcomes:
the operating system accepted the write, rejected it, or exposes no such
control. Writing to an endpoint that genuinely has no effects is harmless: the
value is created and nothing consumes it. A successful write also makes the
endpoint detectable from that point on, so the selector appears on endpoints
that previously showed nothing.

The requested state is verified by reading it back. A property store can accept
a value that a driver does not honor, so a measurement is attributed to an
observed processing state rather than to an assumed one.

`SetMicrophoneEnhancements()` remains gated on capability and continues to
serve the user-facing selector. Only the Live capture path is unconditional.

One limit is unchanged by this: the write is a request to Windows, not a
structural guarantee. A stream opened with `AUDCLNT_STREAMOPTIONS_RAW`, or in
exclusive mode, would bypass the effects chain structurally rather than asking
Windows to disable it. Raw mode is the documented mechanism for this and
forbids time-varying processing such as noise suppression in capture streams,
but it depends on the driver declaring Raw mode support.

## Capability signals, in priority order

`hasAudioEnhancements()` accepts the first of these that is present:

1. A recognized master state in the Fx store.
2. A recognized master state in the endpoint store. Stale values are accepted
   here deliberately: a stale value still proves the endpoint once had a master
   control, even though it is unusable as *state*.
3. An APO registration (SFX/MFX/EFX) in the Fx store. Endpoint-store
   registrations are not scanned; they can be stale or inactive.
4. An effect-pack binding in the Fx store.

Signal 4 is undocumented and checked last, so anything Microsoft documents
decides the answer first. It exists because Windows 11 supplies effects such as
Voice Clarity without registering a per-endpoint APO: on a class-compliant
microphone whose enhancements setting has never been written, signals 1 to 3 are
all absent while effects are demonstrably running. Signal 4 is the only evidence
of capability reachable through `IPropertyStore` in that state, since the
per-effect descriptor subkeys cannot be enumerated as values at all.

It is capability evidence only, never state, and nothing depends on it: the
Live-start write is unconditional.

## What an absent master value means

An absent value means Windows effects are running, not that the endpoint has no
control. Windows writes the property only to record an Off selection.

The absence is genuinely ambiguous between "effects on by default" and
"endpoint has no effects at all", and no property reachable through the
interfaces available to ChronoPulse separates the two. Chronometric analysis
requires an unprocessed signal, so state reporting resolves the ambiguity
toward assuming processing is active. Callers gate that value on capability,
which keeps the assumption out of the user interface for endpoints where no
control was detected.

The endpoint-store copy of the master property is not used for state. Windows
does not keep it in step with the Fx store: an endpoint observed running Voice
Clarity still held the disabled value there, which would report a confident and
incorrect Off. It remains acceptable as capability evidence, where a stale value
still proves the endpoint once had a master control.

## Source ownership

- `MainWindow.ui`: Windows selector, labels, and the retained non-Windows
  checkbox.
- `MainWindow.cpp/.h`: platform-specific presentation, state synchronization,
  read-only device binding, same-device refresh recovery, and Live Start
  processing policy.
- `WindowsAudioApi.cpp/.h`: endpoint effects-store capability detection and
  master-property access.
- `WindowsAudioQtController.cpp/.h`: exact endpoint binding, callback routing,
  and successful-write authority.
- `MicrophoneControl.h`: shared master-state contract used below the
  platform-specific UI, plus the unconditional `ForceMicrophoneEnhancementsOff()`
  enforcement entry point and its `MicrophoneProcessingWrite` outcome.
- `verification/verify_windows_enhancements_control.py`: static integration
  and architecture invariants.

## Verification

The static verifier checks that:

- Windows uses the dropdown and non-Windows builds retain the checkbox;
- dropdown item data, rather than display text, drives the master state;
- exact endpoint IDs reach the Windows controller;
- only active effects-store registrations make the control visible;
- recognized endpoint master state keeps the control visible when Windows
  selects Voice Clarity and changes its active effects-store representation;
- confirmed capability survives only same-endpoint Windows refreshes and is
  reset for a different microphone;
- input selection and ordinary device binding contain no AGC/effects write;
- the same-device recovery path can restore enhancements but never changes AGC;
- Live Start requests both AGC and Audio enhancements Off and updates the
  controls;
- successful writes remain authoritative through stale notifications; and
- the nesting of named effects under the master switch is documented.

A Windows 11 runtime test remains required for every target driver:

1. Select the same physical microphone in ChronoPulse and Windows Settings.
2. Confirm **Off** updates Windows 11 Audio enhancements and clears the legacy
   Enable audio enhancements checkbox.
3. Select **Use Windows device effects** and confirm Windows accepts the master
   enabled state without ChronoPulse claiming a particular effect name.
4. Enable AGC and/or Audio enhancements in Windows, select another input in
   ChronoPulse, and return. Confirm selection alone did not change either
   endpoint's processing state.
5. Start Live measurement and confirm AGC and Audio enhancements, including the
   legacy checkbox representation, are Off before capture.
6. If named effects such as Voice Clarity or Voice Focus are present, confirm
   their rows disappear from Windows 11 Settings once the master state is Off.
   A row that survives means that driver honors the property only for its own
   APOs, and the capture path is still processed.
