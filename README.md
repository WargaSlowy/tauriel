
![banner](.github/banner.png)
![apps_section_window](.github/apps_section_window.png)

A Linux system monitor dashboard, all black and white so it fits any desktop. It's split into four pages you can switch from the header:

- **Dashboard**: system activity, resources, core heatmap, memory, storage, and network I/O, refreshed every 5 seconds.
- **Apps**: every package you've got installed (distro auto-detected from `/etc/os-release`) with an uninstall button in the package detail, a btop-style process list (PID, user, CPU%, memory%, name), and a Startup Apps card to toggle, edit, or delete autostart entries.
- **Storage**: all mounted filesystems read from `/proc/mounts` + `statvfs(2)` (works across distros, kernel pseudo filesystems filtered out) with live READ/WRITE throughput per device from `/proc/diskstats`; devices without block stats show `n/a`. A LARGEST DIRECTORIES card scans a folder on demand off the GUI thread and ranks its immediate subfolders by recursive disk usage, with path autocomplete and cancel. A DISK INFO bento card shows drive driver/serial/firmware/standard/features, an NVMe SMART health tile (GOOD/CAUTION/BAD, read through UDisks2 for normal users or direct NVMe ioctl when permitted, otherwise n/a), and nvme/drivetemp hwmon temperatures.
- **Settings**: the UI language (English, Bahasa Indonesia, Arabic, French, Dutch, Spanish) and which disk the I/O numbers are read from, both saved across restarts. Picking a language retranslates the whole interface right away: dashboard, apps, storage, nav, dialogs. An About card at the bottom shows the app version (fed from CMake's `PROJECT_VERSION`), the Qt version and license, and the author credit.

More optimizer tools are coming later.

## Dependencies

- CMake 3.16 or newer
- A C++20 compiler (GCC or Clang)
- Qt 6 with the Widgets module
- pkg-config and the libsystemd headers (for NVMe health via UDisks2)

On Arch-based distros:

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

Runs the assert-based unit tests plus an offscreen UI probe that builds the
dashboard, checks every page, and switches between them.