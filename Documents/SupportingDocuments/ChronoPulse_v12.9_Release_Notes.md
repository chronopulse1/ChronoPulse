# ChronoPulse v12.9 Release Notes

## Changes from v12.8 CM108 cleaned test build

- macOS factory/reset **Microphone Gain default is now 50%**, matching Windows and Linux. A persisted user gain still overrides the factory value at startup.
- The tested C-Media CM108 (`VID 0x0D8C`, `PID 0x013C`) retains the v12.8 direct UAC1 behavior that disables and verifies device-side AGC before capture.
- **Signal Scopes now use peak-driven automatic vertical scaling** modeled on the Advanced Event Scope behavior:
  - Raw, Smoothed, and Enhanced remain bipolar and zero-centered.
  - Rectified remains unipolar from zero upward.
  - Approximately 12% vertical headroom is added above the observed peak.
  - Scale expansion is immediate so a newly larger packet is not visually clipped.
  - Downward scaling uses hysteresis and gradual release to avoid visible pumping.
  - The legacy 0.50 automatic full-scale ceiling has been removed.
  - Existing 0.5x through 16x Zoom remains a vertical magnification control applied relative to the automatic base scale.
  - No +1.0 or -1.0 digital full-scale reference lines are added.

## Verification additions

- `ChronoPulseSignalScopeAutoScaleTests` provides a platform-independent CTest for headroom, expansion, uncapped scaling, hysteresis, release smoothing, and the minimum display range.
- `Tools/verify_v12_9_mic_default_and_signal_autoscale.py` checks the v12.9 version/default/autoscale source contract.
