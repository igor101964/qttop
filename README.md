# QttTop — Performance Monitoring Tool

**QttTop** is a lightweight, real-time system performance monitor built with Qt6.  
Runs on Linux x86_64 and ARM (Raspberry Pi). Features dark and light themes, per-core CPU graphs,  
memory breakdown, disk and network oscilloscopes, GPU monitoring, and a full process table  
with sorting and scrolling.

> Art2Dec SoftLab, 2026 · Igor Lukyanov · MIT License

---

## Screenshots

### Ubuntu — Dark / Light

| Dark | Light |
|------|-------|
| ![Ubuntu Dark](screenshots/qtop-ubuntu-dark.png) | ![Ubuntu Light](screenshots/qtop-ubuntu-light.png) |

### Raspberry Pi 4 — Dark / Light

| Dark | Light |
|------|-------|
| ![RPI Dark](screenshots/qtop-rpi-dark.png) | ![RPI Light](screenshots/qtop-rpi-light.png) |

---

## Features

- **CPU** — per-core histogram bars + 60-second history oscilloscope with gradient fill  
- **Memory** — color-coded RAM bar (Used / Buffers / Cache / Free) + Swap bar with live stats  
- **Hardware bar** — CPU model & thread count, RAM size, Disk name & size, Network interface, GPU model  
- **GPU** — live load graph; auto-detects NVIDIA (nvidia-smi), AMD (sysfs), Intel (gt_freq), Raspberry Pi VideoCore (vcgencmd)  
- **Disk / Network** — dual oscilloscopes with gradient fill, read/write and rx/tx speeds  
- **Process table** — all processes with scroll (mouse wheel), click-to-sort on any column:  
  `PID · USER · PRI/NI · NAME · CPU% · MEM% · VIRT · RD/s · WR/s · FD · S · START`  
- **Top 15 / All** — toggle between top 15 and full process list  
- **Dark / Light theme** — switch on the fly, all widgets update instantly  
- **Pause** — freeze display without stopping data collection  
- **Refresh rate** — 1s / 2s selectable  
- **About** — version dialog styled to match current theme  

---

## Requirements

- Linux (x86_64 or aarch64 / ARM)  
- Qt 6.x (Qt 5.x fallback supported)  
- g++ with C++17 support  
- `pciutils` (for GPU detection via lspci)  
- Raspberry Pi: `vcgencmd` (included in Raspberry Pi OS)  

---

## Pre-built Binaries

Ready-to-run binaries are available in the repository root:

| Platform | Binary |
|----------|--------|
| Linux x86_64 (Ubuntu, Debian) | `qttop_linux_x86_64` |
| Linux aarch64 (Raspberry Pi 4/5) | `qtop_linux_aarch64` |

```bash
# Download and run (x86_64)
chmod +x qttop_linux_x86_64
./qttop_linux_x86_64

# Raspberry Pi
chmod +x qtop_linux_aarch64
./qtop_linux_aarch64
```

---

## Build from Source

### Ubuntu / Debian (x86_64)

**1. Install dependencies:**
```bash
./install_deps.sh
```

Or manually:
```bash
sudo apt-get install build-essential g++ pkg-config pciutils \
    qt6-base-dev libqt6widgets6 libqt6core6 libqt6gui6 \
    libgl1-mesa-dev
```

**2. Build:**
```bash
./build.sh
```

Or manually:
```bash
g++ -std=c++17 -O2 -Wall \
    $(pkg-config --cflags Qt6Widgets Qt6Core Qt6Gui) \
    qttop.cpp \
    $(pkg-config --libs Qt6Widgets Qt6Core Qt6Gui) -lm \
    -o qttop
```

**3. Run:**
```bash
./qttop
```

---

### Raspberry Pi 4 / 5 (aarch64, Raspberry Pi OS Bookworm)

**1. Install dependencies:**
```bash
./install_deps.sh
```

The script auto-detects ARM and installs additional XCB packages required by Qt6 on Raspberry Pi.

**2. Build:**
```bash
./build.sh
```

The build script automatically applies `-march=armv8-a -O2` optimizations for aarch64.

**3. Run:**
```bash
./qttop
```

**Raspberry Pi notes:**

To suppress Qt platform plugin warnings, add to `~/.bashrc`:
```bash
export QT_QPA_PLATFORM=xcb
```

To fix runtime directory permissions warning:
```bash
chmod 700 /run/user/$(id -u)
```

Apply changes:
```bash
source ~/.bashrc
```

---

## Controls

| Action | Result |
|--------|--------|
| **Pause** button | Freeze / resume display |
| **1s / 2s** buttons | Set refresh interval |
| **Sort CPU** button | Sort process table by CPU usage |
| **Sort MEM** button | Sort process table by memory usage |
| Click column header | Sort by that column (PID, USER, VIRT, RD/s, WR/s, FD, START...) |
| **Top 15 / All** button | Toggle between top 15 and all processes |
| Mouse wheel on process table | Scroll through process list |
| **☀ Light / 🌙 Dark** button | Switch theme |
| **About** button | Show version info |

---

## GPU Detection

QttTop auto-detects GPU and selects the appropriate data source:

| GPU | Method |
|-----|--------|
| NVIDIA | `nvidia-smi --query-gpu=utilization.gpu` |
| AMD | `/sys/class/drm/cardN/device/gpu_busy_percent` |
| Intel | `/sys/class/drm/cardN/gt_cur_freq_mhz` as % of max |
| Raspberry Pi VideoCore | `vcgencmd measure_clock v3d` as % of max clock |

If no GPU is detected the GPU section displays N/A and no graph is shown.

---

## Project Structure

```
qttop/
├── qttop.cpp               # Single-file source
├── build.sh                # Build script (auto-detects platform)
├── install_deps.sh         # Dependency installer (Debian/Ubuntu/RPI)
├── LICENSE                 # MIT License
├── qttop_linux_x86_64      # Pre-built binary — Linux x86_64
├── qtop_linux_aarch64      # Pre-built binary — Linux aarch64 (Raspberry Pi)
└── screenshots/
    ├── qtop-ubuntu-dark.png
    ├── qtop-ubuntu-light.png
    ├── qtop-rpi-dark.png
    └── qtop-rpi-light.png
```

---

## Compatibility

| OS | Architecture | Status |
|----|-------------|--------|
| Ubuntu 22.04 / 24.04 | x86_64 | ✅ Tested |
| Debian 12 (Bookworm) | x86_64 | ✅ Tested |
| Raspberry Pi OS Bookworm | aarch64 | ✅ Tested |

---

## License

MIT License — Copyright (c) 2026 Igor Lukyanov, Art2Dec SoftLab

See [LICENSE](LICENSE) for full text.
