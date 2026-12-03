# Calibration Quality 80+ and Sidecar Version Policy

> **Historical note:** The calibration-quality portion of this document was superseded by ChronoPulse v11.1.1. The current policy uses explicit Operational (<=2.5 ppm), Precision (<=1.0 ppm), and optional Reference (<0.5 ppm) grades. The recording-sidecar version policy described below remains applicable.


This maintenance change completes three pre-test refinements:

- **Good** calibration quality now begins at **80/100**. Scores 60–79 remain
  Preliminary and 0–59 remain Insufficient. The existing hard green gates are
  unchanged: conservative uncertainty no greater than 0.25 ppm, at least four
  hours of observation, at least 30 accepted observations, and uninterrupted
  audio.
- The sound-card calibration documentation now accurately states that Playback
  uses a valid recording-specific `.wav.cal` measured rate and otherwise falls
  back to the WAV nominal rate; Simulation remains nominal.
- Recording sidecars now publish a formal major-version/additive-revision policy.
  The writer emits `version: 1` and `schema_revision: 2`. Missing revisions are
  interpreted as revision 1, unknown optional fields are ignored, and unsupported
  major versions are rejected.

This document records the quality-threshold and sidecar-policy maintenance
change. The originally deferred architecture work was completed in the later
Audio Calibration Architecture Refactor and Designer Calibration Interfaces
changes: calibration UI, controller, persistence, SNTP transport, audio capture,
and statistical estimation now live in focused components, and the user-facing
layouts are owned by source-controlled `.ui` files rather than `MainWindow`.
