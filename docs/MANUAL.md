# LibreDrop user manual

LibreDrop measures contact angles and drop shapes from a backlit side view of a drop, as seen by the lab's Ossila
contact angle goniometer. It records the drop from the camera and finds the surface and every drop by itself, in
every frame of the video. It was written for battery separators, where the drop spreads and
soaks in, so it works with videos; single pictures can be opened too.

What you get for each drop: the contact angle (left, right and a fit of the whole outline), base width, height and
volume against time, and for soaking samples the angle at fixed times, the sorptivity (how fast liquid is taken up)
and how long the drop took to soak in. If the picture does not allow an angle, LibreDrop gives none and says why.

## 1. Installing

Download the installer for your computer from the releases page:
<https://github.com/ohlincha/libredrop/releases>

- **Debian / Ubuntu**: download the `.deb` file, then in a terminal in the download folder:
  `sudo apt install ./libredrop_…deb` (the full file name, e.g. `libredrop_0.3.1_amd64.deb`).
- **Windows**: run the `.exe` installer. **macOS**: open the `.dmg` and drag LibreDrop to Applications.

Everything, including recording from the camera, works on all three. ffmpeg comes along: the Windows installer
and the macOS app contain it, and on Linux apt installs it with LibreDrop. Differences:

- **Linux**: LibreDrop sets the camera itself (the goniometer settings, and the *Exposure* field).
- **Windows**: the camera keeps its own settings. *Camera settings…* (next to Exposure) opens the camera
  driver's settings window; set exposure 3.9 ms (shown as −8 there), gain 0, gamma 72, contrast 32, saturation 64,
  sharpness 0 once and the camera keeps them.
- **macOS**: the first time, macOS asks whether LibreDrop may use the camera: allow it (System Settings ▸
  Privacy & Security ▸ Camera if you said no). The camera's settings cannot be changed from LibreDrop; it uses
  what it has (as the camera or another program left them).

## 2. First start and the main window

**Who is measuring:** the program starts with the sign-in page. Pick your name and press **Start** (*New user…* the
first time; *Guest* for a visitor). Without an open project, recordings go to your own folder,
`Documents/LibreDrop/<your name>/<date>/`. Your name at the bottom right: *My folder*, *Report a problem…* (kept in
the usage log and shown to the next user) and *Sign out*. After 15 minutes without input you are signed out (never
while recording or analysing); sign in again and everything is as you left it. *File ▸ Sign out when idle* changes the time. *File ▸ Usage log…* lists who used the
goniometer and when; *File ▸ Ask who is measuring* switches the sign-in off for a single-user computer.

Start **LibreDrop** from the applications menu. To try it without the instrument, choose
**Help ▸ Open example (water on glass)**: a short recording of a water drop on glass opens and is
analysed. The drop touches the glass at 2.8 s and spreads: 63° just after the needle has left it, 20° eleven seconds
later, while the base grows from 2.5 to 3.7 mm. This surface is found from the drop's reflection in the glass.

![The main window with the example recording analysed](manual-main.png)

| Part | What it is |
|---|---|
| **Instrument menu** (top left) | The camera (found by itself), or the **Simulator**; *No camera* while none is there. Files open always. The camera used last is selected again when it is plugged in. |
| **Image** (left) | The frame shown, with the surface (dashed line), each drop's outline, contact points, tangents and angle. Wheel: zoom; drag: move; click a drop: zoom to it; double-click: whole frame. |
| **Play bar** (bottom left) | Play/pause (Space), speed, and the slider to step through the video. |
| **Measurement** (top right) | Scale (px/mm), liquid, which frames to measure, soaking times and evaporation; below the buttons, in one sentence, when the drop landed and what became of it. **Measure…** opens the camera, **Analyse** measures the open recording again. |
| **Shape / Soaking tabs** | The table of drops (section 4) and the soaking results (section 5). |
| **Checks** (below the table) | Remarks on the image: focus, tilt, drop too small, needle in the drop, … or the reason why there is no angle, and what to do. |
| **Plot** (bottom right) | Angle, base width and volume against time. Click it to jump to that time. |
| **Status bar** | What the analysis found, or what went wrong. |

The menus: **File** (measure, open, export, compare samples), **Project** (a folder for a study, section 8) and
**Help** (this manual, *Methods and references*: how each number is calculated and when to trust it, the example, a short guide to separators).

## 3. Measuring with the camera

Choose the camera, or the **Simulator**, in the menu at the top left of the main window. Then open **File ▸ Measure with the camera…** (Ctrl+M), or press **Measure…**.

![The settings in the Measure window (here with the simulator as camera)](manual-measure.png)

1. **Camera.** The one chosen in the main window (a camera plugged in later appears when its menu is opened); with
   the simulator, choose what it shows. *Size and rate*: 640 × 480 (the camera says 120 fps; it delivers about 99) for
   liquids that soak in within a second or two, otherwise 1920 × 1080. The goniometer camera gets the goniometer settings; exposure 3.9 ms is right with the
   backlight on. If the image is too dark, raise the *Exposure*; the window warns about a black or white image.
2. **Scale.** Enter the needle's **outer diameter** under *Needle Ø* (once; the lab's needle is **0.4745 mm**).
   LibreDrop measures the needle's width in the live image whenever it comes down from the top edge and shows
   the scale it gives (*Scale: … px/mm from the needle*); it is stored with each recording. When you open a
   recording, the scale is measured from its needle again. Set *Needle Ø* to 0 to type a scale by hand instead.
3. **Find drops in the live image** (tick box): shows the surface, the outline and the angle while you set up.
   Useful to check the focus and the stage before the drop goes on. With or without it, the window says what to put
   right before you record, for example "Drop will not reach the sample. Raise the sample by about 2 mm." or "Needle
   tilted by 4°. Straighten it." It says nothing when it cannot tell. Enter the *Volume* for a better estimate.
4. **Sample details, before recording.** Fill in *Sample* (e.g. sheet-A), *Side*, *Direction* (MD or CD for paper),
   *Liquid* and *Volume*; tick *Control or reference sample* for glass or PTFE. Add a *Note* if useful.
5. **File name.** Leave it empty: the name is made from liquid, sample, side and direction, and the date and time
   are added when you press Record (the grey line below shows it, e.g. `Water_sheet-A_front_MD_20261125_101500.mkv`).
   Type your own name only if you need to.
6. **Record.** Bring the drop down and press **Record** (Ctrl+R) as it touches the surface. The video **always
   starts 2 s before you press Record**, so the moment of contact is in it even if you press late.
7. **Stop.** Press **Stop** when the drop has settled or soaked in. Or set *Stop* to a number of seconds before
   recording, and it stops by itself.

**Where the files go.** With a project open: into the project's `recordings/` folder, filed under the sample.
Without a project: into `Documents/LibreDrop` in your home folder, or the folder chosen with *Folder…*; *Open*
shows it in the file manager. Each recording is a `.mkv` video with a `.json` file next to it holding the sample
details. Keep both. With *Open and analyse when stopped* ticked, the recording opens in the main window and is
analysed straight away.

## 4. Analysing a recording

1. **Open** it: *File ▸ Open video or image…* (Ctrl+O), or drag the file onto the window. Images (PNG, JPEG, TIFF)
   work too; a picture from a phone or camera that is stored on its side is turned as it says (its EXIF orientation),
   and all positions (the baseline set by hand, the tables) are in the turned picture (JPEG, PNG, TIFF, and WebP
   where it opens). The scale for the camera's frame width is the one for the picture as the camera stored it, so a
   picture shown upright keeps its calibration; one scale serves both directions (square pixels). The analysis starts by itself; the status bar shows its progress. *Analyse* runs it again (for
   example after changing the scale or the liquid); while it runs, the button reads *Cancel*.
2. **Check the scale and liquid** in *Measurement*. The liquid (water, DMC, DEC, PC or custom) sets density and
   surface tension for the shape fit. *Measure*: every frame, or 1 in n to make long videos faster.
3. **Read the table** (*Shape* tab). One line per drop, with the time it touched the surface (*Contact*), then two
   rows:
   - **release**: just after the needle has left the drop (median of the first 5 frames after);
   - **end**: at the end of the recording (median of the last 5 frames).

   *Angle* is the Young–Laplace fit of the whole outline (the shape of a drop under gravity): **the contact angle to
   use**. Its **±** is the uncertainty of the measurement: how well the baseline is known, how far the methods and the
   two sides differ, and the blur. In drawn pictures of known angle the true angle lay within ± in about 3 of 4 and
   within twice ± in 19 of 20. The spread between drops on a real sample comes on top of it. *Left* and *Right* are
   the tangents at each contact point, as a check. A drop marked *on needle* never came free of the needle.
   Hover over the end row for the rates of change.
4. **Look at the plot and the images.** Step through the video with the slider or play it; click the plot to jump
   to a time. Check that the outline follows the drop only, not the needle, and that the surface line is on the surface. If it is not, tick
   *Baseline: set by hand* and drag the two ends of the blue line onto the surface (drag the line itself to move
   it up or down): every drop and frame of this recording is then measured from that line, and LibreDrop keeps it
   for the recording. Untick to go back to the automatic surface. Tick
   *Time from each drop's contact* to put t = 0 at each drop's touch.
5. **Tick the drops that count.** Untick anything that is not a real drop on the sample (dust, a drop dragged by
   the needle). Only ticked drops are plotted and exported.
6. **Export**: *File ▸ Export table (CSV)…* writes every frame's values for the ticked drops (opens in a
   spreadsheet); *File ▸ Export plot (PNG)…* saves the plot.

*File ▸ Save compact copy…* makes a much smaller copy of a recording (the band around the drops, in grey), handy
for keeping or sending.

## 5. Soaking measurements on separators

For porous samples where the drop soaks in.

**Films that absorb quickly**

- One drop per fresh piece: where a drop has been, the film is wet and takes up the next one differently.
- Lay the film flat and fix its ends; a curled film hides the contact points.
- Camera level with the film. Seen from above, the film's rear edge covers the contact points, and flat drops cannot be
  measured. Seen level, drops are measured down to about 9°.
- Needle just above the film, so that the hanging drop touches it before it lets go: no fall, no splash. The
  Measure window says when the sample is too low (section 3).
- If the camera has a mode with more frames per second, use it. At 30 frames/s, a drop that is gone within three
  frames gives only a limit ("Soaked in faster than 0.1 s"); that is a valid result, but has no angle.
- Start recording before the drop touches.

**Before you start**

1. **Scale**: *Needle Ø* is set (section 3).
2. **Liquid**: choose it in the main window; the same bottle for the whole series. Note the room temperature and
   humidity (LibreDrop stores them with each recording if a USB sensor is plugged in).
3. **Sample**: cut a strip and mount it **flat**, for example taped to a glass slide at its ends, with a **straight,
   clean edge towards the camera**; the drop goes on near that edge. A curled or frayed edge makes the surface
   harder to find. Fill in sample, side and direction in the Measure window.

**Glass first**, once per liquid and day: record a drop of the same liquid on a clean glass slide, for about as
long as you will record the samples. Open it, let it analyse, then go to the **Soaking** tab and press
**Use as glass reference**. This measures how fast the liquid evaporates, so that evaporation is not counted as
soaking. It is kept for that liquid. The Soaking tab tells you (in amber) when this is missing.

**One drop at a time**

1. Dispense the **same volume** every time (for example 2–5 µL; note it in *Volume*). Let it hang from the needle.
2. Lower the needle until the drop touches the sample, then lift it straight away; the needle must not touch the
   sample. Press **Record** as the drop touches.
3. Record until the drop has soaked in, or for a fixed time (for example 60 s; *Stop* after that time).
4. Put the next drop on a **fresh spot** (at least 5 mm from the wet area) or a new piece. Measure **3 drops or
   more** per sample, on both sides and both directions (MD and CD) if they may differ.

**Does a drop count?** Open the recording and check: the outline follows the drop and the surface line lies on
the sample; the drop is not marked *on needle*; the Young–Laplace fit residual (*fit … px rms* in the image) is
small (below about 1 px for a clean edge); for the sorptivity, R² ≥ 0.9. Untick drops that fail and say so in the
report.

**The Soaking tab** of each recording:

![The Soaking tab, with a simulated drop on a flat separator](manual-soaking.png)

| Column | Meaning |
|---|---|
| **θ at 0.1 s, 1 s, 10 s** | Contact angle at these times after contact. Change the times under *Measurement ▸ Soaking*. |
| **Sorptivity** (mm/√s) | How fast the sample takes up liquid: absorbed volume = S · contact area · √t. On glass it should come out about 0. |
| **R² of the √t fit** | How well the drop follows that law (1 = exactly). Low values: treat S with care. |
| **Soaked in after** (s) | From the moment the drop has left the needle until it is gone, for each drop, as in the sentence above the table; *< 0.1*: faster than the camera shows; *not gone*: still there at the end, or the sample moved. |
| *gone* or — | *gone* (in an angle's column): the drop had soaked in before that time. —: there was a drop, but no value could be measured (it was still on the needle, for instance). |

The sorptivity depends on the scale: compare only samples measured at the same scale (camera size).

## 6. Reporting results

**What to report** for each sample:

| Item | Where it comes from |
|---|---|
| Sample (material, batch, side, direction) and liquid (supplier, batch) | your notes; the Measure window's fields |
| Drop volume, temperature, relative humidity | *Volume*; the status bar / the recording's `.json` |
| Scale and how it was set (needle diameter), camera size and frame rate | *Measurement*; Measure window |
| Number of drops n (and of sample pieces) | the ticked drops |
| Contact angle at fixed times after contact, mean ± SD | Soaking tab (*θ at …*), or Compare samples |
| Sorptivity S, mean ± SD, and its R² | Soaking tab, or Compare samples |
| Soaking time | Soaking tab (*Soaked in after*) |
| Evaporation correction used | Soaking tab (it names the glass reference used) |
| Method | e.g. "contact angles from Young–Laplace fits to the whole drop outline (LibreDrop); sorptivity from V(t) = V₀ − S ∫ A d√t, corrected for evaporation" |

**Getting the numbers out.** Put all recordings of a study in *Compare samples* (or a project), tick the drops
that count, **Analyse**, then **Export CSV…**: one row per drop, then a *sample_mean* and a *sample_sd* row per
sample; paste these into your table. For figures, *File ▸ Export plot (PNG)…* saves the angle, base width and
volume against time, or plot the per-frame CSV (*Export table*) in Origin, Excel or Python.

**Worked example** (the simulated drop of water on a flat separator in the picture of section 5; *Simulator* data, so
that you can make the same recording):

| | Value |
|---|---|
| θ at 1 s / 10 s after contact | 107° / 59° |
| Sorptivity S | 0.284 mm/√s (R² 0.990) |
| Soaking time | > 13 s (still there at the end of the recording) |
| n | 1 drop (a report needs 3 or more) |
| Scale | from the needle (0.4745 mm), 94 px/mm |
| Evaporation correction | none (no glass reference) |

There is no angle at 0.1 s: the drop was still on the needle (it left it 0.28 s after contact). A proper report would
give mean ± SD of three or more drops on fresh spots, with temperature and humidity and the glass reference applied.

## 7. Real examples (recorded without special care)

These are pictures from the lab's goniometer, made quickly: no cleaning, no levelling, the sample just put on the
stage. LibreDrop found the surface and the drops by itself.

**Water on Scotch tape**, two drops in one picture: 88.4 ± 1.5° and 59.5 ± 1.7°, each measured on its own. The sides differ by
5 and 12°: see the remarks below the table.

![Two drops of water on tape in one picture](manual-real-tape.png)

**Water on a 3M post-it** (paper: opaque, curled, with a raised fibrous ridge and a lifted edge). There is no
reflection, and the paper's edge is not straight, so the baseline goes through the drop's own two contact points:
90.1 ± 1.6°. The remarks below the table say what makes it less certain: a tilted baseline, a blurred edge, two sides
that differ by 3°.

![A drop on a curled post-it](manual-real-postit.png)

## 8. Projects and comparing samples

**Projects** keep a study together. *Project ▸ New project…* makes a folder with the recordings, sample list,
liquids, scales and glass references. The **Library** panel then lists samples and recordings: double-click a
recording to open it; *Add…* files existing recordings. Opening a recording from a project sets its liquid, scale
and that day's evaporation correction for you. Back up or share a project by copying its folder. One user at a
time.

**Compare samples** (*File ▸ Compare samples…*, or *Compare* in the Library): add the recordings of all samples
(same liquid) and press **Analyse**. Recordings with the same sample name are averaged (mean ± standard deviation
of the ticked drops). The sample name comes from the file name without date, time and repeat number;
double-click it to change it. *Export CSV…* writes every drop and the per-sample means.

![Compare samples: simulated drops, one on glass and two on a sheet, averaged per sample](manual-compare.png)

## 9. Practising with the simulator

No instrument needed. Choose **Simulator** at the top left and press **Measure…**; the *Simulator* list there has, for
example, *Flat separator, soaking* and *Water on glass (reflection)*. A needle brings a drop down, it
touches, spreads and (on separators) soaks in, again and again. Everything works as with the real camera: set the
scale from the needle, fill in the sample, Record and Stop, then analyse.

The simulator draws every frame, which is slow on a busy computer. Choose the **half size** in *Size and rate*
(960 × 540) to keep up with 30 fps.

## 10. From the command line

While the window is open, everything it can do can also be done from a terminal, a script or an AI:

    LibreDropCLI --remote help
    LibreDropCLI --remote open drop.mkv
    LibreDropCLI --remote wait 120
    LibreDropCLI --remote results
    LibreDropCLI --remote export drop.csv

`help` lists all commands, each with an example. The answer is JSON: `ok`, or `error` with the `choices`. The exit code is
0 (done), 1 (refused) or 2 (no window is open). Put an argument with a space in quotes:

    LibreDropCLI --remote recording drop.mkv "sample=Glass A" liquid=water volume=5
    LibreDropCLI --remote sample "Glass A" "treatment=washed twice" control=on

- **Who is measuring**: `user` lists the names, `user NAME` signs in, `user out` signs out. Until somebody is signed in, no
  other command changes anything.
- Nothing is changed while a dialog is open in the window. A file that exists is replaced only with `--replace`.
- A command counts as input for *Sign out when idle*.
- The camera driver's own dialog (`camera driver`, Windows) can be opened, but only used by hand.
- With two windows open, the commands go to the one opened first.

Without the window, `LibreDropCLI analyze`, `scene`, `video`, `report`, `pendant` and `synth` work on files (`LibreDropCLI --help`).
Numbers may have a decimal point or a decimal comma (`--volume 2,5`, `--scale 94,2`); lists use commas (`--drops 2,3`),
with decimal commas semicolons (`--at "0,5;10"`). A number that can't be read stops the command with exit code 2 and
names the option; nothing is done with it. So does a number out of its range (`--fps 0`, `--step 0`), an option given
twice, or an empty entry in a list (`--drops 2,,3`). `report` says how many rows of the table were left out because they have too
few cells, and "no drops" for a table without drops.

## 11. Tips for good images

- **Backlight on, lens cap off.** The drop must be a dark shape on a bright background.
- **Focus on the drop.** A soft edge gives a warning ("Out of focus") and less accurate angles.
- **Level the stage.** The checks report a tilted baseline.
- **Nothing else dark** beside the drop: a holder that hides a contact point leaves no angle.
- **Leave space**: the drop must not touch the image edge, and should be well over 150 px wide (zoom in or use a
  larger drop).
- **Withdraw the needle** after the drop is placed: a needle in the drop pulls it out of shape. Let it hang straight.
- Record the glass reference on the same day, for as long as the samples.

## 12. Troubleshooting

| Problem | What to do |
|---|---|
| The live image is **black** | Backlight on? Lens cap off? Otherwise raise the exposure. A **white** image: lower it. |
| **No camera found** | Plug the camera in and open the menu at the top left again. Windows and macOS: is another program (another camera program, a video call) using the camera? macOS: allow LibreDrop in System Settings ▸ Privacy & Security ▸ Camera. |
| The camera runs slower than its rate | The exposure is longer than one frame: shorten it. The real frame times are recorded, so results are not affected. |
| **"no drop on a surface"** / **"surface not found"** | The surface must be visible as a straight edge across the image (or, on glass, the drop's reflection). Check backlight and focus; mount the sample flat with a straight edge. Or set the baseline by hand (*Baseline: set by hand*). |
| **"Drop not found"** | Set the baseline by hand: drag its two ends to the points where the drop meets the sample. For the next picture, align the sample at camera level. |
| **"No drop on the surface: soaked in or spread out."** | Nothing stands on the sample in this frame. If you see a drop, set the baseline by hand. |
| No angle, "Contact points hidden" | On a film that is curled, tilted or shorter than the picture, the baseline goes through the drop's own two contact points; the angle's ± is larger the worse these are seen, and if the film's edge hides them no angle is given. Set the baseline by hand: drag its two ends to the points where the drop meets the film. |
| Angle looks wrong | Step to the frame and look: does the outline follow the drop, is the dashed line on the surface? If not, set the baseline by hand. Read the remarks below the table. |
| Results from versions before 0.3.0 | With a needle that leaned (or a tilted camera), the needle could be taken for a part of the drop, and the angle be 3 to 60° off. The outline then goes round the needle, or the height is far too large. Open the picture or recording again and analyse it. |
| Sizes in px, no volume | Enter *Needle Ø* (0.4745 mm for the lab's needle) with the needle in view, or type the scale. |
| **"No needle found"** when setting the scale | The needle must come down from the top edge of the image; move to a frame where it does. |
| Soaking tab: **no evaporation correction** | Record and analyse a drop on glass, then *Use as glass reference* (section 5). |
| The table or plot is cut off | Drag the divider between the image and the right-hand panel (or between table and plot) to make it wider. |
| A video does not open | Recordings from LibreDrop always open; other formats need ffmpeg installed, and so do Matroska files with several frames to a block (laced) or a video track numbered above 127. Without ffmpeg LibreDrop says that the frames cannot be read. |
| A baseline set by hand on a turned picture before 0.3.8 | It was kept in the picture as stored; it is turned with the picture when the picture is opened. A line that is then steeper than 20° (a picture that was shown on its side) is dropped: set it again. |
| Analysis of a long video is slow | Set *Measure* to 1 in 2 or more, and press *Analyse*. |

LibreDrop is free and open source (MIT licence): <https://github.com/ohlincha/libredrop>. Report problems there.
