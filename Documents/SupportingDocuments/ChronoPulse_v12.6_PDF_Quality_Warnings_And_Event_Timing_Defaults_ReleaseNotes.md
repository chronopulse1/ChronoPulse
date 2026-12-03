# ChronoPulse v12.6 release notes

## PDF quality-warning policy

- Removed report-level warnings based only on the maximum number of off-grid
  noise events observed in one rolling integration window.
- Removed report-level warnings based only on the maximum number of robust rate
  fit rejections observed in one rolling integration window.
- Retained both maximum values in the per-position settings and quality table.
  They remain available as diagnostics and are not discarded.
- Rate uncertainty, amplitude scatter, incomplete runs, missing positions,
  missing stabilization, mixed settings, and legacy metadata continue to
  produce report warnings as before.

The removed rules used an absolute peak count without an event-count
denominator or persistence measurement. Occasional rejected events are expected
from robust detection and fitting, and a long run is more likely to contain one
unusual window. The former rules could therefore mark a sound ten-minute run as
having warnings even when its uncertainty remained low.

## Event Scope defaults

- `Show A to A Times` is enabled by default for a new installation or a user
  profile that has not previously saved this preference.
- `Show A to C Times` is enabled by default under the same conditions.
- Existing saved choices remain authoritative. A user who previously disabled
  either option will continue to have it disabled after upgrading.
- The Rate/Event combined view continues to mirror the Event Scope selections.

## Verification

- Added model regression coverage proving that peak noise and rejection counts
  remain diagnostics and do not create report warnings.
- Extended the Event Scope layout verifier to require both timing check boxes to
  be checked in the default UI definition.
- Updated the PDF design document to distinguish peak-window diagnostics from
  report warning criteria.
- Updated release-version-coupled verification checks to expect v12.6.
