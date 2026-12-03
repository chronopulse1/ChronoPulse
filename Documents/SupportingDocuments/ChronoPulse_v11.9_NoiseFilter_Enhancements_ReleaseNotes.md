# ChronoPulse v11.9 Noise Filter and Enhancements Release Notes

## Electrical noise rejection

- Adds **Electrical Noise Filter (60 Hz)** to **Settings/Advanced > Misc**,
  immediately below **High Pass Cutoff**.
- Defaults to **Off** when no saved preference exists and persists subsequent
  user choices in the watch database.
- Removes the persistent 60 Hz interference family and measured 3, 4, and
  6 kHz electronic tones with an adaptive narrowband canceller.
- Applies filtering only to the shared analysis copy used by scopes, detection,
  and analytics. Raw WAV recording and audio monitoring remain unchanged.
- Preserves exact pass-through behavior and performs no filter-state updates
  while disabled.
- Resets adaptive history when the option changes, a detector epoch restarts,
  or a new sample rate is configured.
- Supports ChronoPulse capture rates from 44.1 through 384 kHz with a
  sample-rate-independent adaptation time.

## Windows microphone enhancements fixes

- Replaces the Boolean **Enhancement** checkbox on Windows with an **Audio
  enhancements** selector containing **Off** and **Use Windows device effects**.
  Windows owns device-specific choices such as **Voice Clarity**;
  ChronoPulse controls the master effects state without pretending to
  enumerate driver-specific modes.
- Maps Qt input devices to Windows capture endpoints by the exact
  `QAudioDevice::id()` first. Devices with duplicate display names no longer
  disappear from enhancement control or risk controlling the wrong endpoint.
- Aligns visibility with the active Windows effects store used by the Windows
  11 per-device **Audio enhancements** selector and its endpoint master state.
  The control remains visible when Windows moves the recognized master state
  between those stores after selecting a named mode such as **Voice Clarity**.
  Active effects-store Audio Processing Object (APO) registrations are also
  accepted, while stale/inactive registrations found only in the general
  endpoint store remain ignored.
- Retains positively confirmed capability through an automatic rebind of the
  same exact endpoint, covering the brief store transition Windows emits when
  switching between **Off** and **Voice Clarity**. The confirmation is cleared
  for every genuinely different microphone.
- Retains the selected input device across property-driven Qt device-list
  refreshes. A refresh of the same endpoint no longer behaves like a manual
  selection of another device that forces enhancements Off.
- Preserves an explicit idle selection when the same microphone is rebound
  after a Windows endpoint restart or property-driven device-list refresh.
- Restores the established idle hot-plug behavior: a genuine microphone
  addition or removal reruns `PreferredAudioDevices` and automatically selects
  the highest-priority available input. Only a Windows re-enumeration with the
  same logical device set preserves the current selection.
- Continues locking the capture device for an active run; plugging or removing
  microphones cannot silently move an in-progress measurement to another
  endpoint.
- Automatically disables microphone enhancements as soon as a Live Start is
  accepted, including when stabilization delays opening the audio worker, and
  reasserts Off immediately before capture begins.
- Maps ChronoPulse **Off** to Windows 11 **Audio enhancements: Off**. The same
  `PKEY_AudioEndpoint_Disable_SysFx` master state also clears the legacy
  **Enable audio enhancements** checkbox shown on the device's Advanced page.
- Writes the Windows system-effects flag to both the endpoint and effects
  property stores so drivers that honor either representation receive the same
  requested state.
- Treats a successful property-store write as authoritative for the current
  endpoint binding. Stale property notifications generated while Windows
  restarts/re-enumerates that endpoint cannot reverse the selector.
- Resets that session authority when a genuinely different endpoint is
  selected or Live capture starts, preserving the required default-Off and
  measurement behavior.
- Does not persist this selector in ChronoPulse. A new device selection and
  every Live Start use **Off**; an automatic idle rebind of the same endpoint
  preserves the current selection only long enough to survive the Windows
  endpoint refresh.
- Leaves the separate Windows 11 **Voice Focus** / Windows Studio Effects
  control under Windows ownership. It is not another Audio enhancements mode
  and is not changed by this selector.
- Keeps the original checkbox UI and platform implementation on Linux and
  Apple builds; the Windows selector is never displayed there.

The ChronoPulse Electrical Noise Filter and Windows microphone Enhancements
control are separate features. Disabling the ChronoPulse filter restores the
original analysis path regardless of the Windows enhancement setting.

## Engineering and documentation

- Isolates DSP behavior in `ElectricalNoiseFilter.h/.cpp`.
- Adds strict-warning deterministic filter tests and static integration checks.
- Documents purpose, signal routing, persistence, DSP behavior, lifecycle,
  verification, and source ownership in
  `ElectricalNoiseFilterDesignAndBehavior.md`.
- Documents the Windows selector's modes, lifecycle, property mapping,
  platform boundary, Voice Focus limitation, and verification in
  `WindowsAudioEnhancementsDesignAndBehavior.md`.
- Keeps the application version at **11.9**.
