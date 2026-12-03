# Main Display BPH and Lift-Angle Popups

## Behavior

- Click the **BPH** value in the main measurement header to open a compact paged selector. **Auto** remains permanently visible above a 4-column × 7-row manual-value grid. The 56 manual values are divided across two pages.
- Click the **Lift Angle** value to open a compact paged selector for the complete Watch Settings range (1° through 90°). A 5-column × 6-row grid presents 30 values per page across three pages: 1°–30°, 31°–60°, and 61°–90°.
- Large previous/next arrow buttons and a page indicator appear below each grid. The first/last unavailable arrow is disabled, and the keyboard Left/Right arrows perform the same paging action.
- Each selector opens directly to the page containing the current value. Button text is enlarged for readability while the popup remains narrower than the original all-values grid.
- The currently selected setting is highlighted. The supported BPH list uses **17786**, correcting the former **17186** entry. An existing persisted 17186 selection is migrated automatically to 17786 during startup.
- Selecting a value closes the popup and updates the existing Watch Settings control. There is no duplicate setting state.
- Clicking outside a popup or pressing Escape closes it without changing the setting.

## Measurement behavior

- While paused, the new value is applied immediately and used for the next run.
- During Live stabilization, the detector/analysis state is refreshed before acquisition begins without restarting the stabilization countdown.
- During an active Live, Playback, or Simulation measurement, selecting a different value invokes the existing Reset operation. Calculations, displays, measurement timing, and position capture restart while the current input worker continues uninterrupted.
- No confirmation dialog is displayed.

## Persistence

The selections are stored in the application settings table using:

- `watch_bph`
- `watch_lift_angle`

Both the header popups and the Watch Settings controls use the same persistent values.

## Verification

Run:

```bash
python3 verification/verify_header_bph_lift_angle_popups.py
```
