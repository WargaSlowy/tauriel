# Apps Section Design

Date: 2026-12-06
Status: awaiting approval

## Intent

Add a new "Apps" section to the Tauriel dashboard: two bento cards showing
(1) every package installed on the distro and (2) the processes currently
running, presented btop-style.

## Goals

- New row in the existing dashboard titled/navigated as "Apps", containing
  exactly two cards side by side.
- **Installed Packages card**: full list of packages from the distro package
  manager, auto-detected from the distro in use (see Data layer): `pacman` on
  Arch/derivatives (EndeavourOS, Manjaro, …), `dpkg` on Debian/Ubuntu family,
  `rpm` on Fedora/openSUSE family. Name + version, with a total count and the
  detected distro/package manager in the subtitle, plus a text filter to
  narrow the list. If neither the distro nor its tools are recognized, the
  card shows an empty state.
- **Running Processes card**: live process table in the spirit of btop —
  columns PID / USER / CPU% / MEM% / NAME, sorted by CPU% descending,
  refreshed every second, showing the top N rows with scroll for the rest.
- Fits the existing cyber-brutalism monochrome theme (JetBrains Mono, #0b0b0b
  background, 1px borders) with no new colors except what btop-style CPU/MEM
  emphasis needs within the monochrome palette (e.g. brighter text for
  high-usage rows).

## Non-goals

- Killing/suspending processes (view-only).
- Package install/remove/upgrade actions (view-only).
- Detecting every package manager in existence. Coverage is the three common
  families (pacman, dpkg, rpm); anything else falls back to an empty state.
- Per-package metadata beyond name and version (no sizes, no repos, no
  dependencies).
- A separate nav tab/ page — the section lives on the current dashboard page.

## Constraints

- Same codebase patterns: `SystemInfo`-style static readers for data,
  dashboard builds cards, 1 s `QTimer` refresh already in place.
- Strict build: `-Wall -Wextra -Wconversion -Werror` and `.clang-tidy` with
  `WarningsAsErrors: '*'` must stay clean (GCC + clang).
- No new dependencies; Qt6 Widgets only (Qt6::Svg was removed earlier).
- 1648 rows must scroll smoothly; process table must not stall the UI
  (data reads happen on the GUI thread today — keep reads cheap; `pacman -Q`
  runs once at startup, not every tick).

## Approaches (decided)

| # | Approach | Trade-off | Chosen |
|---|----------|-----------|--------|
| A | Qt native `QTableWidget` + QSS styling | Free scroll/sort/keyboard for 1648 rows; least code; tables are what Qt already does well | **Yes** |
| B | Fully custom-painted table widgets | Most btop-faithful, consistent with existing custom charts, but reimplements scroll/hit-test by hand | No |
| C | Hybrid: QTableWidget for packages, custom paint for processes | Two styles to maintain for no functional gain | No |

Rationale: existing widgets are custom-painted because Qt has no area chart /
heatmap / donut. For tables Qt ships a good one. Approach A was picked by the
user.

## Design

### Data layer — `SystemInfo` additions (static, matching existing style)

- `static std::vector<PackageInfo> GetInstalledPackages();`
  - Distro detection: read `/etc/os-release` for `ID` and `ID_LIKE`.
    Map to a package manager:
    - `arch`-ish (`arch`, `endeavouros`, `manjaro`, `artix`, or `ID_LIKE`
      containing `arch`) → `pacman -Q`
    - `debian`-ish (`debian`, `ubuntu`, `linuxmint`, `pop`, or
      `ID_LIKE` containing `debian`/`ubuntu`) → `dpkg-query -W`
      (`-f='${Package}\t${Version}\n'`)
    - `rhel`-ish / `fedora` / `suse`-ish (or `ID_LIKE` containing `fedora`,
      `rhel`, `suse`) → `rpm -qa --qf '%{NAME}\t%{VERSION}-%{RELEASE}\n'`
    - No match → empty vector (card shows empty state).
  - Runs the query once (lazy, cached in a static) and parses
    `name<TAB>version` per line. `PackageInfo { std::string name; std::string version; }`.
  - Uses `popen`/`pclose`; failure or empty output → empty vector.
- `static std::vector<ProcessInfo> GetProcesses();`
  - Scans `/proc/[0-9]*/`: reads `stat` (comm, utime, stime), `status`
    (Uid → user via `getpwuid`), and computes MEM% from
    `/proc/[pid]/statm` resident pages × page size / MemTotal.
  - CPU% is a delta between successive calls (same priming pattern as
    `GetCpuUsage()`): store previous `utime+stime` per pid in a static map;
    first sighting reports 0.
  - Returns rows sorted by CPU% desc. Cheap: a few hundred /proc entries.

### UI layer — dashboard

- `BuildAppsRow()` returning a `QGridLayout*`, added after `BuildBottomRow()`
  in the constructor. Column stretch 1:1.
- **Installed Packages card** (`MakeCard("Installed Packages", …)`):
  - Subtitle set once after load: `"1648 packages · EndeavourOS · pacman"`
    (distro pretty-name from `/etc/os-release` + detected tool; or the empty
    state text).
  - `QLineEdit` filter above the table; filtering is case-insensitive
    `QString::contains` on name (and version), re-applied on text change.
  - `QTableWidget` with columns Name, Version; no vertical header; grid off;
    alternating row colors from QSS; scroll as needed; rows not editable.
  - Filled once at startup (package set doesn't change while the app runs;
    re-scan is a non-goal).
- **Running Processes card** (`MakeCard("Running Processes", "live", …)`):
  - `QTableWidget`, columns PID / USER / CPU% / MEM% / NAME; sorted by CPU%
    desc (custom sort each refresh, not header-click interactive for v1 —
    header sort can come later).
  - Refreshed from the existing 1 s `Refresh()` tick via
    `RefreshProcesses()`: rebuild rows only if the visible set changed
    enough to matter — simplest correct version: update cell texts in place
    for existing pids, insert/remove rows as processes appear/disappear,
    re-sort order. (Full rebuild every tick is acceptable v1 if in-place
    update proves fiddly; note in code which one is implemented.)
  - Keep at most ~200 rows (system + user processes; anything beyond the
    top 200 by CPU is noise in a bento card).
  - `%` values formatted with one decimal; monospace column alignment via
    QSS (`QTableWidget { font-family: "JetBrains Mono"; }`).

### Styling — `theme.qss`

- New rules: `QTableWidget`, `QHeaderView`, `QLineEdit`, `QScrollBar` tuned
  to the existing palette (#0b0b0b / #131313 / #262626 borders, #ededed text,
  #6f6f6f secondary). No new accent colors.

### Layout

- New row appended after the Disk I/O row; window minimum height may need a
  bump (section adds ~300 px) — resize default from 1180×860 to something
  like 1180×1180 so the new row fits without scrolling the window.

## What's left to the builder

- Exact QSS details (row height, header padding) — match existing card
  rhythm (16/14 px margins, 12 px spacing).
- Whether process rows are updated in place or rebuilt each tick (both
  acceptable; pick one, note it in a comment).
- Verification: build GCC + clang strict, clang-tidy clean, offscreen run
  exit 124, plus a check that the two tables actually contain data
  (offscreen screenshot or assert-style probe).
