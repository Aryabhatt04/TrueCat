# TrueCat

**TrueCat** is a tiny, ultra-lightweight desktop widget for **Windows** and **macOS** that displays an animated running panther/cat whose speed reflects how hard your computer is working.

---

## Download & Run (No Coding Required)

If you just want to use TrueCat on your Windows 10 or 11 laptop/PC:

1. Open the [**Releases**](https://github.com/Aryabhatt04/TrueCat/releases) page on the right side of this GitHub repo.
2. Download **`TrueCat.exe`** from the latest release.
3. Save it anywhere you like (for example, in a `TrueCat` folder in `Documents`) and **double-click `TrueCat.exe`** to start it.
   > **Note about Windows SmartScreen:** Because TrueCat is an independent open-source app without a paid code-signing certificate, Windows may show *"Windows protected your PC"* the first time you run it. Click **More info → Run anyway** to launch it.
4. **Tip — One-Click Start Menu Toggle:** Right-click `TrueCat.exe` → **Pin to Start**. Whenever TrueCat is closed, clicking it in the Start Menu opens it; whenever it's running, clicking it again closes it cleanly.

---

## Controls & Options

- **Move the cat:** **Double left-click** the cat and drag it anywhere on your screen.
- **Open options:** **Right-click** the cat (or click the TrueCat icon in your System Tray / Menu Bar) to open the **TrueCat Options** panel. It stays open while you try different settings and automatically closes after **10 seconds of inactivity** or when you **click outside**:
  - **Metric:** Switch between **CPU Usage**, **GPU Usage**, or **Fan Speed / Temperature** *(uses thermal sensors if fan RPM isn't exposed)*.
  - **Size:** **Small**, **Medium**, or **Large**.
  - **Colour:** **White**, **Black**, **Orange**, or **Cyan**.
  - **Auto Top-Right Position:** Snaps the cat back from a custom dragged location to the automatic top-right spot.
  - **Click to Minimize Full-Screen:** Optional toggle—when enabled, single-clicking the cat minimizes/drops out of the active full-screen app.
  - **Exit TrueCat:** Closes the widget.
- **Saved Settings:** All preferences and your dragged position are automatically saved in `TrueCat.ini` (Windows, next to `TrueCat.exe`) or `NSUserDefaults` (macOS).

---

## How TrueCat Works

TrueCat is built in **pure C++17 and the Win32 API** with **zero external libraries or runtime frameworks** (no Electron, Qt, SDL, or GDI+):

1. **System Load Sampling (`src/platform/windows/metrics.cpp` & `src/platform/macos/metrics.mm`)**
   - **CPU Usage:** Polls `GetSystemTimes` (Windows) or Mach `host_processor_info` (macOS) every 500 ms with minimal overhead.
   - **GPU Usage:** On Windows, lazy-loads `pdh.dll` *only when GPU mode is selected* and sums `\GPU Engine(*)\Utilization Percentage` via `PdhGetFormattedCounterArrayW`. On macOS, reads `IOAccelerator` `PerformanceStatistics` via `IOKit`.
   - **Fan Speed / Temperature:** Queries `\Thermal Zone Information(*)\Temperature` via PDH on Windows (mapping 40°C–90°C to 0–100%) or `NSProcessInfo.thermalState` on macOS when fan RPM isn't exposed directly.

2. **Load-Driven Animation (`src/core/animator.cpp`)**
   - Smooths sudden CPU/GPU spikes so the animation doesn't jitter.
   - Scales the running speed between **6 FPS** (low usage) and **24 FPS** (100% usage).
   - When load drops below **2%** (idle or fan off), the cat pauses on its resting pose (Frame 0).

3. **Zero-Overhead Rendering (`src/core/cat_sprite.h` & `src/platform/windows/main.cpp`)**
   - All **8 animation frames** are pre-baked directly into C++ as premultiplied ARGB pixel arrays—meaning **0 ms image decoding** at startup and no external PNG files required.
   - Draws using `UpdateLayeredWindow` with a reusable `CreateDIBSection` buffer for crisp per-pixel transparency and minimal RAM usage.

4. **Window-Aware Positioning (`src/platform/windows/main.cpp`)**
   - In **Auto Top-Right** mode, TrueCat scans visible top-level windows using `EnumWindows` and `dwmapi.dll` (`DWMWA_CLOAKED` to ignore hidden Windows background frames, and `DWMWA_CAPTION_BUTTON_BOUNDS` to measure the Minimize / Maximize / Close buttons).
   - When a window covers the top-right corner, TrueCat shifts left to sit beside the titlebar buttons; when all windows are closed or in full-screen, it sits in the top-right corner.
   - Periodically re-asserts `HWND_TOPMOST` so it stays visible over the desktop, maximized apps, and **Borderless Windowed** games. *(Note: **Exclusive Fullscreen** games bypass Windows desktop composition, so standard overlays cannot draw over them—switching a game to Borderless Windowed keeps TrueCat visible.)*

---

## Building from Source (For Developers)

### Option 1: Standalone `.exe` with MinGW (`g++`)
```powershell
windres -I . src/platform/windows/resource.rc -O coff -o resource.res
g++ -std=c++17 -D_WIN32_WINNT=0x0600 -Os -s -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wl,--gc-sections -static -static-libgcc -Wall -Wextra -mwindows -Isrc src/core/animator.cpp src/platform/windows/metrics.cpp src/platform/windows/main.cpp resource.res -luser32 -lgdi32 -lshell32 -o TrueCat.exe
```

### Option 2: With CMake (Windows & macOS)
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Option 3: macOS `.app` & `.dmg` (on a Mac)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
hdiutil create -volname "TrueCat" -srcfolder build/TrueCat.app -ov -format UDZO TrueCat.dmg
```
*(Or push to GitHub—the included GitHub Actions workflow automatically builds both `TrueCat.exe` and `TrueCat.dmg`.)*

### Customizing the Sprite or Icon
- `tools/bake_sprite.ps1` — Slices an 8-frame horizontal PNG sprite strip, strips a solid white background via flood-fill, crops empty vertical padding, and generates `src/core/cat_sprite.h`.
- `tools/make_icon.ps1` — Converts an image into the multi-size rounded `assets/TrueCat.ico` embedded by `resource.rc`.

---

## Project Structure

- `src/core/` — Cross-platform animation controller and pre-baked sprite frames.
- `src/platform/windows/` — Windows metrics, layered overlay window, tray icon, icon resource, and DWM window-aware positioning.
- `src/platform/macos/` — macOS metrics (`host_processor_info`, `IOAccelerator`, thermal state), floating Cocoa overlay window, and menu bar item.
- `assets/` — Application icon (`TrueCat.ico`).
- `tools/` — PowerShell asset-baking scripts.
- `.github/workflows/` — CI workflow to build Windows `.exe` and macOS `.dmg` packages.

## License

[MIT](LICENSE)
