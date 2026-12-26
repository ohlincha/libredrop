# LibreDrop — methods and references

What LibreDrop calculates, how, and when to trust it. Numbers in brackets refer to the list at the end. Recordings
are never changed: every result is calculated from the video and can be calculated again.

## Finding the drop

- **Levels:** bright background and dark drop and substrate from the image's grey levels; the threshold lies
  between them (for the whole frame from its 2nd and 98th percentiles, for each drop from its own dark level and the
  background around it).
- **Surface (baseline):**
  - On a bright, reflecting surface (glass, films seen at grazing incidence) the drop's mirror image shows below it.
    Every line is tried as the surface: the picture below it is compared with the picture above it, folded over, whatever the
    brightness and contrast of the mirror image. Where they agree best is the surface; near 90° too, where the outline has no corner.
    A dark stage further down is not taken for the surface when this agreement is close, or a step or an edge is seen on the line,
    and the drop's shape fits. Lines that explain the picture nearly as well widen the ±, or the angle is not given.
    A drop in the air is alike above and below its middle, too: where the lower half is as dark as the upper, no edge of a surface is seen and
    the angle is near 90°, there is a warning.
    If no mirror image is recognised, the contact points are the corners where drop and reflection meet: the outermost point of the outline, or the
    neck between drop and reflection when the drop overhangs. In a video this surface is found once from several
    frames and then held fixed.
  - On a dark, opaque sample the baseline is the sample's edge just outside each contact point, found again in every
    frame, so a curling or swelling sample is followed.
- **Outline:** sub-pixel threshold crossings along rows and columns of the drop. Points within about 2–3 px of the
  baseline (blur and the contact line itself) are not fitted; the needle (a dark region reaching the top of the
  image) is left out.

## Contact angle

Each drop's outline is fitted in the frame of its baseline; the angle is reported on each side.

- **Young–Laplace** (the reference): the axisymmetric drop shape under gravity [1, 2], fitted to the whole outline
  by apex, apex radius b and Bond number β = Δρ g b²/γ. With x the distance from the axis, z the depth below the
  apex, φ the angle of the surface and s the arc length (all in units of b), the profile follows
  dx/ds = cos φ, dz/ds = sin φ, dφ/ds = 2 + βz − sin φ / x from the apex; θ is φ where the profile reaches the
  baseline. With the liquid and the scale known, β follows from the apex radius; otherwise it is fitted. It also
  gives the drop's volume and base width.
- **Tangent:** a quadratic fitted to each side near its contact point (15 % of height plus half base, kept between
  8 and 60 px, longer for flat drops, at most 60 % of half the base), and its angle where it meets the baseline.
  Left and right are independent, so it shows asymmetry.
- **Circle:** a spherical cap (no gravity); good for small drops.
- **Ellipse:** a direct least-squares ellipse [3], computed as in [4].
- **Height–width:** θ = 2 arctan(2h/D) from the height h and the base width D (from the fits above), a spherical cap;
  for small, flat drops. In the exported table and the command line only.

Plots and summaries use the Young–Laplace angle, else the tangent, else the circle.

**When to trust it:**
- The checks below the results table should be clear. They warn, among other things, when contrast is low, the
  drop touches the image edge, the baseline is tilted by more than 0.5°, the edge is blurred by more than 3 px, the
  drop is narrower than 150 px, or left and right tangents differ by more than 3°. Results with errors are left out
  of plots and summaries; results with warnings are kept. These limits are LibreDrop's own choices.
- The ± beside an angle is the uncertainty of the measurement in this one picture: the baseline, the difference between
  the methods and between the two sides, blur and the drop's size. Its factors were set on drawn drops of 15 to 160°:
  in others drawn the same way the true angle lay within ± in about 3 of 4 and within twice ± in about 19 of 20
  pictures. It is not the spread between drops.
- A static contact angle on a real surface lies between the advancing and receding angles [5]. Report the mean ± SD
  of several drops on fresh spots (the manual suggests three or more), with the volume and the time after
  deposition.
- With a needle in the drop, or the top cut off by the image edge, the height is that of the fitted shape. Liquid that climbs the needle
  is left out. Without a needle and with the whole drop in the picture the angle is still better.
- "Outline taller than a drop's on a surface": gravity only flattens a drop that stands on a surface, so the baseline is probably in the
  wrong place, most often near 90° on a reflecting surface. The angle has a large ±, or is not given; set the baseline by hand.
- Below about 10° small baseline errors dominate; compare with the height–width angle in the exported table.

## Surface tension (pendant drop, command line)

`LibreDropCLI pendant` fits a drop hanging from the needle with the same equation (β < 0): γ = Δρ g b²/|β|, so the
image scale and the density difference must be known (default 997 kg/m³, water against air) [2]. With the needle's
outer diameter given, its width in the image checks the scale (warning above 3 % difference). The volume counts from the
needle's end, where the outline leaves the needle's width, also when the drop is narrower than the needle there. The Worthington number
Wo = Δρ g V / (π γ D<sub>needle</sub>) [6] tells how much gravity deforms the drop: the larger, the better
determined γ; LibreDrop warns below 0.2, where the drop is nearly a sphere. In the program window the pendant drop
only calibrates the scale from the needle.

## Soaking into porous samples (separators)

- **Angle at fixed times** after contact (default 0.1, 1 and 10 s; contact is the drop's first tracked frame):
  comparable between drops, unlike the moment the drop leaves the needle.
- **Sorptivity S:** LibreDrop's model of the drop's volume, V(t) = V₀ − S·Φ(t) with Φ(t) = ∫ A d√t, A = πD²/4 the
  contact area and t from contact: the rate of uptake per contact area follows the √t law of capillary uptake into
  a porous medium [7, 8], with the contact area allowed to change. Fitted after the drop has left the needle (at
  least 8 frames); unit mm/√s with a scale. Evaporation, measured as the volume loss of a drop of the same liquid on
  glass (*Use as glass reference*), is added back.
- **Soaked in after:** the time from the search for the landing (next point). In a table read back without its
  recording: from contact to the last measured frame, given when the drop was lost clearly before the end with less
  than 30 % of its volume left.
- **Landing and time until gone** (above the table): every frame is compared with the sample just before the landing.
  *Landed*: something new stands on the sample below the needle, or the hanging drop touches it. *Gone*: no more than
  4 % of the added area is left; a wetted film may stay a little higher. The time counts from when the drop is on the
  sample and off the needle. Its uncertainty is one frame and half the time from 20 % to 4 %. A drop gone within three
  frames gets an upper limit ("faster than 0.1 s"). If a hand or the sample moves first, no soaking time is given.
- **Several drops** in one recording are treated one by one, each compared with the sample the one before left behind;
  from the second on, the film is already wet, which changes its uptake.
- **Table columns:** `landing` (the drop's number), `landed_s`, `left_needle_s`, `gone_s` (seconds from the start of
  the recording), `gone_uncertainty_s`, `outcome` (soaked-in, stayed, sample-moved, left-the-picture, not-seen, no-drop).

**Films.** A film is seldom one straight edge: it curls, and its bumps look like flat drops. In a recording only what
was not there before the landing is measured, against the film's own edge on both sides of the drop. In a single picture
a drop must meet the film in two corners; a hump without corners is none. *No drop on the surface* means that needle
and film are seen and nothing stands on the film; whether the liquid soaked in or spread out, one picture cannot tell.
When the corners cannot be placed (the film's rear edge stands higher in the picture than the drop's contact points,
for instance), no angle is given. A drop is a lens: its middle can be as light as the film, so
its lower end is looked for at its dark rim, and only where the grey changes as sharply as at an edge (the film's own
shading beside the drop is no outline). The ± of an angle takes in a baseline that is a little off, the differences
between methods and sides, and blur; where the film is as dark as the drop, or where only a short piece of outline tells
how far down the drop goes, it includes the other possible contact points. It does not include lens distortion or
differences between drops: for those, measure several drops.

**Before recording.** The Measure window compares the gap between needle and film with the length of the hanging drop:
a sphere of the given volume (without one, the largest drop the needle holds, about 0.65·π·d·γ/(ρg)), up to 20 % longer
near that limit. The needle's tilt is mentioned above 3°. Nothing is said without a scale, or about the gap for a liquid
whose ρ and γ are not known.

**When to trust it:** R² of the √t fit close to 1 (the manual suggests 0.9 or more; the program shows R² and does not
reject); on glass S should come out about 0. Compare sorptivities only at the same scale, the same drop volume and
similar room conditions (LibreDrop stores temperature and humidity with each recording when a USB sensor is
attached, because evaporation depends on them).

## References

1. P. S. de Laplace, *Traité de mécanique céleste*, supplément au livre X: *Sur l'action capillaire*. Paris, 1806;
   T. Young, An essay on the cohesion of fluids. *Phil. Trans. R. Soc. Lond.* 95 (1805) 65–87.
   [doi:10.1098/rstl.1805.0005](https://doi.org/10.1098/rstl.1805.0005)
2. Y. Rotenberg, L. Boruvka, A. W. Neumann, Determination of surface tension and contact angle from the shapes of
   axisymmetric fluid interfaces. *J. Colloid Interface Sci.* 93 (1983) 169–183.
   [doi:10.1016/0021-9797(83)90396-X](https://doi.org/10.1016/0021-9797(83)90396-X)
3. A. Fitzgibbon, M. Pilu, R. B. Fisher, Direct least square fitting of ellipses. *IEEE Trans. Pattern Anal. Mach.
   Intell.* 21 (1999) 476–480. [doi:10.1109/34.765658](https://doi.org/10.1109/34.765658)
4. R. Halíř, J. Flusser, Numerically stable direct least squares fitting of ellipses. *Proc. 6th Int. Conf. in
   Central Europe on Computer Graphics and Visualization (WSCG '98)*, Plzeň, 1998, 125–132.
5. T. Huhtamäki, X. Tian, J. T. Korhonen, R. H. A. Ras, Surface-wetting characterization using contact-angle
   measurements. *Nat. Protoc.* 13 (2018) 1521–1538.
   [doi:10.1038/s41596-018-0003-z](https://doi.org/10.1038/s41596-018-0003-z)
6. J. D. Berry, M. J. Neeson, R. R. Dagastine, D. Y. C. Chan, R. F. Tabor, Measurement of surface and interfacial
   tension using pendant drop tensiometry. *J. Colloid Interface Sci.* 454 (2015) 226–237.
   [doi:10.1016/j.jcis.2015.05.012](https://doi.org/10.1016/j.jcis.2015.05.012)
7. E. W. Washburn, The dynamics of capillary flow. *Phys. Rev.* 17 (1921) 273–283.
   [doi:10.1103/PhysRev.17.273](https://doi.org/10.1103/PhysRev.17.273)
8. J. R. Philip, The theory of infiltration: 4. Sorptivity and algebraic infiltration equations. *Soil Sci.* 84
   (1957) 257–264. [doi:10.1097/00010694-195709000-00010](https://doi.org/10.1097/00010694-195709000-00010)
