# ChronoPulse 15.3 — Power Reserve

Power Reserve is a new tab between **Reg Pins** and **ISO Display**. Its matching
Visible Tabs preference is global and persistent.

Open a saved Watch Record, select a position, fully wind the watch, select
**LIVE**, and press the normal Run button from Power Reserve. The clock starts
immediately. Expected reserve is a comparison marker, not an automatic deadline.
The test confirms a stop after three minutes without credible beats and reports
the duration to the last credible beat, excluding confirmation time. Noise that
masks ticking for that interval can produce an early result.

The display provides rate or estimated accumulated gain/loss above an amplitude
chart, expected/detected-time markers, full-run navigation, Test History and
Export Image. Missing readings remain gaps; the gain/loss estimate excludes
unknown intervals and reports covered measurement time.

History is stored separately with the watch. User stops and interruptions remain
viewable as partial results. Async checkpoints, bounded trend summaries, worker
chart preparation and visible-only refreshes keep long-run history processing
off the GUI acquisition path. Known audio failures interrupt the test rather
than certifying watch exhaustion. Existing cross-platform sleep protection and
the production two-second Qt audio buffer are retained.

The database upgrades transactionally to schema 50, preserving existing data.
Keep a database export from the previous release if you need to compare with an
older build that only supports schema 49. The complete source/build package is
preserved. No temporary measurement diagnostics or QCustomPlot changes are added.

See [Power Reserve design and behavior](Documents/SupportingDocuments/PowerReserveDesignAndBehavior.md)
for the workflow, exact stopping policy, calculations, persistence and tests.
Power Reserve PDF/spreadsheet sections are not included in this release.

## Review refinements

- Resize bursts now share one restartable 150 ms refresh timer. Obsolete
  history work is canceled, and pending resize refreshes are canceled when
  the tab is hidden or the application shuts down.
- Timing policies use named constants in their owning components, with
  separate names for independent policies that currently share a value.
  Existing measurement durations, timeouts and stopping rules are preserved.
- Design documentation now describes refresh scheduling and lists the timing
  policies. Widget regression coverage includes resize bursts, hiding and exit.

## Validation

- The complete Release application and test targets built successfully on
  Linux x86-64 with GCC 13.3 and Qt 6.11.2.
- All **19 CTest targets passed**, including the new Power Reserve tests and
  the existing ISO, trace, Deviation, database, PDF and sleep-inhibitor tests.
- Power Reserve coverage includes the three-minute boundary and beat resumption,
  save failure/retry, shutdown/recovery, schema migration, deletion, and an
  **80-hour synthetic dataset** with a known spike and measurement gap. The
  spike and gap remain represented in both the overview and zoomed data.
- The real Qt widget was checked in dark/light themes, including historical
  selection, accumulated gain/loss, hour labels and synchronized plot alignment.
- Visible Tabs and ISO source-contract verification scripts passed.

The 80-hour fixture is accelerated test data, not a completed 80-hour live watch
test. Native Windows/macOS builds, microphone/disconnection tests and multi-day
hardware runs remain for platform acceptance. No such hardware validation is
claimed by this package.
