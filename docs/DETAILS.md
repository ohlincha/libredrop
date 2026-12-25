# LibreDrop: details

The [manual](MANUAL.md) explains how to measure; this page holds the rest: camera, simulator, project folder, commands.

## Live camera

Choose the camera (or the **Simulator**) in the menu at the top left; files open without one.
*File ▸ Measure with the camera…* (Ctrl+M, or **Measure…** beside Analyse) opens the live view: the camera with
the surface, each drop's outline and its angle found in every shown frame, so the stage, focus and light can be
set before a drop goes on. Fill in sample, side, direction, liquid and volume; press **Record** (Ctrl+R) as the drop
touches (the video always starts 2 s earlier, so the contact is in it even if you press late) and **Stop** when it has settled or soaked
in, or set a duration. The video (the camera's own JPEG frames with their capture times, not re-encoded) and its
`.json` go into the open project's `recordings/` (or a chosen folder), are filed under the sample, and are opened
and analysed.

- The goniometer camera gets Ossila's settings (exposure 3.9 ms, gain 0, gamma 72, …); change the exposure if the
  image is too dark. The window warns about a black image (backlight off, lens cap on).
- Sizes and rates as the camera offers them. The goniometer camera says 120 fps at 640×480 but delivers about 99;
  the true frame times are recorded, so analysis is not affected.
- Linux: V4L2, with the camera's settings set by LibreDrop. Windows (DirectShow) and macOS (AVFoundation): through
  the bundled ffmpeg; Motion-JPEG is copied unchanged on Windows, re-encoded on macOS. The camera keeps its own
  settings there (Windows: *Camera settings…* opens the driver's dialog). Not yet tried with the goniometer camera
  on Windows or macOS.
- `LibreDropCLI cameras` lists cameras, sizes and settings; `LibreDropCLI record OUT.mkv --size 640x480 --seconds 10
  --sample sheet-A --liquid DMC` records without the window.

## Simulator

Without the instrument, or to see what the analysis does with a known answer: choose **Simulator** at the top left;
the Measure window then has its scenarios, drawn frame by frame with Young–Laplace drop shapes: a needle brings a hanging drop down,
it touches, spreads, soaks in (volume falling as √t with the contact line pinned) and disappears.

| Scenario | Substrate |
|---|---|
| `glass` | reflecting slide: the drop's mirror image below the surface |
| `separator` | flat opaque sheet; the drop soaks in |
| `wavy-paper` | tilted, wavy sheet with fibres along its edge |
| `curled-postit` | curled sheet with a raised ridge, a step, a lifted edge, fibres, swelling under the wet drop |
| `hydrophobic` | flat film, water beads up (~135°) |

`LibreDropCLI simulate SCENARIO -o out.mkv [--seconds S] [--fps F]` writes a recording with its true values
(`out_truth.csv`: angle, base, height, volume, contact points per frame); analyse it and compare. The tests do
this for every scenario (tests/test_simulate.cpp). Drawing a 1080p frame takes about 0.2 s, so the simulated live
view may run slower than real time on a busy machine (its recorded times are the simulation's); the half-size mode (960×540) keeps up with 30 fps.

## Projects (library)

*Project ▸ New project…* makes a folder for a study: `project.json` (samples, recordings, liquids with literature
sources, evaporation references per liquid and date, calibrations), `recordings/`, `results/` (cached) and
`conditions.csv` (room temperature and humidity from a TEMPer/TEMPerHUM USB sensor, if attached; names and offsets
from USB Thermo Logger). The Library panel lists samples and recordings; *Add…* files recordings by the capture
tool's `.json`; opening a recording sets its liquid, scale and that day's evaporation correction; *Compare* averages
the selected samples. *Project ▸ Liquids…* and *Calibration…* edit the tables (scale from the needle's measured
diameter). One user at a time; copy the folder to back it up or share it.

## Commands

Recording from a terminal (the older capture script): `libredrop-capture --video 20 --size 640x480 --fps 120 --sample sheet-A --side front
--direction MD --liquid DMC --volume 2` (installed with the .deb; needs python3-opencv, ffmpeg, v4l-utils).

S is proportional to the image scale: compare samples measured at the same scale.

Command line: `LibreDropCLI video FILE --scale 94.23 --at 0.1,1,10 --evaporation 0.018` prints the same values;
`LibreDropCLI pendant FILE --scale … --bottom ROW --from T0 --to T1` gives the surface tension from the hanging drop
before contact (only reliable for large drops and a verified scale).
