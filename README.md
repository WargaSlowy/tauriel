
![banner](.github/banner.png)
![apps_section_window](.github/apps_section_window.png)

A black and white Linux system monitor dashboard with four pages in the header:

- **Dashboard**: CPU, memory, storage, and network activity across all interfaces (selector, per-interface 1-hour history, speed, totals, IP, state, default-route status) with a core heatmap, refreshed every 5 seconds.
- **Apps**: installed packages with uninstall, a process list, and a Startup Apps card to toggle, edit, or delete entries.
- **Storage**: mounted filesystems with live read/write throughput, a largest-directories scanner, and disk info with SMART health, SSD wear percentage, CRC error count, HDD rotation rate, and optional NAND type via `ssd-flash-id`.
- **Settings**: UI language (English, Bahasa Indonesia, Arabic, French, Dutch, Spanish) and an About card.

## Dependencies

CMake 3.16+, a C++20 compiler (GCC or Clang), Qt 6 Widgets, pkg-config, and libsystemd headers.

On Arch:

```bash
sudo pacman -S cmake qt6-base systemd-libs pkgconf
```

On Debian/Ubuntu:

```bash
sudo apt install cmake qt6-base-dev pkg-config libsystemd-dev
```

## Build and run

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/tauriel
```

## Tests

```bash
ctest --test-dir build --output-on-failure
```

Runs the unit tests plus an offscreen UI probe covering every page.