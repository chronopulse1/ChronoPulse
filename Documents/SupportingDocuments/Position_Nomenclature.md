# Position Nomenclature Presentation Layer

ChronoPulse stores and calculates watch positions with one stable set of canonical
identifiers:

`DU, DD, CL, CD-, CD, CD+, CR, CU+, CU, CU-`

The persistent **Position Labels** choice on the Positions tab changes only the
names and icons shown to the user. It never renames database rows and never
changes the position keys used by Radar Display, Reg Pins, DVm/Φ, Deviation, or
trace calculations.

## Display mapping

As of **v15.8p**, the dial label identifies the hour mark uppermost when the
watch is vertical. This convention assumes a crown at 3 o'clock. For example,
12H has the crown pointing right, while 3H has the crown pointing up.

| Canonical ID | Crown Positions | Dial Positions |
|---|---|---|
| DU | DU | DU |
| DD | DD | DD |
| CL | CL | 6H |
| CD- | CD- | 7:30H |
| CD | CD | 9H |
| CD+ | CD+ | 10:30H |
| CR | CR | 12H |
| CU+ | CU+ | 1:30H |
| CU | CU | 3H |
| CU- | CU- | 4:30H |

## Implementation rules

- `WatchAnalysis/PositionPresentation.h` is the only mapping authority.
- `PositionSetDefinition.h` continues to define canonical set membership.
- `watch_position_nomenclature` persists `crown` or `dial`; missing or invalid
  values fall back to `crown`.
- UI selectors keep the canonical ID in item data and change only visible text.
- Right-rail buttons keep their canonical `watchPosition` property and change
  only their SVG and tooltip. The marker in a dial SVG shows the same physical
  crown location as its matching crown SVG, in both light and dark themes.
- Spreadsheet exports use the selected display nomenclature but calculations
  and database queries remain canonical.
- The choice is locked while a measurement is active, matching the position-set
  selector and preventing a run from changing presentation midway through a
  captured position.

## Diagnostic conventions

- Delta Rate retains the canonical **CL - CU** calculation. Its dial label is
  derived from the catalog and therefore reads **6H - 3H**.
- DVm retains its cardinal crown-position calculation. Phi remains the crown
  angle measured clockwise from **CR (12H)**; changing labels does not rotate
  this reference or change its numerical result.
- ISO `Im` omits physical **12H**, which is canonical **CR**. `Im*` includes
  all six cardinal positions, including CR. Both values are reconstructed
  from the stored endpoints, so historical tests use the corrected membership
  when viewed or exported in v15.8p.

## Existing records

The correction does not change the database schema or rewrite saved crown
identifiers. Records acquired by following crown labels retain their physical
association. Older runs acquired by following the incorrect dial labels need
operator review: the stored crown key cannot establish the actual orientation
used for those measurements. There is no automatic reassignment of history.
