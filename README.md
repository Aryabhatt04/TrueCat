# TrueCat

A tiny, ultra-lightweight C++ desktop widget that displays an animated running panther/cat whose speed reflects your system's compute usage.

## Features
- **Compute-Driven Animation:** Speeds up with **CPU Usage** or **GPU Usage** (lazy-loaded), and rests when idle.
- **Smart Auto Top-Right:** Sits in the top-right corner and shifts beside window Minimize / Maximize / Close buttons when an app is open.
- **Double-Click to Drag:** Double left-click the cat to drag and pin it anywhere on screen.
- **Right-Click Options:** Customize **Metric** (CPU / GPU / Fan), **Size** (Small / Medium / Large), **Colour** (White / Black / Orange / Cyan), or snap back to **Auto Top-Right**.
- **One-Click Toggle:** Pin `TrueCat.exe` to your Start Menu—clicking it when running closes it cleanly.
- **Ultra-Lightweight:** Pure Win32 + C++17, zero external DLLs, ~2–5 MB RAM. Settings are saved in `TrueCat.ini`.

## Building (Windows)

### Standalone `.exe` with MinGW (`g++`)
```powershell
windres src/platform/windows/resource.rc -O coff -o resource.res
g++ -std=c++17 -D_WIN32_WINNT=0x0600 -Os -s -static -static-libgcc -static-libstdc++ -Wall -Wextra -mwindows -Isrc src/core/animator.cpp src/platform/windows/metrics.cpp src/platform/windows/main.cpp resource.res -luser32 -lgdi32 -lshell32 -o TrueCat.exe
```

### With CMake
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

## Notes
- **Games:** Stays visible over Borderless Windowed games; Exclusive Fullscreen games bypass standard Windows overlays.
- **Fan Speed:** Only active if exposed by Windows; otherwise the cat stays resting.

## Project Structure
- `src/core/` — Cross-platform animation logic and pre-baked sprite frames.
- `src/platform/windows/` — Windows metrics (`GetSystemTimes`, lazy PDH GPU counter), layered overlay window, tray icon, and DWM window-aware positioning.
- `tools/bake_sprite.ps1` — Script to bake a horizontal PNG sprite strip into `src/core/cat_sprite.h`.
