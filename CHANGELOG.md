# Versions

## 0.3.8 (2 January 2027)

- Pictures with an EXIF orientation (phones, some cameras) are turned and mirrored as it says, in the window and in
  LibreDropCLI; all eight orientations. Positions (the baseline set by hand, contact points, tables) are in the turned
  picture. A baseline set by hand on such a picture by an earlier version (kept in the picture as stored) is turned when
  the picture is opened. Saved results are not changed. The tag is read in JPEG (also after an XMP segment), PNG and
  WebP (where Qt can open WebP) and TIFF. The calibration is chosen by the camera's frame width as stored (a 1920 px wide
  frame shown upright stays 94.23 px/mm); one scale for both directions (square pixels).
- LibreDropCLI: numbers with a decimal comma are read (`--volume 2,5`, `--scale 94,2`). A number that can't be read, or an
  option without its value, stops the command with exit code 2 and names the option; before, it was taken as 0. All
  numbers are checked before anything is done, also their range (`--fps` and `--seconds` more than 0, `--step` 1 to
  100000, `--quality` 1 to 100, `--seed` 0 to 4294967295). An option given twice, or an empty entry in a list
  (`--drops ",,"`, `--at "0,5;;10"`), is an error, too. Lists with decimal commas: semicolons (`--at "0,5;10"`).
- `LibreDropCLI report`: rows with too few cells that are left out are counted ("note: 2 rows with too few cells left
  out"); a table without drops says "no drops".
- Matroska videos with frames laced several to a block, or a video track numbered above 127, are read with ffmpeg (the
  frames were misread or left out). Without ffmpeg LibreDrop says plainly that the frames cannot be read.
- `--remote compact rows=...`: rows that can't be read are refused.

## 0.3.7 (2 January 2027)

- The usage log (logs/usage.csv) saved again by a spreadsheet is read: semicolons or tabs between the columns,
  Windows-1252 text, dates written back as "2027-01-02 09:00". Before, such a log was read as empty and the next
  sign-in replaced it with one row: the earlier sessions were lost.
- A usage log that can't be read for certain (a column the program does not write, a row of another width, a quote
  left open, a date that can't be read) is never changed: it is kept as it is, and the reason is given at sign-in and
  in the usage window. Export CSV and the remote `usage` command say so, too.

## 0.3.6 (2 January 2027)

- Videos: a Matroska file without a time scale is read in milliseconds, as the format says (frame times were 1000 times too
  short). A recording cut off by a crash or a full disk can be opened; a half-written last frame is left out. Recordings are
  written so that this works, and finished ones are unchanged. In AVI files a dropped frame keeps the time of the frames after it.
- Videos with a rotation (phone MP4s) are read at the size ffmpeg turns them to; their frames were misread.
- A picture series with pictures of different sizes is refused, naming both sizes.
- `LibreDropCLI report` on a video table: a volume that was not fitted stays empty (was 0); tables with CR line ends, UTF-16
  (with or without a byte-order mark), semicolons or tabs with decimal commas, and Latin-1 text are read.
- Damaged or unusual video files are refused instead of read past their end.

## 0.3.5 (30 December 2026)

- Tests only: the window test no longer depends on which cameras the computer has (it failed on computers with a webcam). The program is unchanged.

## 0.3.4 (30 December 2026)

- Commands from outside (LibreDropCLI --remote): on Linux and macOS the socket is in a folder only this user can open; on Windows a
  second window is refused while the first answers. A socket left by a crash is cleared only when it is certainly dead.
- `quit` no longer closes the window when someone signed out or in after it was asked for. A `quit` sent while the start-up picture shows now ends the program (the window used to open anyway).

## 0.3.3 (26 December 2026)

Some numbers of earlier versions could be wrong. Analyse these pictures again; everything else stays as it was.

- Needle in the drop: the height and the height–width angle were too low (the needle hides the top); on a tilted surface, a wide needle
  could cut the outline off near the surface; liquid climbing the needle could spoil the angle, the height and the volume.
- Drop cut off at the top of the picture: it was taken for a drop with a needle, and its height was too low. Now there is a warning, and the
  height comes from the sides.
- Hanging drops: the needle's end was found too low, above all where the drop is narrower than its needle first. The volume and the
  Worthington number were too small (by up to a third); the surface tension hardly changes.
- Above 150° the tangent method has enough points; before, it gave no angle or a scattered one.
- The ± of angles below 12° and above 168° was too small.
- Baseline set by hand while a recording plays: the picture being measured at that moment was shown with the old line. Now it is measured
  again. The exported results were not affected.
- Young–Laplace: no negative Bond number for a drop on a surface. An outline taller
  than a drop's gives a warning and a large ±, or no angle: the baseline is probably in the wrong place (some drops near 90° on reflecting surfaces, read far too high before).
- Reflecting surfaces: the baseline is found from the symmetry of the drop and its mirror image, near 90° too. It could lie at the bottom of the
  mirror image or between, and the angle was then 20–60° too high. Weak mirror images, and needles in the drop, are measured more often. Where the
  picture does not decide, a warning says what to do, and the angle has a large ± or is not given. This holds for single pictures, videos,
  series and the live view.
- Reflecting sample above a dark stage: a tilted stage, or one that hides part of the mirror image, no longer takes the baseline to the stage.
- A hanging or falling drop was measured as a drop of 90–105° on a surface. Now there is a warning that no surface was seen or that it is not certain. This holds under uneven light and with a bright spot in a clear drop, too.
- Clear, very round drops with a bright middle: the baseline is not put through the widest place.
- A drop cut off at the top is no longer taken for the needle when the scale is set.
- The ± is a little smaller, as the angles are better.
- The exported table has a last column, `message`: what is wrong and what to do, as in the window.

## 0.3.2 (25 December 2026)

- Every control of the window has a command: `LibreDropCLI --remote help`, for scripts and AI assistants.
- The camera is found by itself; files open always.
- Thermometer: "No thermometer" when none is there; on Linux the package gives access to it.
- Playing a video on a slow computer shows every finished picture, with its own time; before, the picture could stand still.
- Clearer labels: "Contact at (s)", "Moment", "Frames used".

## 0.3.1 (25 December 2026)

- A needle that leans is no longer taken for a part of the drop. Angles measured with earlier versions could be wrong: see the
  [release notes](https://github.com/ohlincha/libredrop/releases/tag/v0.3.1).
- Films and curled samples; flat drops down to about 9°; the soaking time of each drop; hints before recording; a ± for every angle; a
  reason and what to do when there is no angle.

## 0.2

- The instrument menu with the simulator, the baseline set by hand, `--example` and `--tour`.
