# Apps Page Design — Tauriel

Date: 2026-12-06
Status: awaiting approval

## Intent

Move the Apps section (Installed Packages + Running Processes) out of the
dashboard into its own page, navigable from the header. Today everything is
stacked in one 1520px-tall window; the dashboard only needs ~860px without
the Apps row, and the two tables deserve full-height room.

## Goals

- Header nav shows `Dashboard` and `Apps`, clickable, active item styled
  (`navOn`), inactive item styled (`navOff`, new QSS).
- One window; the body below the header swaps between the two pages.
- Dashboard page = header + top/middle/bottom rows (Apps row removed),
  default height back to 1180×860.
- Apps page = the two cards side by side, tables stretch to fill height.
- The 1 Hz timer refreshes only the visible page; package list is cached
  (static) and never re-queried.
- Probe keeps passing: `pkgTable`/`pkgFilter`/`procTable` objectNames stay,
  `findChild` reaches widgets inside a hidden stacked page.

## Non-goals

- No new windows, no QTabWidget, no routing/history, no keyboard shortcuts
  (can be added later if wanted).

## Approaches considered

- **A (chosen): QStackedWidget under a shared header, nav labels in the
  existing header nav slot.** Smallest diff; the header already reserves a
  nav area with `navOn`; single window; monochrome style untouched.
- **B: QTabWidget.** Rejected: fights the custom header, needs QSS rework,
  visual change nobody asked for.
- **C: Separate window.** Rejected: user asked for a page, and window
  management is worse.

## Decided

- Nav items are clickable `QLabel`s with `cursor: pointing-hand`, object
  names `navDashboard`/`navApps`; switching = `QStackedWidget::setCurrentIndex`.
- `Dashboard` widget becomes page 0, a new `AppsPage` (the existing
  `BuildAppsRow` content, moved) page 1.
- Timer: `Refresh()` checks the current page and refreshes only that page's
  widgets. Packages load once at startup (already cached in
  `SystemInfo::GetInstalledPackages`).
- First activation of the Apps page primes the process delta baseline via
  the existing first-call-zero behavior — no special casing.
- Probe: add an assert that clicking `navApps` reveals `procTable` and
  clicking `navDashboard` returns (page switch works, not just widget
  existence).

## Left to the builder

Implementation order, exact signature changes, test/probe edits, and the
verification sweep — all in the plan.
