# <img src="docs/icon.png" width="48" align="center"> LibreDrop

Open software for contact angles and drop shapes, from pictures and videos seen from the side. Made for samples that soak: battery
separators, paper, films.

![LibreDrop: a drop of water spreading on glass (the built-in example)](docs/manual-main.png)

## Install

**[Download the latest release](https://github.com/ohlincha/libredrop/releases/latest)**

| System | File |
|---|---|
| Windows 10, 11 | the `.exe` installer |
| macOS (Intel and Apple Silicon) | the `.dmg` |
| Debian 13, Ubuntu 24.04 | the `.deb`, or `sudo apt install libredrop` from the [APT repository](https://ohlincha.github.io/apt) |

No instrument? *Help ▸ Open example* shows a built-in recording, and the **Simulator** at the top left has drops with a known angle.

## Use

1. **Open** a picture or a video, or **Measure…** with the camera. The recording starts 2 s before you press Record, so the moment of
   contact is in it.
2. LibreDrop finds the surface and every drop on it, and follows each drop from its contact with the surface.
3. **Read** the angle (left, right, mean) with its ±, base width, height and volume, against time. When there is no angle, the
   program says why and what to do.
4. **Compare** samples: the mean and standard deviation of the drops you ticked.

The [manual](docs/MANUAL.md) ([PDF](docs/LibreDrop-Manual.pdf)) has it step by step, with pictures. In the program: *Help ▸ Manual* (F1).

### What it measures

| | |
|---|---|
| **Contact angle** | Young–Laplace fit with gravity; also tangent (left and right), circle, ellipse, height–width |
| **Baseline** | found by itself, also on curled or tilted films; or set by hand |
| **Soaking** | angle at fixed times after contact, uptake (sorptivity, in mm/√s), time until the drop is gone |
| **Checks** | light, focus, tilt, needle in the drop, drop at the edge, resolution |
| **± of the angle** | from the baseline, the methods, the two sides and the blur. In drawn drops the true angle lies within twice the ± in 19 of 20 |
| **Temperature, humidity** | from a USB thermometer (TEMPer, TEMPerHUM), shown at the bottom right and saved with each recording |

How each number is worked out: [docs/METHODS.md](docs/METHODS.md).

### From the command line

- `LibreDropCLI video FILE -o table.csv --plot plot.png` analyses without a window; `LibreDropCLI` alone lists the commands.
- `LibreDropCLI --remote help`: everything in the open window, for scripts and [AI assistants](AGENTS.md).

Camera settings, simulator scenarios, the project folder and more commands: [docs/DETAILS.md](docs/DETAILS.md).

## What has been tried

| | Tried | Not yet |
|---|---|---|
| Analysis | drawn drops of 9 to 180°; water on glass, tape and paper | |
| Camera of the Ossila goniometer | Linux | Windows, macOS |
| USB thermometer | Linux | Windows, macOS |

Planned: surface tension from the hanging drop in the window, surface free energy.

## Build

C++17, Qt 6 (Core, Gui, Widgets, Concurrent, Network), Eigen 3.4 or later, CMake 3.21 or later:

```
cmake -S . -B build && cmake --build build && ctest --test-dir build
```

ffmpeg comes with the installers (LGPL and static builds with their licences; sources at ffmpeg.org).

[What is new](CHANGELOG.md) · MIT licence · C. André Ohlin, Umeå University

Not affiliated with any instrument manufacturer; product names only state compatibility.
