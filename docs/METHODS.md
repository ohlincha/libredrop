# LibreDrop — methods and references

What LibreDrop calculates, how, and when to trust it. Numbers in brackets refer to the list at the end. Recordings
are never changed: every result is calculated from the video and can be calculated again.

## Finding the drop

- **Levels:** the bright background and the dark drop and substrate from the image's histogram; the threshold lies
  half-way between them.
- **Surface (baseline):** on a dark substrate, a straight line fitted to the substrate's top edge left and right of
  the drop. On a bright, reflecting surface (glass, films seen at grazing incidence) the drop's mirror image shows
  below it, and the contact points are the corners where drop and reflection meet: the outermost point of the
  outline for θ ≤ 90°, the neck between drop and reflection for θ > 90°. A video's surface is found once from
  several frames and then held fixed. A baseline can also be drawn by hand.
- **Outline:** sub-pixel threshold crossings along rows and columns of the drop. Points within 2 px of the baseline
  (blur and the contact line itself) are left out; a dark region reaching the top of the image is the needle and its
  rows are left out too.

## Contact angle

All fits work in the baseline frame (along the surface, height above it); the angle is reported on each side.

- **Young–Laplace** (the reference): the axisymmetric drop shape under gravity, fitted to the whole outline by apex,
  apex radius b and Bond number β = Δρ g b²/γ [1, 2]. The profile is integrated from the apex,
  dx/ds = cos φ, dz/ds = sin φ, dφ/ds = 2 + βz − sin φ / x (lengths in units of b), up to φ = θ. With the liquid and
  the scale known, β follows from the apex radius; otherwise it is fitted. It also gives the drop's volume.
- **Tangent:** a quadratic fitted to each side near its contact point (over about 15 % of the drop's size, at most
  60 % of half the base), and its angle where it meets the baseline. Left and right are independent, so it shows
  asymmetry.
- **Circle:** a spherical cap (no gravity); good for small drops.
- **Ellipse:** a direct least-squares ellipse [3].
- **Height–width:** θ = 2 arctan(2h/D) from the height h and base width D of a spherical cap; the most robust for
  small, flat drops (below about 10°).

Plots and summaries use the Young–Laplace angle, else the tangent, else the circle.

**When to trust it** [4]:
- The checks under the image must be clear. LibreDrop warns when the baseline is tilted by more than 0.5°, the
  substrate edge scatters by more than 1 px, the edge is blurred by more than 3 px, the drop is narrower than 150 px,
  left and right tangents differ by more than 3°, circle and Young–Laplace differ by more than 2°, or the needle
  touches the drop.
- A static contact angle on a real surface lies between the advancing and receding angles; report the mean ± SD of
  three or more drops on fresh spots, with the volume and the time after deposition.
- Below about 10° small baseline errors dominate: use the height–width result.

## Surface tension (pendant drop)

A drop hanging from the needle is fitted with the same Young–Laplace equation (β < 0), and γ = Δρ g b²/|β|, so the
image scale and the density difference must be known [1, 2]. The needle's width in the image checks the scale.
Accuracy depends on how much gravity deforms the drop, given by the Worthington number
Wo = Δρ g V / (π γ D<sub>needle</sub>) [5] (0 to 1): above about 0.5 γ is good to about 1 %; below 0.2 the drop is nearly a sphere
and LibreDrop warns that γ is uncertain.

## Soaking into porous samples (separators, paper)

- **Angle at fixed times** after contact (default 0.1, 1 and 10 s): comparable between drops, unlike the moment the
  drop leaves the needle.
- **Sorptivity S:** the drop loses volume as V(t) = V₀ − S·Φ(t), with Φ(t) = ∫ A d√t and A = πD²/4 the contact area,
  t from contact. The absorbed volume per contact area thus grows as S·√t, the capillary uptake of a porous medium
  [6, 7]. Fitted after the drop has left the needle; unit mm/√s with a scale. Evaporation, measured as the volume
  loss of a drop of the same liquid on glass (*Use as glass reference*), is added back.
- **Absorbed after:** the time from contact until the drop disappeared, when that happens before the recording ends.

**When to trust it:** R² of the √t law of 0.9 or more; on glass S should come out about 0. Compare sorptivities
only at the same scale, the same drop volume and similar room conditions (LibreDrop stores temperature and humidity
with each recording when a USB sensor is attached, because evaporation depends on them).

## References

1. T. Young, An essay on the cohesion of fluids. *Phil. Trans. R. Soc. Lond.* 95 (1805) 65–87.
   [doi:10.1098/rstl.1805.0005](https://doi.org/10.1098/rstl.1805.0005)
2. Y. Rotenberg, L. Boruvka, A. W. Neumann, Determination of surface tension and contact angle from the shapes of
   axisymmetric fluid interfaces. *J. Colloid Interface Sci.* 93 (1983) 169–183.
   [doi:10.1016/0021-9797(83)90396-X](https://doi.org/10.1016/0021-9797(83)90396-X)
3. A. Fitzgibbon, M. Pilu, R. B. Fisher, Direct least square fitting of ellipses. *IEEE Trans. Pattern Anal. Mach.
   Intell.* 21 (1999) 476–480. [doi:10.1109/34.765658](https://doi.org/10.1109/34.765658)
4. T. Huhtamäki, X. Tian, J. T. Korhonen, R. H. A. Ras, Surface-wetting characterization using contact-angle
   measurements. *Nat. Protoc.* 13 (2018) 1521–1538.
   [doi:10.1038/s41596-018-0003-z](https://doi.org/10.1038/s41596-018-0003-z)
5. J. D. Berry, M. J. Neeson, R. R. Dagastine, D. Y. C. Chan, R. F. Tabor, Measurement of surface and interfacial
   tension using pendant drop tensiometry. *J. Colloid Interface Sci.* 454 (2015) 226–237.
   [doi:10.1016/j.jcis.2015.05.012](https://doi.org/10.1016/j.jcis.2015.05.012)
6. E. W. Washburn, The dynamics of capillary flow. *Phys. Rev.* 17 (1921) 273–283.
   [doi:10.1103/PhysRev.17.273](https://doi.org/10.1103/PhysRev.17.273)
7. J. R. Philip, The theory of infiltration: 4. Sorptivity and algebraic infiltration equations. *Soil Sci.* 84
   (1957) 257–264. [doi:10.1097/00010694-195709000-00010](https://doi.org/10.1097/00010694-195709000-00010)
