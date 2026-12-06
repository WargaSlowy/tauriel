
![banner](.github/banner.png)
![dashboard_screen_vm](.github/dashboard_screen_vm.png)

Linux system monitor dashboard in a monochrome black/white UI. Two pages, switched from the header nav:

- **Dashboard** — system activity, resources, core heatmap, memory, storage, and network I/O, refreshed every second.
- **Apps** — every installed package (distro auto-detected from `/etc/os-release`) and a btop-style live process list (PID, user, CPU%, memory%, name).

More optimizer tools are planned later.

## Dependencies

- CMake 3.16 or newer
- A C++20 compiler (GCC or Clang)
- Qt 6 with the Widgets module

On Arch-based distros:

```bash
sudo pacman -S cmake qt6-base
```

On Debian/Ubuntu:

```bash
sudo apt install cmake qt6-base-dev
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
dashboard, checks both pages, and switches between them.
