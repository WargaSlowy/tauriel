
![banner](.github/banner.png)
![apps_section_window](.github/apps_section_window.png)

A black and white Linux system monitor dashboard with five pages in the header:

- **Dashboard**: CPU, memory, storage, network, and GPU activity across all interfaces (selector, per-interface 1-hour history, speed, totals, IP, state, default-route status) with core and GPU heatmaps, refreshed every 5 seconds. GPU monitoring supports NVIDIA via NVML, AMD via sysfs, and Intel via clock fallback. A Power card to the right of Resources has Battery and DC IN sub-sections backed by read-only `/sys/class/power_supply`. Battery shows charge/status and electrical metrics (W, V, A, Wh, and remaining time) only when reported or directly derivable from reported values (for example power from measured voltage and current); unavailable fields are omitted from the metric row rather than repeated as `n/a`, and are never synthesized as zeros. DC IN shows online state and electrical metrics only when the adapter driver exposes them; online-only adapters show `n/a` with no fabricated zeros, and offline USB source-role readings are ignored. Desktop/AC-only systems clearly show `No battery detected` instead of fake 0% values.
- **Apps**: installed packages with uninstall, a process list, and a Startup Apps card to toggle, edit, or delete entries.
- **Storage**: mounted filesystems with live read/write throughput, a largest-directories scanner, and disk info with SMART health, SSD wear percentage, CRC error count, HDD rotation rate, and optional NAND type via `ssd-flash-id`.
- **Cleaner**: scans user-only locations (application caches, Trash, and an optional custom folder) with a category filter, select all, and per-item checkboxes. Custom folders support duplicates, old files, and old folders modes with an age threshold. Review & Clean lists files and total size before deletion and lets you choose which duplicate copy to keep. It refuses protected system paths and the home folder itself, does not follow symlinks or cross filesystems, revalidates targets before cleanup, and logs to `~/.local/state/tauriel/cleaner.log`.
- **Settings**: UI language (English, Bahasa Indonesia, Arabic, French, Dutch, Spanish) and an About card.

## Dependencies

CMake 3.16+, a C++20 compiler (GCC or Clang), Qt 6 Widgets, pkg-config, libsystemd headers, and GTest for the test suite (optional when `TAURIEL_BUILD_TESTS=OFF`).

On Arch:

```bash
sudo pacman -S cmake qt6-base systemd-libs pkgconf gtest
```

On Debian/Ubuntu:

```bash
sudo apt install cmake qt6-base-dev pkg-config libsystemd-dev libgtest-dev
```

## Build and run

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/tauriel
```

## Tests

Tests require GTest. For an app-only build without GTest, configure with `-DTAURIEL_BUILD_TESTS=OFF`, for example `cmake -B build -DCMAKE_BUILD_TYPE=Release -DTAURIEL_BUILD_TESTS=OFF`.

```bash
ctest --test-dir build --output-on-failure
```

Runs the unit tests plus an offscreen UI probe covering every page.