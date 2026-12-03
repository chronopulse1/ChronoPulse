# Recording calibration sidecars

ChronoPulse writes a `.wav.cal` JSON sidecar next to a recording when a calibrated sample rate is active. Playback uses the sidecar's immutable measured sample rate rather than the computer's current Live calibration.

Schema revision 4 stores:

- nominal and measured sample rates;
- calculated clock error;
- statistical 95% interval and degrees of freedom;
- Internet path allowance;
- authoritative timebase allowance;
- explicit calibration grade and normalized compatibility score;
- calibration ID, producing version, method, date, duration, and device;
- optional temporal segment diagnostics;
- optional provider-slope diagnostics and provider counts; and
- endpoint replacement and legacy-evidence markers.

For v11.2, the authoritative allowance is the larger of the statistical and Internet path components. Temporal and provider-slope fields are diagnostic and may legitimately exceed the authoritative allowance without invalidating the sidecar.

Reference requires evidence from at least two qualified independent providers. Provider-slope disagreement itself is informational, not an additional authoritative uncertainty component.

Revisions 1-3 remain readable and are validated according to the evidence their historical schemas could contain. Playback recalculates clock error from the measured sample rate and normalizes the compatibility score to the explicit grade when present.
