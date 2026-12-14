<!--
  Author:        David Gilinsky
  File:          docs/design-extraction-solving.md
  Purpose:       Design for review: how milestone 2 finds and measures
                 sources, obtains reference stars, plate solves a frame and
                 sets its brightness scale, with the interfaces between
                 those steps and the decisions made.
  Created:       2026-12-10
  Last Modified: 2026-12-12
  Version:       1.2 (all of milestone 2 built; speed measured)
  License:       GPL-3.0-or-later
-->

# Design: source extraction and plate solving

As of 2026-12-10. It covers milestone 2 of the
[architecture](architecture.md): the `extract`, `refcat`, `hint`, `solve`
and `phot` libraries. Section 12 records the decisions David made on it, and
section 13 the order in which it is built.

Where a statement rests on general astrometric practice and not on a source
saved for this project, it says so. Measurements of real frames were made on
2026-12-10 on 1 calibrated frame from the 185 mm rig and are marked
**observed**. Text in quotation marks is copied from a source saved for this
project and was checked against the saved copy.

## 1. What goes in and what comes out

In, for each light frame of a sequence:

- the calibrated frame, in camera units, with its sky level intact;
- its bad pixel map, marking pixels that were repaired and are estimates;
- what the header and the observatory file say: mosaic layout, exposure,
  mid-exposure time, focal length, pixel size, approximate pointing;
- the camera's gain in electrons per camera unit.

Out:

- a **source list**: every star-like object found, with position, brightness,
  shape, and the uncertainty of each;
- a **plate solution**: the mapping from pixel to sky position, with its
  distortion terms, its residuals star by star, and its own uncertainty;
- a **brightness scale**: the zero point that turns measured flux into a
  magnitude in a stated band, with its scatter;
- the frame's **limiting magnitude**, which the session planner needs.

Everything later (known-object measurement, tracklet linking, stacking) reads
these 4 products and never the reasoning behind them, so their content is the
interface that matters.

## 2. The frame at hand

**Observed** on the test frame (300 s, 9576 x 6388 pixels, 0.60 arcseconds per
pixel, RGGB mosaic):

| Quantity | Value |
|---|---|
| Sky level in the green pixels | about 3800 camera units |
| Noise per green pixel pair | 88 camera units |
| Star width (full width at half maximum) | 3.3 arcseconds, which is 5.5 pixels |
| Stars standing 5 times above the noise | about 7700 |
| Stars standing 50 times above the noise | about 2000 |
| Saturated pixels | 4170 |

Two consequences. With 5.5 pixels across a star, the image is finely sampled,
so there is room to use only the green pixels and still measure well. And
with thousands of stars per frame, the plate solution is limited by
systematic effects (distortion, color, catalog errors), not by a shortage of
reference stars.

## 3. Which pixels are measured

The sensor's green pixels sit on a checkerboard: every other pixel of every
row, offset by 1 from row to row. They are half of all pixels and carry most
of the signal.

Three ways to use them were considered:

1. **Split into 2 half-resolution green images and measure each.** Simple,
   but each image samples the star at 2.8 pixels across, which is coarse, and
   every star then has 2 positions to reconcile.
2. **Average the 2 green images into 1.** The 2 are offset from each other by
   a full pixel diagonally, so averaging blurs the star and biases its center
   wherever the 2 greens differ in response.
3. **Fit the star's profile to the green pixels where they are**, at their
   true positions on the full-resolution grid, skipping the red and blue
   ones.

The design takes the third. A profile fit does not need its samples on a
regular grid; it needs each sample's position and value. All green pixels
contribute, none is interpolated, and there is 1 position per star.

Finding stars is different from measuring them and does want a regular image.
For that, and only for that, the 2 green images are averaged (way 2). Its
blur is harmless for deciding that a star is present.

Red and blue pixels are not used for positions. Light of different colors
focuses and refracts slightly differently, so mixing them would smear the
measurement by an amount that depends on each star's color. They remain
available for a color estimate later.

For a monochrome camera the same code runs with every pixel in use.

## 4. Extraction, step by step

### 4.1 Sky background and noise

The frame is divided into cells of 64 x 64 detection-image pixels. In each,
the sky is the median after values far from it are set aside, and the noise
is the robust scatter. Both grids are smoothed with a 3 x 3 median, so a cell
sitting on a galaxy or a bright star does not stand out, then interpolated
to every pixel. Cells are processed in parallel.

Repaired pixels and saturated pixels are left out of both estimates.

### 4.2 Noise model

Every later uncertainty comes from this. For a pixel with sky-subtracted
value I, in camera units:

    variance = (measured sky noise)^2 + max(I, 0) / gain

The first term is measured from the frame and so already contains sky, dark
current and read noise. The second is the extra noise of the star's own
light. The gain is read from the header (`EGAIN` from N.I.N.A. and the
ASIAir, `GAINADU` from TheSky). Flat fielding changes the effective gain by
a few percent across the frame; that is ignored and stated here as a known
approximation.

### 4.3 Finding sources

1. Smooth the detection image with a kernel matched to the star width. On
   the first pass the width is a guess; it is measured in step 4.4 and the
   detection repeated once if the guess was off by more than 20%.
2. Mark local peaks standing more than a threshold above the smoothed noise.
   The default threshold is 4 times the noise.
3. Group connected pixels above a lower threshold into one object, and split
   an object with 2 peaks separated by a dip.
4. Flag each candidate that touches the frame edge, contains saturated
   pixels, or contains repaired pixels.

#### As built (step 2, 2026-12-10)

The smoothing kernel is a Gaussian of the star's width, and a pixel's
significance is its smoothed value over the noise the smoothing leaves.
Pixels at 2 or more belong to a source; the peak must reach 4. Peaks that
run together are divided from the top down: the lower of 2 peaks stands as
its own source only if it rises above the dip between them by 3 times the
noise and by 10% of its own height. Otherwise it is absorbed. 2 standing
sources are flagged as blended when the dip between them is at least 2% of
the lower peak.

Measured on 2026-12-10 on synthetic frames with a star width of 5.5 pixels,
the same frames `tests/find_test.cpp` draws. The test asserts looser bounds
than these figures; the figures themselves came from a one-off run and are
not stored in the repository:

| Question | Result |
|---|---|
| False sources from noise alone, peak at 4 or more | 66 to 78 per 3.1 million detection pixels, over 4 noise seeds |
| The same at 5 or more | 0 or 1 |
| Stars at about 6 times the noise | 394 of 400 found |
| Stars at about 12 times | 400 of 400 found, starting positions good to 0.51 pixel rms |
| Stars at about 100 times | 400 of 400, positions to 0.09 pixel rms |
| 2 equal stars | 1 source up to 8 pixels apart; 2 sources in 91 of 100 pairs at 9 pixels; always 2 from 11 pixels |
| A companion 10 times fainter | 1 source at 11 pixels; 2 sources at 16 pixels |

Derived from the first row: a 61-megapixel frame has 15.3 million detection
pixels, so about 350 of its sources at the default threshold are noise (72 x
15.3 / 3.1). They are kept at this stage on purpose. A real faint object
repeats from frame to frame along a track and noise does not, and the fit
in step 4 rejects what does not have a star's shape.

Pairs closer than the last 2 rows resolve are 1 source here. Telling them
apart is left to the fit, which can see a second star in what the first
leaves behind.

On the calibrated test frame (section 2), in 1.7 seconds: 9206 sources at 4
or more, 8000 at 5 or more, 5609 at 10 or more, 2063 at 50 or more; 167
flagged saturated, 804 blended, 1653 with repaired pixels, 60 on the edge.
As an independent check, the detection image was smoothed with scipy and
its local maxima at 5 or more listed (8375). Of Objectica's 8006 sources at
5 or more, 7917 (98.89%) have such a maximum within 2 frame pixels. In the
other direction, 436 of the 8375 maxima are not among Objectica's sources.
280 of those do not stand 4 times the noise above their own surroundings:
they are the outskirts of brighter stars and of the galaxy. The other 156
(1.9% of 8375) do, and lie a median 12 pixels from a source that was kept,
which is the close-pair limit above. Whether each of those is a star or a
bump in a neighbor's light was not determined.

**Saturation.** A saturated pixel holds the camera's highest value before
calibration and a different value at each pixel after it. `objectica
calibrate` applies the same arithmetic to a frame filled with the highest
raw value and records, as the `SATURATE` card, the level 99% of that
frame's pixels reach. On the test frame the level is 63223.1. Of the 2390
green pixels that were saturated in the raw frame and not repaired, 2360
(98.7%) are at or above it, and 85 green pixels that were not saturated
are too. A raw 16-bit frame without the card is taken to saturate at 65535;
any other frame has no known level until one is named.

### 4.4 The frame's star profile

Bright, isolated, unsaturated stars (a few hundred) are each fitted with a
profile whose width, elongation and orientation are free. Two profile
families are offered:

- **Moffat**: a core with broader wings, which is how stars seen through the
  atmosphere usually look (general practice).
- **Gaussian**: no wings. What Astrometrica uses.

From those fits a smooth description of the profile across the frame is
built: width, elongation and orientation as low-order polynomials in
position. A wide field does not have the same star shape in the corners as
in the center.

#### As built (step 3, 2026-12-10)

**The fit.** A profile is fitted to a source's green pixels at their own
places by weighted least squares (Levenberg-Marquardt), with each pixel's
weight taken from the noise model of section 4.2. The profile is averaged
over each pixel near the star, not sampled at its center. Repaired and
saturated pixels are left out. The fit works in the 3 numbers of the
star's quadratic form, which have no special case for a round star; width,
elongation and angle are derived from them.

**The frame's description.** The brightest clean stars of each of 8 x 6
cells of the frame (up to 12 per cell, standing 50 times above the noise
or more) are fitted with everything free. For a Moffat the frame then takes
one exponent, the median, and the stars are fitted again with it held.
Polynomials of degree 2 in position are fitted through the shapes, leaving
out stars far from the rest. If the stars turn out more than 20% wider or
narrower than the first guess, the fits restart from the width found, and
`objectica psf` finds the sources again with it.

**On synthetic stars** (mosaic frames, 400 stars per row, true width 5.5
pixels; evidence/m2/fit_synthetic_2026-12-10.txt). A ratio of 1 in the last
column means the fit's claimed uncertainty is the actual scatter.

| Star's peak over noise | Mean position error, x and y (pixels) | Scatter per axis (pixels) | Scatter over claimed uncertainty |
|---|---|---|---|
| About 12 | -0.011, +0.019 | 0.27 | 1.05, 1.03 |
| About 100 | -0.002, +0.004 | 0.042 | 1.03, 1.03 |
| About 1000 | -0.0003, +0.0009 | 0.009 | 1.03, 1.03 |

The 3 rows share one set of star positions and one noise pattern, so their
means are 1 sample and not 3. A separate run over 8 noise patterns and 8
sets of positions, 3200 stars per brightness
(evidence/m2/fit_bias_seeds_2026-12-10.txt), gave mean errors of -0.0011
and -0.0007 pixel in x and y at about 100 times the noise, and -0.0002 and
-0.0001 at about 1000. Each is within 1.5 of its own standard errors of
zero, so no bias is seen, down to about 0.001 pixel. With the shape free, stars at about 1000 gave back the true
width (5.498 against 5.5), elongation (1.200 against 1.2), angle (30.0
against 30) and exponent (3.50 against 3.5).

**On real frames** (evidence/m2/psf_four_rigs_2026-12-10.txt). One frame
per rig. The Askar frame was calibrated by Objectica; the other 3 are raw,
because no masters are registered for those rigs yet, so their hot pixels
are in the fits. Lower chi2 per pixel is better, and 1 means model and
noise are both right.

| Rig | Star width, Moffat (pixels) | Moffat exponent | chi2 per pixel, Moffat | chi2 per pixel, Gaussian | Positions differ between the 2, median (pixels) | Claimed uncertainty, median (pixels) |
|---|---|---|---|---|---|---|
| Askar-185-ASI6200 | 4.77 | 4.54 | 1.27 | 1.75 | 0.0054 | 0.0196 |
| WO-ZS-73-ASI2600 | 1.87 | 1.81 | 1.73 | 3.69 | 0.0284 | 0.0250 |
| WO-UC-108-ASI4400 | 1.76 | 3.64 | 13.72 | 14.23 | 0.0336 | 0.0047 |
| WO-UC-108-ASI2600 | 1.53 | 2.98 | 1.62 | 4.13 | 0.0413 | 0.0119 |

What this shows:

- **Moffat fits better than Gaussian on all 4 frames**, which supports
  decision 2 of section 12. On the Askar the choice hardly moves a star:
  0.005 pixel, a quarter of the claimed uncertainty.
- **The 3 shorter instruments are a different case.** Their stars are 1.5
  to 1.9 pixels wide, and the green pixels sit 1.4 pixels apart, so a star
  is sampled by very few of them. There the 2 profiles disagree about
  positions by 0.03 to 0.04 pixel. Derived, at 1.5 to 1.75 arcseconds per
  pixel (206.265 x pixel size / focal length, from each header): 0.05 to
  0.06 arcsecond. That is small against the 0.3 arcsecond or so a
  qualifying report needs, but it exceeds what the fits claim for bright
  stars, so on those rigs the claimed uncertainty of a bright star is not
  to be trusted until catalog residuals check it (build step 7).
- **On the ASI4400 frame neither profile fits** (chi2 per pixel near 14).
  The cause is not known. Candidates: the raw frame's hot pixels, a gain
  value in the header that does not describe the noise, or stars too
  narrow for any smooth profile. Open until that rig has masters and a
  calibrated frame can be tried.
- **The Askar's stars are 4.77 pixels wide, not the 5.5 of section 2**,
  which was a rougher measurement. They are rounder in the center
  (elongation 1.09) than in the corners (up to 1.32), which the
  description follows; stars scatter 0.08 pixel in width about it.
- chi2 of 1.27 on the Askar means real stars are not exactly Moffat. The
  uncertainty check of step 9 scales the claimed uncertainties by what the
  reference stars actually show.

The whole measurement takes 1.9 seconds on a 61-megapixel frame for both
families together, sky and source finding included.

**Where the description gives no shape** (found 2026-12-14). The
polynomials are fitted to the inverse of each star's shape matrix, and
nothing keeps them positive definite away from the stars that held
them. On a real frame from the 73 mm refractor, with stars 1.4 pixels
wide, they gave no shape at 1 of 81 places sampled, and the first source
there stopped the frame with an error. `shape_at` now answers with a
round star of the frame's median width wherever the polynomials give
none, `unusable_share` says over how much of the frame that is, and
`psf` and `solve` print it. A position measured there is fitted with a
shape that is only roughly right, so it is less sure than it claims;
the frame's own check against the reference stars is what catches that.

### 4.5 Measuring every source

Each source is then fitted with the profile's shape held to the frame's
description, leaving only position and flux free. Fewer free parameters means
a better position for a faint star. Bright stars are also fitted with the
shape free, as a check: where the 2 fits disagree, the source is blended or
not a star.

The fit minimizes the weighted squared difference between model and pixels,
with weights from the noise model, by the Levenberg-Marquardt method. The
curvature of that fit gives the uncertainty of the position in x and y and
the correlation between them.

Repaired and saturated pixels are excluded from the fit. A source with too
few good pixels left is flagged and not measured.

**Trailed sources.** A moving object smears along its track during the
exposure. Its model is the frame's star profile drawn out along a straight
segment, with 2 more free parameters: the segment's length and direction.
The position reported is the middle of the segment, which corresponds to
mid-exposure. Stars are fitted untrailed; the trailed model is used where a
later stage asks for it, or where an untrailed fit leaves a streak-shaped
residual.

**Aperture flux** is also measured for every source, as a simple sum inside a
circle with the sky taken from a ring around it. It is a cross-check on the
fitted flux and what gets reported to the MPC as `photAp` when the aperture
value is the one used.

#### As built (step 4, 2026-12-10)

**Every source** is fitted with the frame's shape at its place held, and
position and flux free. Sources standing 30 times above the noise or more
are also fitted with their own shape free. If that shape is more than 25%
off the frame's in width or elongation the source is flagged. If it is
stretched to 1.5 times the frame's elongation or more, the trailed model is
tried, and kept when it lowers chi2 by 25 or more and the trail is at least
half a star width long. A streak longer than 40 star widths is not tried:
it is a satellite or an aircraft, and the first version spent minutes on
one frame fitting such streaks.

**A trail** is the frame's star shape averaged over points along a segment,
no further apart than half the star's width. Only pixels within 3 star
widths of the segment are fitted.

**The aperture sum** takes the measured pixels within 2 star widths, with
edge pixels counted by the share of them inside the circle, and the local
sky from the median of a ring 4 to 6 widths out. On a mosaic only the green
pixels are there to be summed, so their mean is scaled to the circle's
area. Its sky is the ring's, not the mesh's, so the 2 fluxes are
independent in that respect.

**On synthetic frames** (`tests/measure_test.cpp`, `tests/fit_test.cpp`):
144 stars measured with no flags, positions scattering by what is claimed;
the aperture flux equal to the share of the profile inside the aperture
within 2%; 5 trails of 20 pixels recovered to within 1 pixel in length, 2
degrees in direction and 0.2 pixel at the middle; no star called a trail.

**On real frames.** NGC 891, Askar-185-ASI6200, 2026-11-03, calibrated here
(evidence/m2/extract_five_frames_2026-12-10.txt). Frame 6 is the test frame
of section 2.

| | Frame 4 | Frame 6 | Frame 9 |
|---|---|---|---|
| Sources found | 9543 | 9206 | 9357 |
| Measured | 9466 | 9150 | 9311 |
| Star width at the center (pixels) | 4.26 | 4.71 | 5.12 |
| Median position uncertainty claimed, sources at 50 times the noise or more (pixels) | 0.037 | 0.040 | 0.044 |
| The same for sources at 5 to 10 times (pixels) | 0.567 | 0.626 | 0.675 |
| chi2 per pixel, median (1 is right) | 1.02 | 1.01 | 1.02 |
| Aperture flux over fitted flux, median | 0.995 | 0.994 | 0.996 |
| Own shape differs from the frame's, of those checked | 114 of 2918 | 113 of 2874 | 124 of 2900 |
| Fitted better by the trailed model | 17 | 20 | 25 |

Frame 6 takes 2.9 seconds from pixels to table. Derived for frame 6: a
Moffat of exponent 4.54 holds 0.990 of its light within 2 widths, so an
aperture-to-fitted ratio of 0.994 is what the profile predicts to within
half a percent. What the 17 to 25 sources per frame that prefer the
trailed model are (galaxies, close pairs, real movers) was not examined.

**Do the claimed uncertainties hold?** Frames 4 and 9 point at the same
place 41 minutes apart. 6931 clean sources were matched, a cubic map from
one frame to the other was fitted through the bright ones, and what is left
was compared with the 2 claimed uncertainties combined
(evidence/m2/repeatability_2026-12-10.txt). A ratio of 1 means the claim
is right; above 1, the positions scatter more than claimed.

| Peak over noise | Stars | Scatter of the difference, x and y (pixels) | Claimed for the difference (pixels) | Scatter over claimed |
|---|---|---|---|---|
| 5 to 10 | 2010 | 0.585, 0.666 | 0.583 | 1.08 |
| 10 to 20 | 1438 | 0.289, 0.328 | 0.299 | 1.04 |
| 20 to 50 | 1294 | 0.145, 0.158 | 0.149 | 1.04 |
| 50 to 100 | 634 | 0.067, 0.086 | 0.070 | 1.10 |
| 100 to 200 | 417 | 0.047, 0.058 | 0.040 | 1.29 |
| 200 to 500 | 324 | 0.035, 0.049 | 0.023 | 1.83 |
| 500 and up | 138 | 0.025, 0.039 | 0.012 | 2.62 |

Up to 100 times the noise the claims hold to within 10%. Brighter than
that the scatter stops falling: something other than photon noise sets a
floor. Derived from the last row, taking the excess over the claim in
quadrature and dividing by the square root of 2 for 1 frame: about 0.016
pixel in x and 0.026 in y, which at 0.60 arcsecond per pixel is 0.009 and
0.016 arcsecond. The air above the telescope, the cubic map and the star
model are all candidates and were not separated. Step 9 adds such a floor
to the claimed uncertainty, measured per frame from the reference stars.

Fluxes of the same stars in the 2 frames differ by a constant factor of
1.054 and scatter about it by 1.7%, against 1.5% claimed.

**Two of the 5 frames tried are doubled.** In frames 5 and 7 every star
appears twice, about 46 pixels apart: 387 and 244 pairs of bright sources
share one separation, where a clean frame's fullest bin holds 2 or 3
(evidence/m2/doubled_frames_2026-12-10.txt). They hold 25696 and 19806
sources against about 9300, of which 29% and 24% are flagged blended
against 9%. Their headers, and frame 6's, also point 0.3 to 0.5 degree of
right ascension away from frames 4 and 9. The telescope evidently moved
during and between those exposures. `objectica extract` now prints a
warning when more than 20% of a frame's sources are blended, which catches
both. A proper test of whether a frame is fit to measure belongs to step 9.
(Step 9's test found frame 8 doubled as well, with its second image 26.7
pixels away; it was counted among the clean frames here. See "As built
(step 9)" in section 8.)

**Not done here.** Sources that run into each other are fitted one at a
time, so a neighbor's light biases each; they carry the blended flag. A
joint fit of such groups is left for later.

### 4.6 What a source record holds

| Field | Meaning |
|---|---|
| `x`, `y` | Position in full-resolution pixels. (0, 0) is the center of the first stored pixel |
| `sigma_x`, `sigma_y`, `rho` | 1-sigma uncertainty of the position and the correlation between the 2 axes |
| `flux`, `sigma_flux` | Fitted flux in camera units, and its uncertainty |
| `aperture_flux`, `sigma_aperture`, `aperture_radius` | The cross-check sum, its uncertainty, and the circle it used |
| `peak_snr` | Peak height over noise |
| `fwhm`, `elongation`, `angle` | Shape, from the free fit where one was made, else the frame's description |
| `trail_length`, `trail_angle` | For a trailed fit; zero otherwise |
| `chi2` | How well the model fitted, per degree of freedom; 1 is right |
| `pixels` | How many pixels the fit used |
| `flags` | 1 edge, 2 saturated, 4 has repaired pixels, 8 blended, 16 trailed, 32 not measured, 64 own shape differs from the frame's, 128 aperture incomplete |

The list is written by `objectica extract -o` as a FITS binary table named
`SOURCES`, all columns as 64-bit reals but `pixels` and `flags`. The file's
primary header carries the frame's own cards, so the table says by itself
when and where its frame was taken, plus `OBJPSF`, `OBJBETA`, `OBJFWHM`,
`OBJTHRES`, `OBJSKY`, `OBJNOISE`, `OBJEGAIN` and `OBJNSRC` for how it was
made.

## 5. Reference stars

The solver and the photometry need catalog stars for the field: position,
proper motion, and brightness in 3 bands, from Gaia DR3.

They are reached through one interface, so where the catalog lives is a
matter of configuration:

    stars = catalog.cone(center, radius, faintest magnitude, date)

It returns each star's position moved by its proper motion to the date of the
frame, the uncertainty of that position at that date, the 3 magnitudes, the
Gaia identifier and quality flags. Parallax is not applied; for all but the
nearest stars it is a few thousandths of an arcsecond (general knowledge).

Which catalog source, and its location on disk, is a setting: in the
observatory file now, and on the data page of the web interface once that
exists (requirement R-608).

### What is on this machine

**Observed:** `/astronomy/astro/databases/Gaia-DR3` holds 16 files totaling
41 GB, named `gdr3-1.0.0-NN.xpsd`. Their headers identify them as PixInsight
point source database files, version 1.0, created with PixInsight's library.
Each covers a magnitude range (the 16th covers 21.05 to 25.59 and holds
43507833 sources), compressed, with a spatial index. The header carries
"Copyright (c) 2022 Pleiades Astrophoto. All Rights Reserved" alongside the
Gaia acknowledgement. (That line is quoted from the file's own header, read
on this machine.)

So the Gaia data here is in PixInsight's own format, and Objectica should not
read it:

- No public specification of the format was found. PixInsight publishes one
  for its image format, XISF, and none for this.
- The format is implemented in PixInsight's class library, whose license
  (version 3.0, dated 25 November 2026) grants use "for that purpose only",
  the purpose being PixInsight extensions. It forbids using or linking the
  code in any application "that is not a PixInsight Extension, or that is
  designed to run, in whole or in part, without PixInsight", and forbids
  translating or porting it `[pcl:license]`.
- Its section 12 allows exceptions by "explicit written permission from the
  Licensor". Without that, working the layout out from that source is the
  use the license excludes. The source was not opened for this project.

Three other folders are present (`Gaia-DR3SP` at 64 GB, `APASS` at 3.5 GB,
`XMARS` at 1.8 GB), in the same family of formats, and are not needed for
milestone 2.

### Sources Objectica can use

Researched on 2026-12-10. Sizes marked derived were summed from directory
listings.

| Source | Size on disk | Needs the network when solving | Format | Terms |
|---|---|---|---|---|
| **GRAPPA3E**, a compact copy of Gaia EDR3 from the Paris observatory's IMCCE | About 55 GB to download (derived), "around 88Go on disk" unpacked `[grappa:doc]` | No | Documented: 1 file per square degree, 61202 files, records of 52 bytes | "These data and information are free of use" `[grappa:doc]`; Gaia's own terms apply beneath |
| **ESA's Gaia archive, queried online** | None, beyond a cache | Yes | A documented query service returning plain text; a test query for this project returned stars with position, proper motion and 3 magnitudes `[esa:tap-test]` | ESA's terms; the service is "not designed to support operational dependencies" `[esa:terms]` |
| ESA's full Gaia DR3 download | 753 GB compressed, in 3386 files (derived) | No | Documented text tables of 152 columns | ESA's terms |
| ATLAS-REFCAT2 | 47 GB compressed (derived) | No | Documented | CC BY 4.0; positions from the older Gaia DR2 |
| astrometry.net's index files | Not established | No | Built for solving, from Gaia DR2; not a complete catalog | Not established |

Notes:

- GRAPPA3E holds all 1811709771 sources of Gaia EDR3 with position, proper
  motion, their uncertainties, and the 3 magnitudes, at epoch 2016.0
  `[grappa:doc]`. EDR3 is the early release of DR3; that DR3 kept EDR3's
  positions and these magnitudes unchanged is general knowledge, not checked
  against a saved source. The MPC's list of catalogs has an entry for it,
  `Gaia3E`, separate from `Gaia3` `[mpc:valid-ades-values]`.
- It is organized by declination band, and bands can be fetched singly. A
  northern site does not need the far southern sky.
- ESA's license page today labels Gaia data CC BY-NC 3.0 IGO, with commercial
  use needing ESA's permission `[esa:license]`. That concerns redistributing
  the data and commercial users. Objectica reads the data on the observer's
  machine and redistributes none of it.
- The CDS VizieR service, which Astrometrica uses, was unreachable on the day
  of the research and so is untested.

Sources for this section, saved on 2026-12-10 with checksums:
`[pcl:license]` https://gitlab.com/pixinsight/PCL/-/raw/master/LICENSE;
`[grappa:doc]` the documentation PDF in
https://ftp.imcce.fr/pub/catalogs/GRAPPA3E/;
`[esa:terms]` https://www.cosmos.esa.int/web/esdc/terms-and-conditions;
`[esa:license]` https://www.cosmos.esa.int/web/gaia-users/license;
`[esa:tap-test]` a query to https://gea.esac.esa.int/tap-server/tap/sync;
`[mpc:valid-ades-values]` as in the requirements.

### As built (step 5)

Built on 2026-12-10 as the `obj_catalog` library and the `objectica catalog`
command. GRAPPA3E (step 5a) was built later; see "As built (step 5a)"
below.

**The interface.** `Reference_catalog::cone` takes a center, a radius, the
faintest G magnitude and a date, and returns the stars brightest first. Each
carries its position at that date, the uncertainty of that position, its
proper motion, the 3 magnitudes, the Gaia identifier and marks. `mpc_name()`
gives the name that goes into reports, `Gaia3` for this source.

**Proper motion** is applied along a great circle from the catalog's epoch
(2016.0, read from the catalog's own column), so it holds at the poles. The
uncertainty at the date is the catalog's position uncertainty and its proper
motion uncertainty times the years elapsed, added in quadrature; the
catalog's correlations between them are not used. A star with no proper
motion in the catalog stays at its 2016.0 position and is marked.

**Marks** on a star: no proper motion, no color (BP or RP missing), the
catalog's own duplicated mark, and a poor fit, meaning Gaia's RUWE figure
above 1.4. RUWE says how well a single star's motion fits Gaia's
observations, and a high value suggests a double star; the 1.4 limit is
general knowledge, not tied to a saved source. Marked stars are returned,
and the solver decides what to leave out.

**The cache.** A fetched field is stored as one text file holding the
catalog's rows at the catalog's epoch, so one file serves any date. A
request is served from a stored field that contains it with 0.01 degree to
spare, the allowance for stars that crossed the edge since 2016. A fetch is
0.1 degree wider than the request and reaches magnitude 19, so the other
frames of a sequence find it on disk. Files are written whole or not at all.

**The service is off by default** (requirement R-813). The `catalog` section
of the observatory file sets `online`, the service address, the cache
folder, the margin, the depth and the timeout. With `online` unset, a field
the cache lacks is refused with a message naming the setting, and nothing is
sent. A request holds 4 form fields (the query and 3 protocol words) and a
User-Agent of `objectica/<version>`; a test checks the form.

**A cut-short answer is refused.** The text format returned carries no mark
when a service truncates a table, so the count of stars is asked first and
the table must match it. A field that fails is not stored.

**What ESA's service did on 2026-12-10** (observed; responses saved under
`evidence/m2/`, cone of 1.0 degree at the NGC 891 field unless noted):

| Query | Result |
|---|---|
| Magnitude limit 19 written `phot_g_mean_mag<=19.0` | HTTP 408 after 62 s |
| The same to magnitude 17 | HTTP 408 after 62 s |
| The same to 19 as a background job | aborted by the service after about 51 s |
| The same to 19 with the cone written with `DISTANCE` | HTTP 408 after 62 s |
| No magnitude limit | 49510 rows in 17.5 s |
| Limit 19, cone of 0.3 degree | 2107 rows in 4.5 s |
| Limit written `phot_g_mean_mag+0<=19.0` | 23141 rows in 14.2 s |

The last form returned the same 23141 stars as filtering the unlimited
answer locally, and is the one used. Why the plain form is slow was not
established; that the service then prefers its magnitude index over its sky
index is a guess. This is 1 field on 1 day.

**On a real frame** (the calibrated NGC 891 frame 6, 2026-11-03): the field
taken from the header was 1.053 degrees in radius; the fetch (1.163 degrees
to magnitude 19, 30880 rows, 7.5 MB on disk) took 19 s; the same request
again took 0.27 s from the cache. It returned 9750 stars to magnitude 17, of
which 101 have no proper motion, 60 no color, 16 the duplicated mark and
748 a poor fit. The median position uncertainty at the frame's date is
0.81 thousandths of an arcsecond, far below what a frame can measure. An
independent script recomputed the cone from the cached rows with a
first-order formula: the same stars but 1 at the edge (0.08 arcsecond
outside the rounded radius the script was given), and positions within 0.33
thousandths of an arcsecond.

**Limits.**

- A dense field can exceed what the service returns within its 60 s limit.
  The request then fails with a message; it is not split into smaller cones.
  Fields in the Milky Way were not tried.
- The catalog stars were not compared with star positions in a frame; that
  is step 6.
- Parallax is not applied (section 5, above).
- The cache is never pruned or refreshed. Gaia DR3 is a fixed release, so a
  stored field does not go stale.

### As built (step 5a)

Built on 2026-12-11, after step 9: GRAPPA3E as a second source behind the
same `Reference_catalog` interface, with no network needed once it is on
disk.

**The files.** GRAPPA3E is 1 file for each square degree of sky, in
directories named for the declination plus 90, with 1 file for each polar
cap. Each star is a 52-byte record whose layout the catalog's documentation
gives `[grappa:doc]`. The reader works out which files a field's cone
touches, reads them, and passes the rows to the same code that moves stars
to the frame's date and selects the cone for the Gaia cache. A file that is
missing or not a whole number of records is an error that names the file
and the archive it comes in; a field is never served from part of the sky
it covers.

**Choosing it.** `--grappa <folder>` on `catalog` and `solve`, or
`"source": "grappa3e"` with `"grappa3e_dir"` in the observatory file's
`catalog` section, which makes it the catalog every command uses. The
MPC's name for it is `Gaia3E`, and that is what is written with a solution.

**Getting it.** The catalog comes as 10 archives by declination, 4.3 to
6.1 GB each. `objectica catalog --grappa-bands` lists them and what is
installed. `objectica catalog --grappa-fetch <dec>` downloads the archive
that covers a declination, continuing a download that was cut short,
checks the size against the server's, unpacks it by running a 7-Zip
program if one is installed, and removes the archive. It runs only when a
person types it, states the size first, and sends nothing but the request
(requirement R-813). 7-Zip is run as a separate program and not linked.

**Against ESA's archive** (observed; `grappa_vs_esa_2026-12-11.txt` and
`grappa_records_2026-12-11.txt`). The northern archive, 6098450059 bytes,
unpacked to 8.8 GB in 16921 files. For the NGC 891 field of step 5, 1
degree in radius to magnitude 19:

| | |
|---|---|
| Stars from GRAPPA3E, and from the ESA cache | 22731 and 22767 |
| In both | 22730 |
| Position at the frame's date, largest difference | 18 millionths of an arcsecond |
| BP and RP magnitudes, largest difference | 0.0001 |
| G magnitude, largest difference, and median | 0.0255 and 0.0001 |
| Marks (no proper motion, no color, duplicated, poor fit) | the same on every star |
| Time to list the field | 0.18 second, from 12 files |

The 37 stars only ESA gives are all between G 18.98 and 19.00, and the 1
only GRAPPA3E gives is at 19.00: stars the difference in G carries across
the limit. A separate script read 175898 records with numpy by the
documented layout, sharing no code with the program. All 30880 of the
ESA rows are there, positions agree within 4 millionths of an arcsecond at
the catalog's epoch, and G differs by more than 0.001 for 2669 of them. I
take that to be the correction to G that the full third release applied
and the early one left to the user; that is from general knowledge of the
2 releases and was not checked against a saved source.

**One thing the documentation does not say.** RUWE, the mark of a poor
astrometric fit, is held in tenths with the rest cut off, not rounded: for
30515 stars the stored value is never above ESA's and up to 0.1 under it.
Read as written, 150 stars of 1330 with a RUWE over 1.4 were not marked.
The reader takes the middle of what a stored value can mean, and the mark
is then the same as ESA's on every star.

**On real frames** (observed, `solve_grappa_runs_2026-12-11.txt`). The NGC
891 table solves to the same figures from GRAPPA3E as from the ESA cache:
6932 stars fitted, the same middle to a millionth of a degree, zero point
27.929. With the catalog on disk the frames that had no cached field could
be tried, all raw but the first 3 rows:

| Rig and field | Sources | Stars fitted | Floor added, arcsecond | Limiting G | Seconds, pixels to solution |
|---|---|---|---|---|---|
| Askar 185, NGC 891 frames 4 and 9 (calibrated) | 9543, 9357 | 7162, 6946 | 0.017, 0.018 | 18.25, 18.23 | 4.5, 4.3 |
| Askar 185, 8 other fields in clear light | 3528 to 23263 | 1189 to 11581 | 0.011 to 0.035 | 17.43 to 18.85 | 3.7 to 7.0 |
| Askar 185, 3 fields through the narrowband filter | 45333 to 69165 | 3116 to 7694 | 0.014 to 0.019 | 16.14 to 16.74 | 14.7 to 30.8 |
| UC 108 with ASI4400, IC 1805 | 13187 | 9488 | 0.120 | 16.09 | 5.8 |
| UC 108 with ASI2600, NGC 7000 | 24296 | 16437 | 0.041 | 17.22 | 4.3 |
| ZS 73 with ASI2600, NGC 7000 | 18700 | 12704 | 0.076 | 16.20 | 8.2 |

All 18 solved, every one with distortion to order 3. The ZS 73's lens moves
a corner pixel by 36 pixels and the UC 108's by 4 to 10. The floors of the
3 short rigs are 0.03 to 0.07 pixel (derived from their pixel scales of
1.49 to 1.76 arcseconds), like the Askar's 0.025, so their stars under 2
pixels wide do not measure worse in pixels.

**A fault this found.** The UC 108 frame of NGC 7000 was at first not
solved: all 300 of its brightest sources were saturated, and the first
test of a transformation looked at those 300 alone and had nothing clean
to fit. It now goes on down the list until it has as many clean sources.
A test with 450 saturated sources holds that.

**Limits.**

- Only the northern archive was fetched, so nothing south of +38 degrees
  was tried, and the fetch command's own unpacking was not run: this
  machine has no 7-Zip program, and the archive was unpacked for these
  tests with a Python library. The download, its continuation and the
  size check were run against the server's 1 MB example file
  (`download_check_2026-12-11.txt`).
- The ASI4400's brightness scale is poor on its raw frame: the stars are
  off by 8.2 times their claimed flux errors and the check adds a floor of
  0.36 magnitude. That is the camera whose star profile no model fitted in
  step 3. Its positions are not affected in the same way (floor 0.12
  arcsecond, 0.07 pixel).
- The raw frames were not calibrated, so their hot pixels are among the
  sources. The narrowband frames show it most.
- G in GRAPPA3E is the early release's. A zero point from it can differ
  from one from the full release by a few thousandths of a magnitude; on
  the NGC 891 frame it did not, to 3 decimals.
- Parallax is not applied, as with the Gaia cache.
- The catalog's other files (radial velocities, cross-matches, variable
  stars) are not read.

## 6. Plate solving

### 6.1 The starting guess

Assembled by the `hint` library from the sources in the architecture,
section 7: field center with a radius of uncertainty, pixel scale with a
tolerance, rotation if known, and whether the image is mirrored if known. For
a frame of a sequence that already has 1 solved frame, the guess is that
frame's solution, which is nearly exact.

### 6.2 Finding the match

The brightest 50 to 100 measured stars are matched against the brightest
catalog stars in the guessed area by comparing small groups of stars. The
shape of a triangle of stars (its side ratios) does not depend on scale,
rotation or position, so triangles that agree between the 2 lists vote for
the transformation that maps one onto the other. The transformation with a
clear majority is taken, then tested by how many of all the measured stars
land on a catalog star under it. Knowing the pixel scale to about 1% prunes
most false triangles before they vote.

If no transformation wins, or no guess of the field center exists, the source
list is handed to astrometry.net's `solve-field` as a separate program, which
solves from a list of positions with no guess at all. If that is not
installed or also fails, the frame is reported unsolved. Nothing is assumed.

### 6.3 Refining the solution

1. With the matched stars, fit a linear solution: a tangent-plane projection
   with scale, rotation and shear.
2. Match all measured stars to the catalog under it, within a radius that
   tightens each round.
3. Fit the distortion: polynomial corrections of selectable order, 2 to 5,
   in the SIP convention that most astronomy software reads. Stars are
   weighted by their combined measurement and catalog uncertainty, and stars
   far from the fit are set aside.
4. Repeat 2 and 3 until the set of stars stops changing.

The order used is lowered automatically when there are too few stars to
support it, or when the stars show no distortion of that order ("As built
(step 7)" below gives both rules), and the result says which order was
used and why.

Atmospheric refraction and the aberration of starlight shift all stars in a
small field nearly alike, and the remainder varies smoothly, so the fitted
scale and distortion terms absorb them (general practice). No separate
correction is applied, and the MPC asks for none.

### 6.4 What a solution holds

| Field | Meaning |
|---|---|
| Projection terms | Reference point on the sky and on the frame, the linear matrix, the distortion polynomials and their inverses |
| `scale`, `rotation`, `mirrored` | In familiar terms, for display and for the next frame's guess |
| `stars_matched`, `stars_used` | How many catalog stars were found, and how many survived rejection |
| `order_used` | The distortion order, and why if it was lowered |
| `rms_ra`, `rms_dec` | Scatter of the reference stars about the fit, in arcseconds |
| Per-star residuals | For display as vectors, and for spotting patterns the fit has missed |
| Covariance | The solution's own uncertainty, so the uncertainty it adds at any pixel can be computed |
| `hint_source` | Which guess led to the solution |

The solution is written into the calibrated frame's header as standard
keywords (requirement R-207) and kept with the source list.

### 6.5 When a solution is refused

A solution is reported as failed, with the reason, when fewer than a minimum
number of stars remain, when the scatter exceeds a limit, when the fitted
pixel scale is outside the tolerance of the guess, or when under half of the
bright measured stars match anything. A frame without a solution produces no
measurements.

### As built (step 6)

Built on 2026-12-11 as the `obj_solve` library and the `objectica solve`
command: sections 6.1 to 6.3 as far as the linear fit. Distortion, the
refusal rules of 6.5 in full, and writing the solution into the frame are
step 7. The fallback to astrometry.net is not built.

**The guess** is a field center, a pixel scale with a tolerance (3% unless
stated), and optionally a rotation and whether the frame is mirrored. The
command takes the center and the scale from the frame's header, which the
source table carries, or from the command line. No `hint` library exists
yet: with 1 source of guesses there is nothing to collect. A frame with no
pixel scale is reported unsolved.

**Triangles.** The 60 brightest sources and the brightest catalog stars of
the guessed area form triangles; the catalog list is longer in proportion to
the area it covers over the frame's, since it does not know where the frame
is. Triangles are compared by the ratios of their sides within 0.005, and a
pair is kept only if it implies a pixel scale within the tolerance. Each
pair kept gives a rotation and a shift, and the pairs are counted in bins of
those. The 3 fullest are tried in order.

**The test of a transformation** is the linear fit itself. The 300
brightest sources are matched to bright catalog stars within a wide radius,
a linear solution is fitted, and the matching is repeated with every source
and every star. A solution is accepted when the sources that land on a star
number at least 12 and at least 10 times what chance would put there, given
how dense the catalog is and how wide each source's radius.

**Each source has its own matching radius**: 3 times its position
uncertainty and the scatter the fit leaves unexplained, added in quadrature,
and never under 0.3 arcsecond. A single radius for all sources either cuts
faint stars, whose positions are uncertain, or admits wrong matches for
bright ones. The unexplained scatter is measured each round: it is the amount that, added to every
star's own uncertainty, accounts for the residuals at their median. It is
reported, and it is where distortion not yet fitted shows up.

**The fit** is weighted least squares on the tangent plane, with the
tangent point moved until it is the image of the frame's middle pixel.
Saturated, blended, trailed and edge sources are matched and listed but
kept out of the fit, and so are catalog stars with no proper motion, the
duplicated mark or a poor fit. The rounds stop when the set of stars fitted
no longer changes, when no corner of the frame moves by a thousandth of an
arcsecond, or after 20.

**Terms.** The rotation reported is the direction of the frame's y axis on
the sky, from north through east. A frame is called mirrored when east is
clockwise from north as stored, x to the right and y upward.

**On the real frame** (calibrated NGC 891 frame 6 of 2026-11-03, 9215
sources, the Gaia field cached on 2026-12-10 with 29509 stars to magnitude
19; all observed, saved in `evidence/m2/solve_runs_2026-12-11.txt`):

| | |
|---|---|
| Triangle pairs alike in shape | 21428 |
| Pairs agreeing on the transformation taken, and on the next best | 5345 and 11 |
| Frame middle | RA 35.276676, Dec +42.309659, which is 38.3 arcseconds from the header's pointing |
| Pixel scale | 0.59699 arcsecond, 0.32% under the header's 0.5989 |
| Rotation | -88.387 degrees, not mirrored |
| Sources on a catalog star | 7536; chance would put 16.5 there |
| Clean stars fitted | 6367, in 16 rounds |
| Scatter of the stars fitted | 0.310 arcsecond in RA, 0.363 in Dec |
| Unexplained scatter | 0.258 arcsecond |
| Time, reading the table and the cache included | 0.85 second |

With the guess moved to 392.5 arcseconds from the truth, the solution is
the same to every digit printed. With a pixel scale of 0.65 stated (8.9%
off, derived) the frame is refused in 2.1 seconds. With the catalog cut at magnitude
15 the middle moves by 0.012 arcsecond (derived from the 2 printed
positions) and the fit stops at the limit of 20 rounds.

**An independent refit.** astropy's `fit_wcs_from_points`, given the same
6367 stars with catalog positions recomputed from the cached rows, puts the
frame's middle within 0.005 arcsecond of Objectica's (derived), finds the
same scale, and leaves the same scatter of 0.310 and 0.363. Its rotation
differs by 0.011 degree; its fit is unweighted and Objectica's is not. This
checks the projection and the fit, not the matching: it was given
Objectica's matches. The matching rests on 7536 sources each within its
radius of a star where chance gives 16.5.

**The scatter is distortion.** A third-order polynomial in x and y, fitted
to the residuals of the 1148 clean stars brighter than magnitude 15.5,
brings their scatter from 0.190 and 0.276 arcsecond down to 0.036 and 0.027
(the saved check script; orders 4 and 5 add nothing). 0.03 arcsecond is
0.05 pixel. Step 7 fits that polynomial as part of the solution.

**Limits.**

- The corners go unmatched. Of the measured sources within 4000 pixels of
  the middle 92% are matched (derived: 6195 of 6768); from 4000 to 5000,
  66%; beyond 5000, 7% (27 of 401). The distortion there exceeds the matching radius, so the linear
  solution describes the inner frame and must not be used for measurements.
  The command says that distortion is not fitted.
- The rounds converge slowly: 16 on this frame, and the limit of 20 with a
  shallower catalog. Stars near the edge of their radius move in and out as
  the fit shifts against the distortion.
- The 2 doubled frames of the sequence (frames 5 and 7, section 4.5) are
  not solved: 11 and 148 sources land on a star and 0 and 9 of them are
  clean. Nearly all their sources are blended. Whether a doubled frame
  should ever be solved is a question for the frame-quality test of step 9.
- Tried on 1 field with 1 rig. The other 3 rigs have no cached catalog
  field and were not tried; their stars are under 2 pixels wide and their
  lenses may distort more than the 0.005 the triangles allow.
- When the guess is far more uncertain than the frame is wide, the catalog
  list for the triangles is capped at 300 stars and holds a smaller share
  of the frame's stars. Not tried beyond 0.25 degree.

### As built (step 7)

Built on 2026-12-11: the distortion fit of section 6.3, the refusals of
6.5, and the writing of the solution. It removes 2 of step 6's limits: the
corners are matched, and the rounds no longer run to their cap on this
frame. The astrometry.net fallback and the `hint` library are still not
built, and a solved frame's solution is not yet the next frame's guess.

**The fit.** Each coordinate on the tangent plane is fitted as a polynomial
in the pixel offsets from the frame's middle, by the same weighted least
squares as before. Its linear terms are the matrix and the rest, taken back
through the matrix, are the distortion in pixels. The first 2 rounds are
linear; from the third the polynomial is fitted and the matching repeated
under it, so stars the linear solution left out at the corners come in.

**The keywords** are the SIP convention's, checked against its
specification (saved under `evidence/sip/`), which defines the distortion
in these words: "We define u, v as relative pixel coordinates with origin
at CRPIX1, CRPIX2." The quadratic and higher terms are added to u and v
before the matrix is applied. The specification calls its reverse
polynomials "only an approximation". Objectica writes them, 2 orders above
the forward ones, for software that wants them, and does not stop at them
itself: its own sky-to-pixel step repeats until it closes to a millionth of
a pixel.

**The order** asked for is 3 unless stated, and 2 rules can lower it.

- *The stars must be able to hold it*: 5 clean stars for each term of the
  polynomial (50 for order 3), in at least 7 of the frame's 9 parts, 3 by
  3. Otherwise the order falls, to none if the stars are on one side.
- *The stars must show it*: the order used is the lowest that fits them as
  well as every order up to the one asked for. Adding terms always lowers
  the weighted sum of squares, by about 1 for each term in each coordinate
  when there is nothing real to follow; a fall beyond that by 5 standard
  deviations is taken as real. This rule was added after the invented
  frame of the workflow test, which has no distortion and 64 clean stars,
  came back from an order 3 fit uncertain by 0.264 arcsecond at its worst
  corner. Under the rule it gets a linear fit, uncertain by 0.041 there
  (observed, `solve_distortion_invented_field_2026-12-11.txt`).
  `--fixed-order` turns the rule off.

The solution states the order used and, when it is not the one asked for,
which rule lowered it.

**The solution's own uncertainty** is kept as the covariance of the
polynomial's coefficients, and `solve` prints what it comes to at the
middle and at the worst corner. On 40 invented fields at each of 2 orders
the real error was 0.81 to 0.92 of the stated one (derived by the saved
program; under 1 means the statement errs on the safe side). The
covariance lives in the solution in memory. It is not written to the
header, where it would take 55 numbers at order 3; where it is kept is a
question for step 9.

**Refusals**, each with its reason in words. A refused solution is written
nowhere.

| Rule | Limit |
|---|---|
| Too few clean stars | 12, as before |
| Too few matches to rule out chance | 10 times what chance gives, as before |
| Scatter beyond the stars' own uncertainties | 0.25 pixel (`--max-scatter`) |
| Fitted pixel scale against the guess | the guess's tolerance, 3% unless stated |
| Bright sources on a star | half of the 300 brightest |

The scatter limit is on the unexplained part and in pixels, so that a deep
frame is not refused for its faint stars and the limit means the same on
every rig. 0.25 pixel is a first value, not a measured one.

**Writing.** `solve --write` records the solution in the source table's
header and `--frame <file>` in a frame's, in place. Every keyword of any
plate solution already there is removed first, the older CDELT and CROTA
forms and another program's SIP terms included, so no part of an old
solution contradicts the new. The frame must have the size the sources
were measured on and the same `DATE-OBS`. Beside the standard keywords go
Objectica's own: the catalog by its MPC name, the date the star positions
were moved to, the star counts, the scatter, and the order. `objectica
frame` shows a solution a header holds.

**On the real frame** (the frame and catalog field of step 6; observed,
saved in `evidence/m2/solve_distortion_runs_2026-12-11.txt`). Lower is
better in every row but the counts.

| | Linear (`--order 1`, let through) | Order 3 (the default) |
|---|---|---|
| Sources on a catalog star | 7536 | 8248 |
| Clean stars fitted | 6367 | 6932 |
| Rounds | 16 | 6 |
| Scatter of the stars fitted, RA and Dec | 0.310 and 0.363 arcsecond | 0.226 and 0.217 |
| Unexplained scatter | 0.258 arcsecond (0.43 pixel) | 0.050 (0.084 pixel), which is the floor it is never taken below |
| Of the 300 brightest sources, on a star | 252 | 291 |
| Solution's uncertainty, middle and worst corner | 0.0038 and 0.0109 arcsecond | 0.0021 and 0.0104 |
| Time | 0.96 second | 0.71 second |

The distortion moves a pixel by up to 7.28 pixels, at the corners. The
linear solution is refused by default for its scatter, 0.43 pixel against
the limit of 0.25. The scatter of the stars fitted at order 3 is mostly the
faint stars' own: with the catalog cut at magnitude 15 it is 0.029 and
0.022 arcsecond for 914 stars.

Asked for order 2, the fit changes nothing (unexplained 0.260 arcsecond,
27 rounds): this lens's distortion is of third order. Asked for order 5,
order 4 is used, since the stars show a fourth-order term and nothing
beyond; it moves the stated corner uncertainty from 0.0104 to 0.0162
arcsecond and leaves the scatter where it was, so 3 stays the default.
With the catalog cut at magnitude 13, 120 clean stars still carry order 3,
and the frame's middle moves by 0.011 arcsecond (derived from the printed
positions) with a stated corner uncertainty of 0.046. With the guess 383
arcseconds off the solution is the same to every digit printed. The wrong
scale and the 2 doubled frames are refused as in step 6. A frame taken 17
minutes earlier (derived from the 2 times printed), and a bad pixel map
that states no time, were both refused as places to write.

**An independent reading** (`solve_distortion_check_2026-12-11.txt`).
astropy, given the frame Objectica wrote, puts every one of the 8248
matched sources within 0.0001 arcsecond of where Objectica put it. The
polynomials evaluated from the keywords by the specification's formulas,
with no library between, move a pixel by up to 7.28 pixels, and the
reverse polynomials alone return a pixel to within 0.00001 of where it
started. This checks that the keywords say what the fit found; it does not
check the fit against anything but the catalog it was fitted to.

**What is left** for the 1300 clean stars brighter than magnitude 15.5:
0.034 arcsecond of scatter in RA and 0.026 in Dec, 0.05 pixel, against
0.190 and 0.276 before. It is flat across the frame: the median residual
is 0.026 to 0.030 arcsecond in every ring out to 5000 pixels and 0.036 in
the corners (57 stars). A further polynomial of order 7 on those residuals
takes off 0.002. Matching is now even as well: 90% of measured sources
within 5000 pixels of the middle and 89% beyond (356 of 401), where the
linear solution matched 7%.

astropy's own unweighted fit of the same order to the same stars differs
from Objectica's by 0.012 to 0.030 arcsecond at the corners and 0.009 at
the middle. That is 1 to 3 times the corner uncertainty Objectica states.
Its fit gives a faint star the weight of a bright one, which may account
for it; I did not test that.

**Limits.**

- Still 1 field on 1 rig. The other rigs have no cached catalog field.
- The unexplained scatter sits at its floor of 0.05 arcsecond, so this
  frame does not say how far below that the truth is. The bright stars'
  0.03 arcsecond suggests it is lower. The floor makes every stated
  uncertainty a little large.
- The refusal limits are first values. None has been tuned on frames that
  ought to be refused, of which the 2 doubled ones are the only examples.
- A linear or second-order fit of a frame with third-order distortion
  takes 16 and 27 rounds. The default path does not go that way.
- The header does not hold the covariance, so a solution read back from a
  file cannot state its own uncertainty.
- The guard on `--frame` compares size and `DATE-OBS` only.

## 7. Brightness scale

For each matched star the catalog gives Gaia's G, BP and RP magnitudes. The
frame's zero point is fitted from them:

    catalog magnitude = zero point - 2.5 log10(flux) + color term x (BP - RP)

The color term is needed because the camera's green filter does not pass the
same light as Gaia's G band, so a red star and a blue star of equal G measure
differently. Stars far from the fit are set aside. The zero point, the color
term, their scatter and the number of stars used are kept.

An asteroid's magnitude is then computed at an assumed color near the Sun's,
since asteroids shine by reflected sunlight (general knowledge), and that
assumption is recorded with the value.

The limiting magnitude is the magnitude of a star whose fitted flux would be
5 times its uncertainty at the frame's median sky noise.

### As built (step 8)

Built on 2026-12-11 as the `obj_phot` library; `objectica solve` fits the
brightness scale from the stars it has just matched, prints it, and
records it with the plate solution under `--write` and `--frame`.

**The fit** is the formula above, with the color counted from a pivot:

    G = zero point - 2.5 log10(flux) + color term x ((BP - RP) - pivot)

so the zero point is the one that applies at the pivot color, and its
uncertainty is the smallest there. The pivot is 0.82 unless stated
(`--color`), taken as near the Sun's BP - RP. That number is an assumption
from general knowledge, not from a source saved for this project, and it is
recorded with the result. The flux is the fitted one, in camera units over
the frame's own exposure.

A star takes part when its source is clean (not saturated, blended,
trailed, at the edge, or holding repaired pixels), when the catalog gives
it both colors and does not doubt it, and when its flux is at least 10
times its uncertainty. Stars are weighted by their flux uncertainty and the
scatter the fit leaves unexplained, found as in the plate solution, and a
star 3 times its expected error from the fit is set aside. The color term
is fitted only with 20 stars spanning 0.4 magnitude of color; otherwise it
is 0 and the result says why.

**The limiting magnitude** is the magnitude, at the pivot color, of a flux
5 times the flux uncertainty of the frame's faint sources: the median over
clean sources under 10 times their own uncertainty, where the sky sets it.

**On the real frame** (the frame of steps 6 and 7; observed, saved in
`evidence/m2/solve_zero_point_runs_2026-12-11.txt`):

| | |
|---|---|
| Zero point at BP - RP 0.82 | 27.929, uncertain by 0.001 |
| Color term | -0.475 magnitude for each magnitude of BP - RP, uncertain by 0.003 |
| Stars used | 4148 of 4260 candidates, G 11.7 to 17.7, colors 0.70 to 1.52 (5th to 95th percentile) |
| Scatter of the stars used | 0.062 magnitude |
| Scatter beyond their flux uncertainties | 0.025 magnitude |
| Limiting magnitude | G 18.24 |

The color term is large because the camera's green pixels pass a narrower
and bluer band than Gaia's G: a red star is brighter in G than its green
flux says (my reading; the passbands were not compared).

**Checks** (`solve_zero_point_check_2026-12-11.txt`, a script that shares
no code with the program):

- *The fit.* An unweighted numpy fit to the 1795 used stars brighter than
  magnitude 16 gives 27.928 and -0.479. Over all 4148, unweighted, it gives
  27.936 and -0.515; faint stars count as much as bright ones there.
- *The flux uncertainties.* For used stars fainter than magnitude 17, the
  residuals are 1.05 times the stated flux errors, where 1 means the errors
  are right.
- *The limiting magnitude.* Of the catalog stars that fall on the frame,
  the share with a matched source is 90% or more down to magnitude 17.5,
  56% from 18.0 to 18.25, and 32% from 18.25 to 18.5. Half are found at
  about 18.2, where the program says 18.24. The 350 clean matched stars
  within 0.1 magnitude of 18.24 have a median flux of 5.2 times its
  uncertainty.

**Why faint stars are kept out.** The 1074 clean matched stars between
magnitude 18 and 19 that are under 10 times their flux uncertainty come
out 0.18 magnitude brighter on this scale than the catalog has them (the
same check file). Near the limit a star is found only when noise has added
to it, so those stars would pull the scale toward themselves.

**Limits.**

- The color term is not a straight line. For stars brighter than
  magnitude 16 a squared term of -0.123 takes the scatter from 0.032 to
  0.028 magnitude, and the straight line is off by -0.03 magnitude for
  stars bluer than 0.7 and -0.05 for stars from 1.4 to 1.8. From 0.7 to
  1.4, where sunlit bodies lie (general knowledge), it is within 0.01. The
  fitted slope depends on which stars are in: -0.425 with the catalog cut
  at magnitude 15, -0.450 at 13, and the zero point moves by 0.009 with it.
- 0.025 magnitude of scatter is unexplained. Part is the curvature above;
  variable stars, flat-field error and the aperture the profile misses were
  not separated.
- An asteroid's color is assumed, not measured. A body 0.2 magnitude
  redder or bluer than the pivot is misjudged by 0.1 magnitude (derived:
  0.2 x 0.475). `magnitude_of` takes the color as an argument, and its
  uncertainty covers the flux and the zero point only.
- The scale is in Gaia's G. Which band code the MPC wants for it is still
  the open question of section 12.
- The limiting magnitude is for a star, at one color. A trailed object
  spreads its light and is found less deep.
- The aperture fluxes get no zero point of their own.
- 1 frame of 1 rig.

## 8. Uncertainties

The position reported for an object has 3 sources of error, which add in
quadrature:

1. the fit of its own profile (section 4.5);
2. the plate solution at that spot on the frame (section 6.4);
3. the catalog's own errors.

Two checks keep these from being optimistic. The MPC rejects measurements
whose errors exceed what was claimed (requirements, section 2.4).

- **Per frame:** the reference stars' residuals are compared with their
  predicted uncertainties. If the residuals are systematically larger, a
  scale factor is computed, applied to every uncertainty from that frame,
  and reported.
- **Per rig, over time:** at milestone 3, measured positions of numbered
  asteroids are compared with their published orbits, and the claimed
  uncertainties with the errors found (requirement R-205).

### As built (step 9)

Built on 2026-12-11: the per-frame check above, a judgment of whether a
frame is fit to measure, and the `solve` command complete. The check per
rig over time waits for milestone 3.

**The check.** The model is

    real error squared = (factor x claimed)^2 + floor^2

A factor alone, as first written above, cannot describe what section 4.5
found: bright stars repeat worse than they claim and faint stars as they
claim. The stars are sorted into 8 groups of like claimed uncertainty; in
each the spread of the residuals is measured from their median, so stars
far off do not set it; and a straight line through the groups gives the
factor and the floor. The factor is never taken under 1: a claim that
proves too large is left as it is, since the MPC rejects measurements whose
errors exceed their claims and does not mind the reverse. With under 60
stars a factor alone is found, and with under 10 nothing is concluded and
the claims stand.

For positions the residuals are those of the stars the plate solution was
fitted to, both coordinates, and the claim for each is the source's own fit
taken through the solution's matrix, the catalog's uncertainty at the
frame's date, and the solution's own at that pixel. For brightness they are
the residuals of the stars the scale was fitted to against their flux
uncertainty.

**Every source then gets** a place on the sky and a magnitude with a total
uncertainty: its own, corrected by the factor and the floor, and the
solution's at its pixel (the zero point's, for the magnitude). `solve`
writes them as columns beside what was measured on the frame, with the
catalog magnitude and residual of the star a source is on. The magnitude is
at the pivot color, as a sunlit body would be given; a star of another
color is off by the color term. This settles where the solution's
covariance is kept: it is not written, since every source carries what it
comes to at its own pixel.

**Fit to measure.** A frame is called doubled when at least 30% of its 400
brightest sources, and at least 12, have a partner the same step away. The
partner may be fainter and is looked for among the 2000 brightest, within
250 pixels. `extract` says so, and `solve` refuses the frame unless
`--any-quality` is given. Neither image of a doubled star is where the star
was at the time the frame states, so I made refusal the default; that is a
choice David may reverse.

**The commands.** `objectica solve` takes a frame or a source table. Given
a frame it finds and measures the sources first with `extract`'s defaults,
`-o` writes the table and `--write` records the solution in the frame.
Given a table, `--write` writes it again with the sky columns.

**On the real frame** (observed, `solve_uncertainty_runs_2026-12-11.txt`).
The ratio is the spread of star residual over claimed uncertainty; 1 means
the claims are right and above 1 that they are too small.

| | Positions | Brightness |
|---|---|---|
| Stars | 6932 | 4148 |
| Ratio with the claims as made | 1.06 | 1.38 |
| Factor applied | 1.00 | 1.02 |
| Floor added | 0.015 arcsecond | 0.023 magnitude |
| Ratio after | 1.00 | 1.00 |

A separate script (`solve_uncertainty_check_2026-12-11.txt`) groups the
same residuals itself. For positions, the claims are right within 4% in 6
of the 8 groups; the group with the smallest claims, a median of 0.013
arcsecond, is off by 1.53 times, and the group with the largest by 1.09.
After the floor, the first is at 1.01 and the last still at 1.09. For
brightness the group with the smallest claims, 0.006 magnitude, is off by
4.5 times before and 1.08 after. So the fits' own uncertainties were close
to right everywhere but for the best measured stars, which is what a floor
is for. The 0.015 arcsecond is 0.025 pixel (derived), under the 0.05
arcsecond the plate solution assumes as its least unexplained scatter.

From the frame's pixels to a written table and header took 6.8 seconds.
In that table the median total position uncertainty is 0.024 arcsecond for
clean sources at 50 times the noise or more (1007 of them) and 0.27 at 5 to
10 times (1635).

**Doubled frames** (`frame_quality_tables_2026-12-11.txt`): of 6 frames of
the sequence, frames 4, 6 and 9 have 3 or 4 of their 400 brightest sources
with a partner at the commonest step, and frames 5, 7 and 8 have 261, 164
and 394, at steps of 47.1, 139.9 and 26.7 pixels. Frame 8 is new: section
4.5 counted it among the clean frames, and it should not have. Its second
image is 26.7 pixels from the first and it holds 12004 sources against
about 9400. Frame 7's commonest step is 139.9 pixels here, not the 46
found in step 4; with fainter partners counted, the longer step has more
pairs. I have not looked at the frame to see whether it holds 3 images.
With `--any-quality` frame 7 is still not solved: too few of its sources
are clean.

**Limits.**

- 1 frame of 1 rig for the check, 6 frames of 1 sequence for the doubling.
- The check uses the same stars the solution was fitted to, so it cannot
  see an error they all share. That is what milestone 3's comparison with
  numbered asteroids is for.
- The floor is one number for the frame. It is not known whether it grows
  toward the corners.
- The faintest group's positions are still 9% worse than claimed after
  the check; a model of 2 numbers does not follow that.
- Doubling is the only fault looked for. Stars trailed into short lines,
  thin cloud, and a frame out of focus are not judged.
- A frame given to `solve` is extracted with the defaults; to choose the
  threshold or the profile, run `extract -o` and solve the table.

## 9. Interfaces

In outline; exact signatures follow the review.

    Background  estimate_background(image, mosaic, bad pixel map, options)
    Source_list find_sources(detection image, background, options)
    Psf_field   measure_psf(image, mosaic, bright sources, background)
    Source_list measure_sources(image, mosaic, sources, psf, background,
                                bad pixel map, gain)

    class Reference_catalog          // one per kind of catalog source
        cone(center, radius, faintest, date) -> list of Ref_star

    Solve_hint     gather_hints(frame facts, observatory, earlier solutions)
    Plate_solution solve(source list, catalog, hint, options)
    Zero_point     fit_zero_point(source list, plate solution, catalog)

Each function takes plain data and returns plain data. None reads a file or
a setting itself, so each can be tested on synthetic input.

Commands: `objectica extract <frame>` writes the source list;
`objectica solve <frame>` runs extraction if needed, solves, fits the zero
point, and prints the scatter, star counts and limiting magnitude.

## 10. Speed

The program can be held to fewer threads than the machine has cores:
`objectica --threads <n> <command>`, or the environment variable
`OBJECTICA_THREADS`, with the option outranking the variable. A value
that is not a count from 1 up is refused. `objectica info` shows the
limit in force.

Extraction of 1 frame is a few thousand independent small fits plus 2 passes
over the pixels, all of which spread across cores. The plate solve is small.
The expectation is seconds per frame on this machine, to be measured, not
assumed. Frames of a sequence are independent and run side by side under the
memory budget in the architecture. Nothing in milestone 2 needs the GPU.

### 10.1 How `solve` uses the machine (measured 2026-12-12)

Measured on a machine of 2 processors with 20 cores each, 80 threads
with hyperthreading, on raw 61-megapixel frames read over NFS from a warm
cache. The script is `evidence/perf/scripts/thread_probe.py` and its
outputs are beside it. 1 frame of 1 field was used for each table, so
these are figures for that frame and not averages.

**The work does not grow with the thread count, and the cores are not
kept busy.** 1 solve of an M1 frame (16164 sources) at each thread limit;
"cores busy" is CPU time over wall time, and 80 would be full use:

| Thread limit | Wall, s | CPU, s | Cores busy |
|---|---|---|---|
| 1 | 126.95 | 126.9 | 1.0 |
| 2 | 73.23 | 127.0 | 1.7 |
| 4 | 50.49 | 128.4 | 2.5 |
| 8 | 31.20 | 127.4 | 4.1 |
| 16 | 18.34 | 127.1 | 6.9 |
| 40 | 9.27 | 127.8 | 13.8 |
| 80 | 6.83 | 137.6 | 20.1 |

2 threads already fall short (1.7 where 2 is full use), which a serial
part alone does not explain at that size. `parallel_ranges` gives each
thread 1 fixed range, so the likely cause is ranges of unequal cost; that
was not tested by changing it.

**What the threads do over 1 solve** (sampled every 20 ms from /proc):
at most 1 thread was running for 49% of the 6.9 s. All 80 ran only from
2.0 to 2.5 s. From 2.5 to 5.0 s the count fell away (64, 34, 17, 9, 5 in
successive half seconds), as threads finished their ranges one after
another. The last 2 s were 1 thread: the end of extraction, then
matching, fitting and writing.

**Solves side by side do not get in each other's way.** Frames a minute,
where the ceiling for this frame is about 35 (DERIVED: 80 x 60 / 137):

| Solves at once | Thread limit each | Frames a minute | CPU a frame, s |
|---|---|---|---|
| 1 | 80 | 8.5 | 140.6 |
| 4 | 80 | 20.5 | 144.6 |
| 14 | 80 | 29.9 | 137.2 |
| 28 | 80 | 33.6 | 132.8 |
| 4 | 20 | 14.3 | 139.1 |
| 14 | 6 | 17.0 | 132.7 |
| 28 | 3 | 20.0 | 128.0 |
| 28 | 1 | 10.8 | 116.4 |

With every solve allowed all 80 threads the CPU cost of a frame stays at
about 137 s however many run, and throughput rises to near the ceiling:
the idle cores 1 solve leaves are taken up by the others. Holding each
solve to a share of the cores gives less, because each share is itself
poorly used. So on this machine today the fastest way through many frames
is many solves at once with no limit, and the thread limit is for sharing
the machine with other work, not for speed.

**Some frames cost 9 times as much.** A 600 s narrow-band frame of M1
(36366 sources, stars 7.55 pixels wide) took 61.6 s and 1206 s of CPU
alone, against 6.8 s and 138 s. Extraction was 32.7 s of it, the same
with and without the trailed fits. The remaining 29 s ran on 1 thread,
after extraction, and ended in a refused solution; which part of solving
takes it was not found. With 14 solves running at once such frames took a
median 222 s each and up to 388, and that, not an overloaded machine, is why the first archive run of step
6 (milestone 3) slowed to a few frames a minute after its first 72.

What this points to, in the order of what it would return:

1. Hand out the work in `parallel_ranges` in small pieces as threads
   come free, not 1 fixed range each. Extraction's parallel part could
   then take about half its present time on 80 threads (DERIVED: 137 s
   of CPU over 80 cores is 1.7 s, against the 3.5 s it spans now).
2. The serial 29 s in solving a crowded frame, and the serial second
   and a half around extraction in every frame.
3. Only then a pool that runs whole frames side by side under a memory
   budget (architecture, section 3); running several processes already
   does that job, at 0.55 GB a solve.

Not measured: a cold cache, disk or network limits, the 2 processors'
separate memory, other rigs' frames, and any command but `solve` and
`extract`.

#### The first 2 of those, done (2026-12-13)

**Work handed out in pieces.** `parallel_chunks` in
`src/core/parallel.hpp` gives out small pieces as threads come free, and
the 2 loops that fit sources (`measure.cpp` and `psf_field.cpp`) use it.
`parallel_ranges` is kept, 1 range a thread, for loops of equal work and
for 1 caller that counts on getting 1 range a thread.

**The serial 29 s found.** The crowded frame's solution was confirmed as
the frame's and refused for its scatter 0.37 s into solving. The solver
then tried the 2 other candidate transformations the triangles offered,
each for all 30 rounds without settling, 13.6 s apiece. A solution
confirmed as the frame's rules the others out, so the search now stops
there.

1 solve on 80 threads, same frames and machine as above, the tables
written compared column by column
(`evidence/perf/chunks_before_after_2026-12-13.tsv`):

| Frame | Before | Pieces | And stopping at a refused solution | Cores kept busy, before and after |
|---|---|---|---|---|
| M1, 300 s, 15621 sources | 6.84 s | 4.60 s | 4.68 s | 20 and 30 |
| M1 narrow band, 600 s, 36366 sources, refused | 62.4 s | 48.4 s | 20.5 s | 19 and 59 |

The first frame's table is identical in every column before and after,
and the second frame is refused with the same words. CPU work did not
change (138 s and 141 s; 1211 s and 1214 s).

Measuring the sources is now at the machine's limit: 1.78 s for 141 s of
CPU on 80 threads. What is left of the first frame's 4.6 s is spread
thinly (`evidence/perf/stage_times_2026-12-13.txt`): reading the frame
and its sky 0.42 s, finding sources 1.03 s, the star shape 0.16 s, and
1.2 s after extraction for the catalog, the solution, the brightness
scale and writing the table. A wrong candidate that never settles still
costs 30 rounds on a crowded frame when it comes before the right one;
that was not seen on these frames and is not mended.

## 11. Testing

- **Synthetic frames with known answers.** A generator draws stars of chosen
  position, flux and shape onto a mosaic grid with realistic noise. Measured
  positions are compared with the truth: their bias must be far below their
  scatter, and their scatter must match the uncertainty the fit claims. This
  is run for round, elongated and trailed sources, at several brightnesses,
  near edges, and across bad pixels.
- **Against an independent extractor.** On the regression frames, the sources
  found are compared with those SEP finds, as agreed in the architecture.
- **Against the catalog.** On real frames, the scatter of reference stars
  about the solution, and whether residuals show any pattern across the
  frame.
- **Against other solvers.** Frames from the ASIAir already carry a plate
  solution; astrometry.net can solve any frame. Objectica's field center,
  scale and rotation must agree with both.
- **Repeatability.** The same stars measured on consecutive frames of a
  sequence should scatter by no more than their claimed uncertainties.

## 12. Decisions

Decided by David on 2026-12-10, each as recommended in the draft:

1. **The green pixels are measured in place** (section 3), with no
   interpolation.
2. **Star profile family.** Moffat, with Gaussian available. Both are tried
   on real frames in build step 3, and the choice is revisited only if those
   results argue against Moffat.
3. **Reference catalog source**, in 2 steps:
   - First, ESA's archive queried online, with each field's stars cached on
     disk. It is the smallest thing to build, needs no download, and lets
     the solver be developed and tested at once.
   - Then GRAPPA3E as the local source for normal use: documented format,
     no network needed at the telescope, fetched by declination band from
     the data page. Measurements made with it are reported to the MPC under
     the catalog name `Gaia3E`.
   - The source and its location are settings, in the configuration file
     and later on the data page.
   - The PixInsight files already on this machine are not used, for the
     license reasons in section 5, unless Pleiades Astrophoto gives written
     permission. Asking is David's call.
4. **Projection code.** The tangent-plane and SIP arithmetic is written
   here, about 300 lines, and WCSLIB is left out of milestone 2. Only these
   2 conventions are needed so far.
5. **Source list file.** A FITS binary table, readable by every astronomy
   tool.

Still open:

6. **Band reported to the MPC.** Gaia G with a color term, or a conversion
   to V. The design supports both; the choice needs an answer from the MPC
   and is not needed before milestone 4.

Read noise needs no decision. The noise model measures total noise from the
frame, so a separate figure matters only if a later stage wants one.

## 13. Build order within milestone 2

Each step is a pull request with tests.

1. Synthetic frame generator, background and noise.
2. Source finding.
3. Free-shape fits and the frame's star profile; Moffat against Gaussian on
   real frames.
4. Fixed-shape fits for every source, the trailed model, aperture flux, and
   the source list file.
5. The reference catalog interface, with ESA's archive online as its first
   source and a cache on disk.
5a. GRAPPA3E as the local source, with download by declination band.
6. Matching and the linear solution.
7. Distortion, residuals, refusal rules, and writing the solution.
8. Zero point, color term and limiting magnitude.
9. The uncertainty check per frame, and the `extract` and `solve` commands
   complete.
