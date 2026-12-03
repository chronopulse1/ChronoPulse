# ChronoPulse v15.9 — per-tab parameter defaults

The Analysis, Simulation and Misc settings tabs each have a **Restore Defaults**
button. It resets every editable parameter on that tab immediately; there is
no confirmation dialog. Each button's tooltip lists the values it restores.

| Tab | Parameter | Factory value |
| --- | --- | --- |
| Analysis | Integration time | 20 s |
| Analysis | Horizontal stabilization | 4 s |
| Analysis | Vertical stabilization | 4 s |
| Analysis | Overall measurement time | 10 min |
| Simulation | Sample rate | 48,000 Hz |
| Simulation | BPH | 28,800 |
| Simulation | Rate error | +3 s/day |
| Simulation | Amplitude | 270 degrees |
| Simulation | Beat error | 0.5 ms |
| Simulation | Movement archetype | Realistic (generic) |
| Misc | High-pass cutoff | 200 Hz |
| Misc | Electrical noise filter | Off |
| Misc | C-event onset amplitude | On |
| Misc | Color theme | Dark |

## Scope and persistence

A reset affects only its own tab. Watch Settings (including BPH and lift angle),
audio devices and gains, calibration, visible tabs, saved watch records and
measurement samples are left as they are. The Misc database-location button is
an informational action and has no value to reset.

Existing persistence behavior is preserved. Analysis timing/integration, the
Misc filter and onset selections, and the theme are saved through the usual
preference handlers. Simulation values and the high-pass cutoff use their
existing session-only behavior and start at factory values when the application
is next launched. No database migration or global preference deletion is needed.

## Implementation

`MainWindow.ui` defines the three buttons and their tooltips. The Simulation and
Misc parameter frames have additional space for their button rows.

`MainWindow::RestoreAnalysisParameterDefaults`,
`RestoreSimulationParameterDefaults` and `RestoreMiscParameterDefaults` are
shared by first-run setup and the corresponding button. Combo selections use
stored item data; the integration default is found by mode and duration.
Startup establishes defaults before database preferences are restored, so
existing saved choices remain effective on launch.

The reset functions leave widget signals enabled. Changes therefore reach the
measurement engine, electrical-noise filter, scope packet caches, theme and
existing preference handlers through the same paths as manual edits. Repeated
clicks with values already at their defaults leave the values unchanged.

All three buttons follow the existing run/stop parameter-editing lock. The
functions additionally reject requests while the GUI is in run mode or a
measurement worker is running/stopping, protecting active measurement settings.

The release remains v15.9 and retains the preceding trace-query, fit-point,
legend, QCustomPlot and packaging corrections.

## Validation

The complete application built with Qt 6.11.2 on Linux, and all 25 existing
CTest suites passed. A separate check using the compiled MainWindow exercised
the actual buttons, every restored value, per-tab isolation, repeated clicks,
preservation of existing preferences at startup, persistence after resetting
and restarting, and button locking/unlocking around an actual simulation run.
Watch BPH, lift angle and audio gain remained unchanged through all three resets.

All three pages were rendered and visually reviewed in both themes at the
1280 x 750 minimum window size. Existing resizable-UI, electrical-noise-filter
integration and position-nomenclature source checks also passed.

Native Windows and macOS compilation was not performed in this environment.
On those platforms, rebuild the application and verify each button while
stopped, during a run, and after stopping; restart once to confirm saved
Analysis and Misc preferences.
