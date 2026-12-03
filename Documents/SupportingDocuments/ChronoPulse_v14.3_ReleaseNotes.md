# ChronoPulse v14.3 — ISO invalidation safeguard

## Correction

An automatic-reset failure during ISO acquisition now latches its reason before
deferred shutdown. Extended signal loss, an audio discontinuity, or a material
BPH change cannot promote ISO endpoints merely because shutdown reaches the
target with a recent accepted sample.

The first invalidation reason is retained in the existing capture metadata.
Database finalization checks it before target-duration and continuity checks.
The marker survives a failed finalization transaction, save retry, and database
reopen. If the initial marker write fails, the in-memory reason is retained and
finalization is blocked until its retry succeeds. A process crash before any
successful marker write cannot guarantee persistence of that reason.

Invalidated measurements can still replace the ordinary position diagnostic
trace under the existing save behavior. They cannot replace ISO endpoints or
curve samples. The ordinary saved context retains the first invalidation reason.
Normal captures reject the ISO-only invalidation API. Polar, audio processing,
trace reduction, and Deviation calculation are unchanged.

## Compatibility and verification

The application version is 14.3; the database schema remains 49. Existing
captures without an invalidation reason retain the prior acceptance rules.
This change cannot retrospectively identify invalidated runs saved by an older
version. The included v14.1 Word/PDF documents remain historical; this note
documents the focused v14.3 behavior.

The ISO persistence regression test covers failures before, at, and just after
the target, preservation of existing ISO data, a forced transaction failure,
reopen/retry, first-reason retention, and ordinary-capture isolation. The
source-contract checker verifies promotion ordering and the retry guard.
The Qt/SQLite integration test must run in the platform build; Qt is unavailable
in the environment used to prepare this package.
