# ChronoPulse v12.3 Amplitude Sigma Display Fix

Date: 2026-08-18

## Corrected

- The Deviation Amplitude panel now displays sigma to one decimal place rather
  than rounding it to a whole degree. For example, a calculated sigma of
  `0.4°` is now displayed as `σ 0.4` instead of `σ 0`.
- Rate sigma remains displayed to one decimal place.

## Design impact

This is a display-formatting correction only. The exact Welford population-
sigma calculation, admitted measurement samples, histogram data, database
records, and all other analysis behavior are unchanged.

Named display-precision constants now make the Rate and Amplitude formatting
contract explicit at the rendering call site. The Deviation correctness
verifier guards both sigma precision settings against regression.

Four source verifiers whose version guards still expected `12.2` in the
attached v12.3 baseline now correctly expect `12.3`. This is verification-only
housekeeping and does not change the application version or runtime behavior.
