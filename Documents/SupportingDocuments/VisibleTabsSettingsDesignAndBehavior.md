# Visible Tabs Settings: Design and Behavior

## Purpose

The **Settings / Advanced > Visible Tabs** page lets the operator reduce the
number of optional analysis tabs shown in ChronoPulse's main display. It is
inserted immediately after the existing **Positions** settings page.

These are application-wide preferences. They are not stored with a Watch
Record, and changing the active Watch Record does not change them. Every option
defaults to visible on a new installation.

## Configurable tabs

The page exposes these tabs in this order:

1. Rate/Event
2. Adv Event Scope 1
3. Adv Event Scope 2
4. Beat Scope
5. Sound Scope
6. Signal Scopes
7. Deviation
8. Radar Display
9. Dial Trace
10. Total Trace
11. Reg Pins
12. Power Reserve
13. ISO Display

The core Settings / Advanced, Watch Records, Rate Scope, and Event Scope pages
remain available. **Polar Display is intentionally absent**: its availability
continues to be controlled exclusively by the active saved Watch Record's
Movement Type. ISO Display is configurable globally and has no Movement Type
visibility dependency.

## Persistence contract

Each option has a stable key below `visible_tabs/` in the existing global
`application_settings` store. A checked option is stored as `1`; an unchecked
option is stored as `0`. Missing or unrecognized values use the safe default of
visible. Labels and visual tab indexes are never used as persistence keys.

The preferences therefore follow the existing ChronoPulse application-settings
lifecycle without changing the watch database schema or adding fields to a
Watch Record.

## Runtime behavior

MainWindow owns a stable key-to-page registry and applies each preference with
`QTabWidget::setTabVisible()`. Pages are hidden, not removed or destroyed, so
their renderers, stored-data selections, and signal connections remain intact.
The current page is changed to Settings / Advanced before a current optional
page is hidden.

Visibility controls are disabled from the start of stabilization through active
capture and worker shutdown. A defensive idle-state check also rejects queued
or programmatic edits during that interval. This prevents a measurement tab
from disappearing while it owns a latched Normal, Polar, or ISO run.

**Show All** restores the default in which all twelve optional tabs are visible.

## Code structure

- `VisibleTabsSettingsWidget` is presentation-only. It owns checkboxes and
  emits stable-key changes, but knows nothing about MainWindow, SQLite, Watch
  Records, or measurement state.
- `MainWindow` defines the supported tab registry, owns runtime policy, loads
  and saves preferences, and reconciles main-tab visibility.
- `VisibleTabsSettingsTests.cpp` verifies ordered construction, default state,
  signal blocking, stable object names, Show All delegation, and run-state
  editing locks.
- `Tools/verify_visible_tabs_settings.py` verifies exact integration mappings,
  persistence defaults, run-state guards, CMake wiring, and Polar separation.
