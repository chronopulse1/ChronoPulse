# Custom Watch Parameters

ChronoPulse v11.2 supports a `Custom` Watch Type for records whose acceptable
limits do not match a built-in profile. Custom parameters affect tolerance
evaluation and highlighting in the Radar Display; they do not alter measured
Rate Error, Beat Error, or Amplitude values.

## User workflow

1. Open or create a watch record in **Watch Records**.
2. Select **Custom** from **Watch Type**.
3. Select **Watch Parameters...**.
4. Define:
   - minimum and maximum Rate Error in seconds/day;
   - maximum Beat Error in milliseconds;
   - minimum and maximum horizontal Amplitude in degrees; and
   - minimum and maximum vertical Amplitude in degrees.
5. Save the watch record.

The dialog can copy any standard profile as a starting point. Closing the
dialog with **OK** changes only the in-memory watch-record draft. The values are
written to the database only when the containing record is saved. This keeps
custom-parameter edits consistent with the Watch Records unsaved-change model.

## Validation

A Custom record cannot be saved unless all values are finite and:

- minimum Rate Error is less than maximum Rate Error;
- maximum Beat Error is nonnegative;
- each Amplitude range is increasing; and
- Amplitude limits remain between 0 and 360 degrees.

Beat Error intentionally uses only an inclusive maximum. A lower Beat Error is
always preferable, so a nonzero minimum would incorrectly reject better
measurements.

## Persistence and migration

Database schema 45 adds the one-to-one `watch_custom_tolerances` table. Each row
is owned by one watch through a primary-key foreign key with `ON DELETE CASCADE`.
Standard watch records have no row in this table.

The save operation is transactional:

- a Custom record inserts or updates its custom tolerance row;
- changing a record to a standard type deletes any obsolete custom row; and
- the watch record and tolerance row commit or roll back together.

Schema version 44 databases migrate to version 45 by adding the table without
changing existing watch records. The migration validates the expected version
44 core tables before beginning and runs in a transaction.

## Radar Display

The Radar Display resolves its tolerance profile from the complete watch
record:

- standard type: use the built-in profile;
- Custom type: use the record's validated custom profile.

A missing or invalid Custom profile produces an explicit error instead of
silently falling back to a standard profile.

## Export

The active-watch spreadsheet includes readable custom tolerance ranges. The
all-watch spreadsheet includes dedicated numeric columns for every custom
limit. Standard records leave those custom columns blank. Radar Display image
exports include the values already shown in the tolerance panel.
