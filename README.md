
![banner](.github./banner.png)

Linux system optimizer dashboard. Right now it shows your CPU, memory, and disk usage in one window, refreshed every second. More optimizer tools are planned later.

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
