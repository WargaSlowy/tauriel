# Apps Section Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add an "Apps" row to the Tauriel dashboard with two bento cards: a filterable list of all installed packages (distro auto-detected) and a btop-style live process table.

**Architecture:** Data layer extends `SystemInfo` with three stateless static readers (`GetDistro`, `GetInstalledPackages`, `GetProcesses`) that parse `/etc/os-release`, run the distro's package query once via `popen`, and scan `/proc` with jiffy-delta CPU%. UI layer adds one `BuildAppsRow()` grid to the existing dashboard; both cards use `QTableWidget` styled through `theme.qss`. A small assert-based test binary and an offscreen UI probe guard the logic without any test framework.

**Tech Stack:** C++20, Qt6 Widgets (no new dependencies), CMake, GCC + clang strict builds, clang-tidy, plain-assert test binary + CTest.

**Spec:** `docs/superpowers/specs/2026-12-06-apps-section-design.md`

## Global Constraints

- Strict build stays clean: `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror` (TAURIEL_STRICT defaults ON). Test/probe code counts.
- clang-tidy clean on `src/` files with `.clang-tidy` `WarningsAsErrors: '*'`.
- No new dependencies. Qt6 Widgets only (Qt6::Svg was removed; do not re-add).
- Monochrome palette only: `#0b0b0b` `#131313` `#1f1f1f` `#262626` `#5f5f5f` `#6f6f6f` `#7a7a7a` `#ededed` `#ffffff`. Fonts come from the app-wide JetBrains Mono set in `main.cpp` — do not set `font-family` in QSS.
- Card titles (English, matching existing cards): `Installed Packages`, `Running Processes`.
- Package list loads **once** at startup (static cache); process table refreshes on the existing 1 s `QTimer`.
- View-only: no kill, no install/upgrade actions.
- Process rows capped at 200, sorted by CPU% descending.
- UI strings pinned: package subtitle format `"%1 packages · %2 · %3"` (count, distro pretty name, tool); empty state text `no package data`; filter placeholder `filter packages…`; processes subtitle `live`.

## Review Focus

1. **Unrecognized distro or failing package query must yield an empty card, not a crash or stale text** — test: `SelectPackageManager` unknown → `""` (Task 1); live `GetInstalledPackages` all fields non-empty (Task 2).
2. **First process sample must report 0% baseline, not a fake since-boot average** — test: first `GetProcesses()` call, every `cpu_percent == 0.0` (Task 3).
3. **`/proc/pid/stat` comm can contain spaces/parens** (e.g. `web content`) — test: synthetic stat line parses comm/utime/stime correctly, garbage line returns false (Task 3).
4. **PID churn between refreshes** — test: pids unique within a result, self pid present, cpu/mem within bounds (Task 3).
5. **1648-row table must fill at startup and filter to zero and back** — test: offscreen probe asserts `rowCount` at startup, filter → 0 rows, clear → rows restored (Task 4).

---

### Task 0: Baseline commit of pending work

**Files:**
- Commit everything currently modified/untracked (logo swap, clang fixes, specs)

**Interfaces:**
- Consumes: (none)
- Produces: clean working tree for feature commits

- [ ] **Step 1: Check what is pending**

Run: `git status --short`
Expected: modified `CMakeLists.txt`, `resources/theme.qrc`, `src/dashboard/dashboard.cpp`, `src/main.cpp`; untracked `docs/`, `resources/fonts/`, `resources/logo/`

- [ ] **Step 2: Commit baseline**

```bash
git add -A
git commit -m "chore: iso cube logo, clang warning fixes, design specs"
```

- [ ] **Step 3: Verify clean tree**

Run: `git status --short`
Expected: empty

---

### Task 1: Distro detection + package manager selection (pure logic)

**Files:**
- Modify: `include/system_info.hpp` (add `DistroInfo` struct + 2 statics)
- Modify: `src/dashboard/system_info.cpp` (implement)
- Create: `tests/system_info_test.cpp`
- Modify: `CMakeLists.txt` (test target + `enable_testing()`)

**Interfaces:**
- Consumes: (none)
- Produces (later tasks depend on these exact names):
  - `struct tauriel::DistroInfo { std::string id; std::string id_like; std::string pretty_name; std::string package_tool; }`
  - `static DistroInfo SystemInfo::ParseOsRelease(const std::string& content)` — pure; parses `ID=`, `ID_LIKE=`, `PRETTY_NAME=` lines; strips surrounding double quotes from values; leaves `package_tool` empty
  - `static std::string SystemInfo::SelectPackageManager(const std::string& id, const std::string& id_like)` — pure; returns `"pacman"` / `"dpkg"` / `"rpm"` / `""`
  - Test binary `system_info_test` registered with CTest

- [ ] **Step 1: Write the failing test**

Create `tests/system_info_test.cpp` with a `CHECK` macro that prints `FAIL file:line: expr` and returns 1 (do **not** use `assert()` — NDEBUG would disable it), and `main` returning 0. First tests:

```cpp
CHECK(SystemInfo::SelectPackageManager("endeavouros", "arch") == "pacman");
CHECK(SystemInfo::SelectPackageManager("manjaro", "") == "pacman");
CHECK(SystemInfo::SelectPackageManager("ubuntu", "debian") == "dpkg");
CHECK(SystemInfo::SelectPackageManager("linuxmint", "ubuntu debian") == "dpkg");
CHECK(SystemInfo::SelectPackageManager("fedora", "") == "rpm");
CHECK(SystemInfo::SelectPackageManager("opensuse-leap", "suse opensuse") == "rpm");
CHECK(SystemInfo::SelectPackageManager("gentoo", "") == "");
CHECK(SystemInfo::SelectPackageManager("", "") == "");

const DistroInfo d = SystemInfo::ParseOsRelease(
    "NAME=\"EndeavourOS\"\nID=endeavouros\nID_LIKE=arch\n"
    "PRETTY_NAME=\"EndeavourOS\"\n");
CHECK(d.id == "endeavouros");
CHECK(d.id_like == "arch");
CHECK(d.pretty_name == "EndeavourOS");
CHECK(d.package_tool.empty());
```

Selection rules (order matters): `id` ∈ {`arch`,`endeavouros`,`manjaro`,`artix`} or whitespace-token of `id_like` == `arch` → `pacman`; else `id` ∈ {`debian`,`ubuntu`,`linuxmint`,`pop`} or `id_like` token ∈ {`debian`,`ubuntu`} → `dpkg`; else `id` token-starts-with `opensuse` or `id_like` token ∈ {`fedora`,`rhel`,`suse`} → `rpm`; else `""`.

- [ ] **Step 2: Wire test into CMake**

Append to `CMakeLists.txt`:

```cmake
enable_testing()
add_executable(system_info_test tests/system_info_test.cpp src/dashboard/system_info.cpp)
target_include_directories(system_info_test PRIVATE include)
add_test(NAME system_info_test COMMAND system_info_test)
```

- [ ] **Step 3: Run test to verify it fails**

Run: `cmake -S . -B build >/dev/null && cmake --build build --target system_info_test 2>&1 | tail -5`
Expected: compile error — `SelectPackageManager`/`ParseOsRelease` not declared

- [ ] **Step 4: Implement the two statics in `src/dashboard/system_info.cpp`**

`ParseOsRelease`: line loop, split each line at first `=`, match key, strip surrounding `"`. `SelectPackageManager`: rules above; tokenize `id_like` on whitespace into a `std::istringstream` loop or `std::vector<std::string>` split helper. Helper stays in the anonymous namespace.

- [ ] **Step 5: Run test to verify it passes**

Run: `ctest --test-dir build --output-on-failure`
Expected: `system_info_test` Passed

- [ ] **Step 6: Commit**

```bash
git add include/system_info.hpp src/dashboard/system_info.cpp tests/system_info_test.cpp CMakeLists.txt
git commit -m "feat: distro detection and package manager selection"
```

---

### Task 2: Installed package query

**Files:**
- Modify: `include/system_info.hpp` (add `PackageInfo` + 2 statics)
- Modify: `src/dashboard/system_info.cpp` (implement)
- Modify: `tests/system_info_test.cpp` (append tests)

**Interfaces:**
- Consumes: `ParseOsRelease`, `SelectPackageManager` (Task 1)
- Produces:
  - `struct tauriel::PackageInfo { std::string name; std::string version; }`
  - `static DistroInfo SystemInfo::GetDistro()` — reads `/etc/os-release`, fills `package_tool` via `SelectPackageManager`
  - `static std::vector<PackageInfo> SystemInfo::GetInstalledPackages()` — lazy function-local static cache; empty vector if tool unknown or query empty/fails

- [ ] **Step 1: Append failing tests**

```cpp
const DistroInfo distro = SystemInfo::GetDistro();
CHECK(!distro.package_tool.empty());   // running on EndeavourOS
CHECK(!distro.pretty_name.empty());

const std::vector<PackageInfo> pkgs = SystemInfo::GetInstalledPackages();
CHECK(!pkgs.empty());
CHECK(pkgs.size() > 100);
for (const auto& p : pkgs) {
  CHECK(!p.name.empty());
  CHECK(!p.version.empty());
}
CHECK(SystemInfo::GetInstalledPackages().size() == pkgs.size());  // cache hit
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build --target system_info_test 2>&1 | tail -3`
Expected: compile error — `GetDistro`/`GetInstalledPackages` not declared

- [ ] **Step 3: Implement both statics**

Commands (single-quoted so the shell does not expand them): `pacman -Q`, `dpkg-query -W -f='${Package}\t${Version}\n'`, `rpm -qa --qf '%{NAME}\t%{VERSION}-%{RELEASE}\n'`. Run via `popen`/`fgets`/`pclose`; split each line at the **first space-or-tab** (`find_first_of(" \t")`) — pacman emits a space, dpkg/rpm emit a tab. Skip lines without a separator. Cache result in a function-local `static const std::vector<PackageInfo>`.

- [ ] **Step 4: Run test to verify it passes**

Run: `ctest --test-dir build --output-on-failure`
Expected: all tests Passed

- [ ] **Step 5: Commit**

```bash
git add include/system_info.hpp src/dashboard/system_info.cpp tests/system_info_test.cpp
git commit -m "feat: installed package reader with distro package query"
```

---

### Task 3: Process list reader

**Files:**
- Modify: `include/system_info.hpp` (add `ProcessInfo`, `ProcStat`, 2 statics)
- Modify: `src/dashboard/system_info.cpp` (implement)
- Modify: `tests/system_info_test.cpp` (append tests)

**Interfaces:**
- Consumes: (none — reads `/proc` directly)
- Produces:
  - `struct tauriel::ProcStat { std::string comm; std::uint64_t utime; std::uint64_t stime; }`
  - `static bool SystemInfo::ParseProcStat(const std::string& line, ProcStat& out)` — comm = between first `(` and last `)`; after the last `)`, discard 11 tokens (fields 3–13, first token is state), then read `utime`, `stime`; returns false if no parens or parse fails
  - `struct tauriel::ProcessInfo { int pid; std::string user; std::string name; double cpu_percent; double mem_percent; }`
  - `static std::vector<ProcessInfo> SystemInfo::GetProcesses()` — sorted by `cpu_percent` desc, capped at 200, **first call returns all-zero `cpu_percent`** (delta baseline primed, same pattern as `GetCpuUsage`)

- [ ] **Step 1: Append failing tests**

```cpp
ProcStat ps{};
CHECK(SystemInfo::ParseProcStat(
    "1234 (web content) S 1 1 1 0 -1 4194304 100 0 0 0 10 20 0 0 20 0 "
    "1 0 1 1000000 500 0 0 0 0 0 0 0 0 0 0 0 0 0",
    ps));
CHECK(ps.comm == "web content");
CHECK(ps.utime == 10);
CHECK(ps.stime == 20);
CHECK(!SystemInfo::ParseProcStat("garbage", ps));

std::vector<ProcessInfo> first = SystemInfo::GetProcesses();
CHECK(!first.empty());
for (const auto& p : first) CHECK(p.cpu_percent == 0.0);   // baseline, not since-boot fake
std::set<int> pids;
for (const auto& p : first) {
  CHECK(pids.insert(p.pid).second);                        // unique
  CHECK(!p.name.empty());
  CHECK(p.mem_percent >= 0.0 && p.mem_percent <= 100.0);
}
CHECK(pids.count(static_cast<int>(getpid())) == 1);        // self present
CHECK(first.size() <= 200);

usleep(150000);
std::vector<ProcessInfo> second = SystemInfo::GetProcesses();
CHECK(!second.empty());
for (const auto& p : second) CHECK(p.cpu_percent >= 0.0);  // deltas valid, never negative
```

(`#include <set>`, `<unistd.h>` as needed.)

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build --target system_info_test 2>&1 | tail -3`
Expected: compile error — `ParseProcStat`/`GetProcesses` not declared

- [ ] **Step 3: Implement the three statics**

- `ParseProcStat` per the signature above (use `rfind(')')`, `find('(')`).
- `GetProcesses`: iterate `opendir("/proc")` numeric dirs; pid from dir name; `ParseProcStat` on `/proc/<pid>/stat`; `Uid:` line from `/proc/<pid>/status` → `getpwuid` (fallback: uid digits as string); second field of `/proc/<pid>/statm` (resident pages) × `sysconf(_SC_PAGESIZE)` / MemTotal (read from `/proc/meminfo`) × 100 → `mem_percent`.
- CPU%: function-local `static std::unordered_map<int, std::pair<std::uint64_t, std::chrono::steady_clock::time_point>>` of prev (utime+stime, time); `cpu_percent = delta_ticks / sysconf(_SC_CLK_TCK) / elapsed_seconds * 100`; missing entry or `elapsed <= 0` → `0.0` and prime. Clamp negative delta to `0.0` (pid reuse).
- `std::sort` desc by `cpu_percent`, `resize(200)` (constant `kProcessLimit` in anonymous namespace).

- [ ] **Step 4: Run test to verify it passes**

Run: `ctest --test-dir build --output-on-failure`
Expected: all tests Passed

- [ ] **Step 5: Commit**

```bash
git add include/system_info.hpp src/dashboard/system_info.cpp tests/system_info_test.cpp
git commit -m "feat: process list reader with per-pid cpu delta"
```

---

### Task 4: Installed Packages card + UI probe

**Files:**
- Modify: `src/dashboard/dashboard.cpp` (members, `BuildAppsRow`, constructor)
- Create: `tests/dashboard_probe.cpp`
- Modify: `CMakeLists.txt` (probe target)

**Interfaces:**
- Consumes: `SystemInfo::GetInstalledPackages()`, `SystemInfo::GetDistro()` (Task 2)
- Produces:
  - `QGridLayout* Dashboard::BuildAppsRow()` — creates the row; Task 5 adds column 1
  - `objectName`s (probe + QSS depend on these): `pkgTable`, `pkgFilter`
  - Probe binary `dashboard_probe [optional_png_path]` — exit 0 = pass

- [ ] **Step 1: Add includes, members, and `BuildAppsRow()`**

New members: `QTableWidget* pkg_table_ = nullptr;`, `QLineEdit* pkg_filter_ = nullptr;`, `std::vector<PackageInfo> packages_;`. New includes: `<QHeaderView>`, `<QLineEdit>`, `<QTableWidget>`.

`BuildAppsRow()` creates the grid (horizontal/vertical spacing 14, `setColumnStretch(0, 1)` and `(1, 1)`), then the packages card:

- `MakeCard("Installed Packages", "…", this)`
- `QLineEdit` `pkgFilter`, placeholder `filter packages…`
- `QTableWidget` `pkgTable`, 2 columns (`Name`, `Version`), `verticalHeader()->setVisible(false)`, `setAlternatingRowColors(true)`, not editable, `horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch)`, `setSectionResizeMode(1, QHeaderView::ResizeToContents)`
- Fill: `packages_ = SystemInfo::GetInstalledPackages();` then `FillPackageTable(QString())`; subtitle → `QStringLiteral("%1 packages · %2 · %3").arg(packages_.size()).arg(distro.pretty_name, distro.package_tool)`, or `no package data` when empty
- `connect(pkg_filter_, &QLineEdit::textChanged, this, …)` → `FillPackageTable(text)`
- Private helper `void FillPackageTable(const QString& filter)`: `setRowCount(0)`, loop `packages_`, skip when filter non-empty and neither name nor version `contains(filter, Qt::CaseInsensitive)`, `setItem` both columns with `QString::fromStdString`
- Constructor: `root->addLayout(BuildAppsRow());` after `BuildBottomRow();`

- [ ] **Step 2: Write the probe**

`tests/dashboard_probe.cpp`: `QApplication`, `CreateDashboard()`, `resize(1180, 1180)`, `show()`, `processEvents()`. Same `CHECK` macro style as the unit test (print + return 1). Assert:

```cpp
auto* pkg = dash->findChild<QTableWidget*>("pkgTable");
CHECK(pkg != nullptr);
CHECK(pkg->columnCount() == 2);
CHECK(pkg->rowCount() > 0);
auto* filter = dash->findChild<QLineEdit*>("pkgFilter");
CHECK(filter != nullptr);
filter->setText("zzz_no_such_package_zzz");
CHECK(pkg->rowCount() == 0);
filter->setText("");
CHECK(pkg->rowCount() > 0);
if (argc > 1) dash->grab().save(QString::fromLocal8Bit(argv[1]));
```

- [ ] **Step 3: Add probe target to `CMakeLists.txt`**

```cmake
add_executable(dashboard_probe tests/dashboard_probe.cpp src/dashboard/dashboard.cpp src/dashboard/chart.cpp src/dashboard/system_info.cpp resources/theme.qrc)
target_include_directories(dashboard_probe PRIVATE include)
target_link_libraries(dashboard_probe PRIVATE Qt6::Widgets)
```

- [ ] **Step 4: Build and run probe to verify it fails first, then passes**

Run: `cmake --build build -j$(nproc) 2>&1 | tail -3` (expect compile error at Step 1/2 if not yet written — that is the red), then after everything is in place:
Run: `QT_QPA_PLATFORM=offscreen ./build/dashboard_probe /tmp/opencode/apps-row.png`
Expected: exit 0 (silent). Non-zero prints `FAIL …` lines.

- [ ] **Step 5: Commit**

```bash
git add src/dashboard/dashboard.cpp tests/dashboard_probe.cpp CMakeLists.txt
git commit -m "feat: installed packages card with filter"
```

---

### Task 5: Running Processes card + wiring + window size

**Files:**
- Modify: `src/dashboard/dashboard.cpp` (members, `BuildAppsRow` column 1, `RefreshProcesses`, constructor)
- Modify: `tests/dashboard_probe.cpp` (append asserts)

**Interfaces:**
- Consumes: `SystemInfo::GetProcesses()` (Task 3); `BuildAppsRow()` column 0 already in place (Task 4)
- Produces: `objectName` `procTable`; `void Dashboard::RefreshProcesses()` called from `Refresh()`

- [ ] **Step 1: Add processes card to `BuildAppsRow()` column 1**

- `MakeCard("Running Processes", "live", this)`
- `QTableWidget` `procTable`, 5 columns (`PID`, `USER`, `CPU%`, `MEM%`, `NAME`), same base config as `pkgTable`
- Column resize: 0–3 `ResizeToContents`, 4 `Stretch`
- New member `QTableWidget* proc_table_ = nullptr;`

- [ ] **Step 2: Implement `RefreshProcesses()` and wire it**

Called first inside `Refresh()`. Full rebuild each tick (chosen over in-place update — 200 rows × 5 cells is trivial for a 1 s timer; noted here as the deliberate simplification): `setRowCount(0)`, then per `ProcessInfo`: PID `QString::number(p.pid)`, CPU% and MEM% `QString::number(x, 'f', 1)`, name/user `fromStdString`. Comment the choice: `// Full rebuild: 200 rows is cheap at 1 Hz; revisit if profiling says otherwise.`

- [ ] **Step 3: Bump default window height**

In the constructor: `resize(1180, 860)` → `resize(1180, 1180)`. Leave `setMinimumSize(960, 700)` unchanged.

- [ ] **Step 4: Append probe asserts**

After the Task 4 block:

```cpp
auto* proc = dash->findChild<QTableWidget*>("procTable");
CHECK(proc != nullptr);
CHECK(proc->columnCount() == 5);
CHECK(proc->rowCount() > 0);
CHECK(proc->rowCount() <= 200);
```

- [ ] **Step 5: Build and run full verification**

Run: `cmake --build build -j$(nproc) 2>&1 | tail -1 && QT_QPA_PLATFORM=offscreen ./build/dashboard_probe /tmp/opencode/apps-row.png && QT_QPA_PLATFORM=offscreen timeout 3 ./build/tauriel; echo exit=$?`
Expected: probe exit 0; app `exit=124`

- [ ] **Step 6: Commit**

```bash
git add src/dashboard/dashboard.cpp tests/dashboard_probe.cpp
git commit -m "feat: running processes card, btop-style"
```

---

### Task 6: QSS styling for tables and filter

**Files:**
- Modify: `resources/theme.qss` (append)

**Interfaces:**
- Consumes: objectNames `pkgTable`, `procTable`, `pkgFilter` (Tasks 4–5)
- Produces: (visual only — no code interfaces)

- [ ] **Step 1: Append styles**

```css
QTableWidget {
  background: #131313;
  color: #ededed;
  border: 1px solid #262626;
  gridline-color: #1f1f1f;
  alternate-background-color: #171717;
  font-size: 11px;
}
QTableWidget::item { padding: 3px 6px; }
QHeaderView::section {
  background: #0b0b0b;
  color: #7a7a7a;
  border: none;
  border-bottom: 1px solid #262626;
  padding: 5px 6px;
  font-size: 10px;
  font-weight: 600;
}
QLineEdit {
  background: #0b0b0b;
  border: 1px solid #262626;
  border-radius: 4px;
  color: #ededed;
  padding: 5px 8px;
  font-size: 11px;
}
QLineEdit:focus { border-color: #5f5f5f; }
QScrollBar:vertical { background: #131313; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #333333; border-radius: 4px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: #131313; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: #333333; border-radius: 4px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
```

- [ ] **Step 2: Rebuild and eyeball the screenshot**

Run: `cmake --build build -j$(nproc) 2>&1 | tail -1 && QT_QPA_PLATFORM=offscreen ./build/dashboard_probe /tmp/opencode/apps-row.png`
Expected: exit 0; open `/tmp/opencode/apps-row.png` and confirm tables match the card rhythm (16/14 margins, borders, monochrome, readable headers)

- [ ] **Step 3: Commit**

```bash
git add resources/theme.qss
git commit -m "style: table and filter styling for apps section"
```

---

### Task 7: Full verification sweep

**Files:**
- (no changes expected — fixes only if something fails)

**Interfaces:**
- Consumes: everything from Tasks 0–6

- [ ] **Step 1: GCC strict build + tests**

Run: `cmake --build build -j$(nproc) 2>&1 | grep -E "warning|error"; ctest --test-dir build --output-on-failure`
Expected: no warnings/errors; all tests Passed

- [ ] **Step 2: Clang strict build**

Run: `cmake --build build-clang -j$(nproc) 2>&1 | grep -E "warning|error"`
Expected: no output (clean)

- [ ] **Step 3: clang-tidy on src/**

Run: `clang-tidy -p build src/dashboard/dashboard.cpp src/dashboard/chart.cpp src/dashboard/system_info.cpp src/main.cpp 2>&1 | grep -E "warning:|error:" | grep -v build-clang | sort -u`
Expected: no output

- [ ] **Step 4: Probe + app run**

Run: `QT_QPA_PLATFORM=offscreen ./build/dashboard_probe /tmp/opencode/apps-row.png && QT_QPA_PLATFORM=offscreen timeout 3 ./build/tauriel; echo exit=$?`
Expected: probe exit 0; app `exit=124`

- [ ] **Step 5: Fix anything that failed, re-run the failing step, commit fixes if any**

```bash
git add -A
git commit -m "fix: issues found in apps section verification"
```

(Skip commit if nothing changed.)

- [ ] **Step 6: Final status**

Run: `git log --oneline -8 && git status --short`
Expected: 7 feature commits above baseline; clean tree
