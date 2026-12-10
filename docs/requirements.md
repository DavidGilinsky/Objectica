<!--
  Author:        David Gilinsky
  File:          docs/requirements.md
  Purpose:       What Objectica must do: the Minor Planet Center's rules for
                 submitted measurements, the Astrometrica feature set to match,
                 and the requirements that follow from both.
  Created:       2026-12-10
  Last Modified: 2026-12-10
  Version:       0.0.1 (draft)
  License:       GPL-3.0-or-later
-->

# Objectica requirements

Draft, as of 2026-12-10. Every external fact here was retrieved on
2026-12-10 and is tied to a saved copy of its source (section 8). Web pages
change; recheck anything dated before building against it.

How to read the source tags:

- A tag in square brackets, such as `[mpc:observatory-codes]`, names a source
  listed in section 8.
- Text inside quotation marks is copied from the source and was machine-checked
  against the saved copy.
- **Derived** marks a conclusion or a calculation of ours, with its inputs. It
  is not something the source says.
- **Open** marks a question the sources did not answer.

## 1. Scope

Objectica takes a set of image frames of one field and produces measurements of
the solar system objects in them (position, time, brightness, and the
uncertainty of each) in the form the Minor Planet Center (MPC) accepts. The MPC
is the clearinghouse that collects such measurements worldwide and computes
orbits from them.

Three sources of requirements:

1. The MPC's rules for what a submission must contain and how it is sent
   (section 2).
2. The feature set of Astrometrica, the Windows program most amateur observers
   use for this work today (section 3).
3. The project goals: Linux, unattended operation, use of every core and of a
   GPU when present, and a fit alongside the NightWatcher2 tools (sections 4
   and 6).

Two further features were added on 2026-12-10: computing orbits from the
pipeline's own measurements, and planning what to image. Sections 2.7 and 5
give their background.

## 2. What the Minor Planet Center requires

### 2.1 Report format

The MPC accepts two formats. ADES (Astrometry Data Exchange Standard) is the
current IAU format and comes in two encodings, XML and PSV (pipe-separated
text). MPC1992 is the older fixed-width format of 80-column lines.

- The MPC states its preference as "XML, PSV, and 80-column, in that order"
  `[mpc:ades-format]`.
- ADES is not yet compulsory for established sites: "The use of the ADES format
  is not mandatory at the moment" `[mpc:reporting]`.
- A new site has no choice. The 80-column format "must not be used for new
  observatory codes" `[mpc:observatory-codes]`.
- Only ADES carries a per-measurement uncertainty (`rmsRA`, `rmsDec`,
  `rmsMag`) `[ades:description]`.
- No retirement date for MPC1992 was found. **Open.**

**Derived:** ADES is the native output; MPC1992 is an export for compatibility.

Fields a pipeline must fill for each optical ADES measurement
`[ades:description]`, `[mpc:valid-ades-values]`:

| Field | What it holds |
|---|---|
| `permID`, `provID` or `trkSub` | The object: its permanent number, its provisional designation, or (for an unidentified object) a label of up to 8 characters that we invent, unique per tracklet |
| `mode` | Detector type, for example `CCD` or `CMO` (CMOS) |
| `stn` | The 3-character observatory code |
| `obsTime` | UTC at mid-exposure, ISO 8601 with a trailing `Z` |
| `ra`, `dec` | J2000.0 position in decimal degrees |
| `rmsRA`, `rmsDec`, `rmsCorr` | 1-sigma random uncertainty in arcseconds and the correlation between the two; optional but wanted |
| `astCat` | Reference star catalog, from a fixed list (`Gaia3` for Gaia DR3) |
| `mag`, `rmsMag`, `band`, `photCat` | Brightness, its uncertainty, the passband of the reference catalog used, and the photometric catalog |
| `exp`, `logSNR`, `seeing`, `photAp`, `nStars`, `rmsFit` | Optional quality data: exposure (total exposure for a stack), signal to noise, seeing, aperture radius, reference star count, fit residual |
| `notes` | Up to 6 single-letter flags, for example `K` for a stacked image |

A value outside the published lists for catalog, band or mode "will cause a
batch to be rejected" `[mpc:valid-ades-values]`. The lists change, so they must
be read from the MPC at run time and not compiled in.

Uncertainties must be given to 1 or 2 significant figures: "Submissions with
more than two significant figures in reported uncertainties may be rejected by
the MPC" `[ades:description]`.

The ADES version to declare is unsettled. The submission schema permits only
`2022` `[ades:submit-xsd]`, while the MPC's own sample files still say `2017`
`[mpc:goodsubmit]`. **Open;** a file sent to the MPC's test endpoint would
settle it.

### 2.2 How a report is sent

| Route | Address | Carries |
|---|---|---|
| HTTPS upload | `https://minorplanetcenter.net/submit_xml` | ADES XML |
| HTTPS upload | `https://minorplanetcenter.net/submit_psv` | ADES PSV |
| HTTPS upload | `https://minorplanetcenter.net/submit_obs` | MPC1992 |
| Test (accepted, never processed) | the same three with `_test` appended | same |
| Email | not usable for ADES | MPC1992 only |

Source: `[mpc:command-line-submissions]`, `[mpc:reporting]`.

- An upload returns a submission ID. The ID confirms receipt and nothing more;
  a file with no data in it still gets one `[mpc:submission-tutorial]`.
- A badly formed batch can be rejected whole with no email sent
  `[mpc:observatory-codes]`.
- Two services report what became of a submission: the submission status API
  and WAMO (short for where are my observations), which accepts "up to ~50k
  identifiers" per query `[mpc:api-submission-status]`, `[mpc:api-wamo]`.
- The MPC asks for "not more than 5 requests per second" across its APIs
  `[mpc:faqs]`.
- A local validator exists: the `iau-ades` package and the XSD schema it wraps
  `[ades:readme]`.

**Derived:** the pipeline must validate locally before sending, then poll for
the outcome. A submission is accepted only when a status query says so.

### 2.3 Observatory code

Every measurement names the site that made it by a 3-character observatory
code. A site without one must earn it with a qualifying submission
`[mpc:observatory-codes]`:

- At least "ten numbered Near-Earth Asteroids".
- "Every object included must be fainter than 16th magnitude."
- Each object on 2 separate nights, preferably within a week.
- "Three to five observations of each object from each night". A single
  isolated position causes the whole batch to be rejected.
- At least 1 magnitude per object per night.
- ADES only, with the placeholder code `XXX`, and a header comment giving the
  site's longitude, latitude and altitude.
- No comets, no natural satellites, no unnumbered objects.

No numeric residual limit is published. A code "will typically not be assigned
if your astrometry shows large post-fit residuals" (tags stripped)
`[mpc:observatory-codes]`. **Open:** what counts as large.

The site has no observatory code (stated by the observer, 2026-12-10), and
earning one with this software is the project's first goal. **Derived:** the
first deliverable is therefore accurate measurement of known objects whose
predicted positions we already have, with enough planning support to collect
10 qualifying near-Earth asteroids. Search for unknown objects comes after.

### 2.4 Measurement quality

From `[mpc:getting-started]`, `[mpc:reporting]`, `[mpc:discoveries]`:

- Image scale "no greater than 2"/pixel (preferably) or 3"/pixel (at worst)".
- Reference stars from Gaia DR2 or DR3; "Other acceptable catalogues include
  UCAC4 and UCAC5".
- Reported time is mid-exposure in UTC. No numeric clock accuracy requirement
  was found. **Open.** The guidance is to check the clock every session.
- No correction for parallax or for light travel time by the observer.
- Per night, per object: at least 3 positions by one page, at least 2 by
  another, 3 to 5 by a third. **Derived:** plan for 3 to 5, and never
  send 1.
- "Only report final astrometry."
- Every moving object in the images should be reported, known ones included.
- The MPC rejects measurements whose residuals are "larger than your reported
  uncertainty" `[mpc:faqs]`. **Derived:** an optimistic error estimate is as
  damaging as a bad position.
- Two measurements from one site "within 5 seconds of each other" and close
  together on the sky count as near-duplicates `[mpc:near-duplicates]`.

Stacked images (several frames added together along the object's motion so a
faint object becomes measurable):

- Stacks must be independent: "an image cannot be used in more than one stack"
  `[mpc:discoveries]`.
- At least 2 stacks per night, flagged with note `K`; `exp` is the total
  exposure.
- The MPC's page on synthetic tracking software says "a significant minority of
  these unfortunately contain false detections" and asks for "typically 20+"
  images, dithering, and high confidence thresholds: "Do not submit marginal or
  noisy detections" `[mpc:tycho-tracker]`.

**Derived:** automatic detection must feed a review step, with the evidence for
each candidate laid out for a person to judge. Nothing is sent without an
explicit approval.

### 2.5 Naming and identification

- Known objects are named by number or provisional designation. The packed
  (fixed-width) forms used in MPC1992 and in the orbit files have encodings for
  numbers above 619999 and, since 2024, for more than 15500 designations in a
  half-month `[mpc:packed-designations]`, `[mpc:provisional-designations]`.
- An unidentified object gets a label we invent (`trkSub`). It must not look
  like an MPC designation and must not be reused for a different object at the
  same site `[mpc:reporting]`.
- Objects on the NEO Confirmation Page (the MPC's list of unconfirmed
  near-Earth object candidates awaiting follow-up) must be reported under their
  listed designation `[mpc:neocp-notes]`.
- The MPC's `digest2` program scores how likely a short run of positions is to
  belong to a near-Earth object. Candidates scoring about 65 or more are posted
  for follow-up `[mpc:processing]`. Its README states "Public domain" as its
  license `[mpc:digest2-readme]`.

### 2.6 Data the pipeline needs from the MPC

| File | Contents | Stated update rate | Size observed 2026-12-10 |
|---|---|---|---|
| `MPCORB.DAT` | Orbits of all minor planets | Daily | 324567074 bytes (about 325 MB); 95425755 bytes gzipped |
| `NEA.txt` | Near-Earth asteroid orbits | A few times a day | not recorded |
| `DAILY.DAT` | The latest day's orbit changes | Daily | not recorded |
| `CometEls.txt` | Comet orbits | A few times a month | not downloaded |
| `ObsCodes.html` | Observatory codes and coordinates | Several times a month | not recorded |
| `neocp.txt` | Current confirmation page candidates | Many times a night | not recorded |

Sources: `[mpc:data-page]` (an archived copy; the live page refused automated
download), `[mpc:http-head]`.

Precise positions of known objects also need planetary data files from JPL,
which the ASSIST orbit integration library reads `[assist:readme]`. Sizes as
reported by JPL's file server on 2026-12-10 `[jpl:ephem-head]`:

| File | Contents | Size |
|---|---|---|
| `de440.bsp` | Positions of the Sun, planets and Moon | 119799808 bytes (120 MB) |
| `sb441-n16.bsp` | Positions of the 16 most massive asteroids | 645727232 bytes (646 MB) |
| `linux_p1550p2650.440` | An alternative form of the planetary file | 102272352 bytes (102 MB) |
| `linux_m13000p17000.441` | Planetary file with extended date coverage; not needed here | 2788676624 bytes (2.8 GB) |

The pair ASSIST recommends, `de440.bsp` with `sb441-n16.bsp`, comes to 766 MB
(**derived:** 119799808 + 645727232 = 765527040 bytes). JPL's server dates
both files to 2020 and 2021, so they are downloaded once, not refreshed.

No MPC service was found that returns every known object in a patch of sky in
bulk. **Derived:** identification of known objects has to run locally from
these files.

### 2.7 Orbits, linkages and pointings

The MPC computes the official orbit of every object from all observers'
measurements. It does not accept orbits from observers. What it does accept,
beyond measurements:

- **Suggested linkages**, which the MPC calls identifications: a claim that several tracklets,
  or a tracklet and a known object, are one object. A linkage of previously
  unlinked tracklets is rejected without a fit if "The submitted tracklets
  cover less than 3 distinct nights" or the arc is under 3 days
  `[mpc:identification-criteria]`.
- **Pointings**: where and when a telescope exposed, and how faint it reached,
  whether or not anything was found. The submission needs the site's
  observatory code `[mpc:pointings-tutorial]`.
- **Negative observations**: a pointing plus a statement that a named object
  was looked for and not seen `[mpc:negative-observations]`.

For known objects the MPC's orbits API returns elements with their covariance
(the measure of how uncertain the orbit is, and in which directions)
`[mpc:api-get-orb]`.

The MPC warns that an orbit fit is not evidence that a detection is real:
"the fact that observations fit in FindOrb or a similar orbit determination
tool does not mean the detection is positive" `[mpc:tycho-tracker]`.

## 3. What Astrometrica does

Astrometrica 4.17.1.471 (2026-11-26) is a closed-source 32-bit Windows program
`[am:download]`, `[am:versions]`. Its documented feature set, grouped by the
job each feature does:

| Area | What it does | Limits worth noting |
|---|---|---|
| Image input | "Reads FITS (8, 16 and 32 bit integer files) and SBIG image files" `[am:main]`. Reads time, exposure, pointing, binning and basic coordinate keywords | No color or Bayer support: the program contains the message "Can not read RGB or 3 dimensional FITS file" `[am:exe]`. Focal length and pixel size come from settings, not the header |
| Time handling | Header time may be start, middle or end of exposure; a fixed offset and a delay can be applied; the user confirms the time of every image `[am:help-ccd]` | Confirmation is manual |
| Calibration | 1 dark frame and 1 flat field, applied on load `[am:help-dark]` | No bias, no master building, no bad-pixel map |
| Detection | A Gaussian profile is fitted at every pixel above a threshold; detections are kept if their width, fit quality and saturation pass `[am:psf-paper]`, `[am:help-program]` | Symmetric Gaussian only |
| Plate solving | Matches the brightest image stars to the brightest catalog stars, given an approximate center, focal length and rotation; fits linear, quadratic or cubic plate constants `[am:help-program]` | Needs a pointing hint; the matching method is not documented |
| Catalogs | Gaia DR3, ATLAS-REFCAT 2, UCAC4, PPMXL, CMC-15, online through the VizieR service or from local copies `[am:catalogs]`, `[am:exe]` | |
| Photometry | Aperture flux with a per-image zero point fitted from reference stars in a chosen band `[am:help-program]` | |
| Moving object detection | Runs "on a set of three or more images" `[am:help-mod]`; "only available for a minimum of 3 and a maximum of 6 images" `[am:versions]` | No speed or direction settings. The linking method is not documented |
| Verification | One dialog per candidate: blinking cutout, profile plot, measurements, accept or reject `[am:help-verification]` | Always manual |
| Track and stack | Shifts and adds images along a motion entered by hand or taken from the orbit file; add, average or median. The result refers to "the mean date and time of all the individual images" `[am:help-tutorial3]` | Motion must be known in advance |
| Known objects | Overlay of predicted positions from `MPCORB.DAT`; a list of objects "within 1° of the measured position" `[am:help-objectid]` | Positions are computed without planetary perturbations `[am:help-overlay]` |
| Reporting | ADES PSV since version 4.13.0.451 (2023-08-23); ADES 2022 since 4.16.0.460 `[am:versions]`. A log with the plate solution and per-star residuals; a photometry report | No HTTPS submission is documented |
| Display | Blink, zoom, magnifier, contrast, invert, residual vectors. Colored markers per object type (unidentified, star, reference star, moving object), each switchable `[am:help-markings]`. The known object overlay labels each predicted position: "Besides the designation of these objects, the predicted magnitude is also displayed" `[am:help-overlay]`. The displayed image can be exported "including all markings" `[am:help-export]` | Labels carry designation and magnitude only |
| Automation | None found: no command line, scripting or batch mode | |

A parameter-level inventory (every settings field with its default) is in the
research notes and will move into the configuration reference when that is
written.

## 4. What the data looks like here

Observed on 2026-12-10 in 3 light frames sampled from the local archive, 2
written by N.I.N.A. and 1 by TheSky:

| Property | Value | Consequence |
|---|---|---|
| Size | 9576 x 6388 pixels (61 megapixels), 16-bit | 245 MB per frame as 32-bit floats (**derived:** 9576 x 6388 x 4 bytes) |
| Sensor | One-shot color, `BAYERPAT = RGGB` | Each pixel sees 1 of 3 colors. Astrometrica cannot read this |
| Scale | 0.60 arcseconds per pixel (**derived:** 206.265 x 3.76 um / 1295 mm) | Inside the MPC's 2 arcsecond limit, with room to bin |
| Exposure | 120 to 300 seconds | A main-belt asteroid moves several pixels during one exposure and will be slightly trailed |
| Coordinates in header | None. The N.I.N.A. frames carry approximate `RA` and `DEC`; the TheSky frame carries neither | Objectica must plate solve, sometimes with no hint |
| Time | `DATE-OBS` in all 3; `DATE-AVG` only from N.I.N.A. | In one frame `DATE-AVG` is 0.67 s later than `DATE-OBS` plus half of `EXPTIME` (**derived** from those 3 header values). The whole archive is measured below |
| Site longitude | N.I.N.A. writes a negative decimal value for this western site; TheSky writes the same longitude as a positive value in degrees, minutes and seconds | The sign convention differs by capture program |

#### Mid-exposure time in N.I.N.A. frames

Measured on 2026-12-10 with `objectica frame` logic over all 4667 N.I.N.A.
light frames in the archive that carry `DATE-AVG`. The quantity is `DATE-AVG`
minus (`DATE-OBS` plus half of `EXPTIME`), in seconds; 0 would mean the 2
ways of computing the midpoint agree.

| Difference | Frames |
|---|---|
| below -1 s | 1 |
| 0.4 to 0.7 s | 4439 (95.1%; **derived:** 4439 / 4667) |
| 0.7 to 1.5 s | 88 |
| above 1.5 s, up to 4.7 s | 139 |

The median is 0.554 s. Darks and flats from the same program sit at 0.50 to
0.65 s for exposures from 3.6 to 300 s, so the offset does not scale with
exposure length.

The single frame at -11.7 s was the first after a 32 minute gap, and the next
frame began 292.7 s after it, less than its stated 300 s exposure
(**derived** from the 2 `DATE-OBS` values). So `EXPTIME` there is the
requested exposure, not the one that happened.

Two explanations fit these numbers and they point in opposite directions.
**Open:**

- `DATE-AVG` is computed from when the exposure really started and ended. Then
  it is the better midpoint, and it alone is right for an interrupted
  exposure. The steady 0.55 s would be a real delay between `DATE-OBS` and
  the shutter opening.
- `DATE-AVG` is the midpoint between the start and the moment the image
  arrived at the computer. Then it runs late by half the download time, the
  steady 0.55 s is half a 1.1 s download, and the 139 frames near 4 s are
  nights when downloads were slow. `DATE-OBS` plus half the exposure would
  be right, except for interrupted exposures.

Only a test against an external time reference settles which. Until then the
difference between the 2 midpoints is itself useful: a frame where it departs
from the rig's usual value has uncertain timing whichever explanation holds.

A sample of 3 frames from 1 camera does not describe the whole archive. The
archive also holds frames from at least 3 other rig names.

### 4.1 The archive as a whole

Measured on 2026-12-10 from the filed light frames, with exposure time read
from each file name: 6223 frames totaling 458 hours, on 28 fields over 83
nights from 2025-11-08 to 2026-12-09. 21 of the 28 fields have more than 12
hours each on the 185 mm telescope; the deepest has 692 frames and 42.7 hours
over 9 nights. Each field is 1.6 by 1.1 degrees (**derived:** 9576 x 6388
pixels at 0.60 arcseconds).

Grouping the same 6223 frames into sequences on 2026-12-10, by rig, night,
field, filter and camera settings, gave 93 sequences: 84 on the 185 mm
telescope and 9 across the 3 smaller rigs. Reading all 6223 headers took 1.2
seconds on 80 cores. Every rig name came from the archive folder, and none
disagreed with Objectica's own match rules.

### 4.2 Calibration records and masters

Choosing calibration frames is the observer's decision, made per imaging
sequence (section 6.1). Many sequences will be taken only for object detection
and never pass through any other program. Where the observer has also
processed frames in PixInsight, though, that processing leaves a record of
which master frames were used for which light frames. Objectica uses that
record for 2 things only: as a reference to test its own calibration against,
and as something a person may choose to import. Measured on 2026-12-10:

- 20 logs from PixInsight's WBPP script name the master dark, flat and bias
  used for 2041 of the 6223 light frames in the archive (32.8%; **derived:**
  2041 / 6223). The other 4182 have no such record and need another way to
  find their masters.
- 842 of those 2041 frames appear in more than 1 run, and for 285 the runs
  used different masters.
- The 19 master frames the logs point to all still exist. All 51 master
  darks, flats and biases found under the work folder are XISF files (the
  PixInsight format) holding one uncompressed 32-bit float image with values
  from 0 to 1.
- A hot-pixel comparison showed the masters share the row order of the raw
  frames as stored, and a master dark's median of 0.00767 corresponds to 503
  camera units when multiplied by 65535, the bias level expected at this
  camera's offset setting.

Objectica's calibration of 1 frame was compared with PixInsight's calibrated
copy of the same frame, over all 61 million pixels:

| Measure | Result |
|---|---|
| Ratio PixInsight / Objectica at sky level, by mosaic position | 1.00156, 1.00143, 1.00143, 1.00139 |
| Scatter of the difference after removing 1 common factor of 1.00145 | 0.08 camera units, against a sky level of about 3400 |
| Pixels within 0.5 camera units | 99.28% |
| Pixels differing by more than 10 camera units | 0.62% |

What explains the differences, and what does not:

- The equal ratios for the 2 green positions appeared only once Objectica
  normalized the flat per color, with both greens sharing 1 mean, as
  PixInsight evidently does. Normalizing each of the 4 positions separately
  left the greens 0.09% apart.
- The common factor of 0.145% means PixInsight's flat scaling is not the
  plain mean of each color. Its rule was not identified. **Open.** A uniform
  factor is absorbed by the per-frame brightness scale and moves no star.
- Of the pixels differing by more than 10 units, 28% are hot pixels in the
  master dark, which PixInsight repaired and Objectica at that point did not.
  The other 275 thousand were unexplained when first measured; the bad pixel
  comparison below accounts for them.

This is 1 frame on 1 rig.

Bad pixel repair was then added and the same frame compared again:

| Objectica's hot pixel limit | Pixels repaired | Pixels differing from PixInsight's copy by more than 10 units | Pixels within 0.5 units |
|---|---|---|---|
| No repair | 0 | 382171 (0.62%) | 99.28% |
| 100 units above the dark's surroundings (the default) | 113833 (0.19%) | 277697 (0.45%) | not recorded |
| 8 units | 424587 (0.69%) | 33171 (0.05%) | 99.87% |

- On the 113833 pixels repaired at the default limit, Objectica's value and
  PixInsight's differ by a median of 0.1 units, and 99.3% agree within 30,
  where the sky noise is about 117.
- PixInsight's log shows it repairing pixels more than 10 standard deviations
  above its master dark. That dark's local scatter is 0.8 units, so its limit
  is about 8 units. **Derived:** setting Objectica's limit to 8 removed most
  of the remaining difference, so the 275 thousand pixels were warm pixels
  PixInsight repaired and Objectica, at 100 units, left as measured.
- The default stays at 100 units. A pixel 100 units hot adds about 20 units
  of noise where the sky already contributes 117 (**derived** from the
  camera's stated 0.2467 electrons per unit), and a repaired pixel is an
  estimate where a warm one is still a measurement. The limit is an option.
- A master flat marked 13 pixels: 3 below 0.7 and 10 above 1.3 of their
  neighbors of the same color.

Master frames built by Objectica from raw calibration frames were compared
with the masters PixInsight had built from the same frames, on 2026-12-10:

| Master | Built from | Agreement with PixInsight's |
|---|---|---|
| Dark, 300 s | 100 raw darks of one night | Median difference 0.0000 camera units; 98.29% of pixels within 0.5 units; 0.0017% differ by more than 10. The noise expected in a mean of 100 such frames is 0.45 units |
| Flat | 100 raw flats, with the same short-exposure master dark subtracted first | After 1 scale factor per color, the 2 agree to a relative scatter of 0.003%; no pixel differs by more than 1%. Corner-to-center brightness of the red plane is 0.91999 in both |

As a control, a master dark built from a different night's 100 darks differs
from PixInsight's by a scatter of 0.68 units, with 48.7% of pixels more than
0.5 units apart, so the comparison is able to tell 2 masters apart.

Each master took about 11 seconds to build from 100 frames of 61 megapixels
(12 GB of input), holding 1.3 to 2.0 GB in memory.

The 2 programs use different rejection rules (PixInsight: Winsorized sigma
clipping, as its master's header records; Objectica: a clip about the median
using the median absolute deviation), so exact equality is not expected.

## 5. What the professional surveys already cover

Planning where to search needs a picture of who has already looked, and how
deep. Magnitudes below are single-exposure limits; larger numbers are fainter.

| Survey | Depth per exposure | Coverage | Source |
|---|---|---|---|
| Catalina, 1.5 m (code G96) | "limiting magnitude V~21.5" | "1000 square degrees per night" | `[css:telescopes]` |
| Catalina, 0.7 m (code 703) | "limiting magnitude V~19.5" | "4000 square degrees per night" | `[css:telescopes]` |
| ATLAS | 19.7 in its 2 survey filters | about 20,000 square degrees, 3 times a night, by design | `[atlas:specs]` |
| ZTF | not found | "entire Northern sky every two days" since 2018 | `[ztf:home]` |
| Pan-STARRS | not found | not found | |
| Rubin Observatory (LSST) | 24.0 in r | main survey about 19.6 thousand square degrees, southern | `[rubin:key-numbers]`, `[lsst:wfd]` |

The Rubin Observatory has begun submitting to the MPC. A February 2026 project
post reports "246,754 observations of 19,630 candidate discoveries" in one
submission `[rubin:feb2026]`, and a later release describes "over 11,000 new
asteroids and more than 80,000 already known asteroids" from a month and a
half of data `[rubin:11000]`. Its footprint reaches north along the ecliptic
"up to ecliptic latitude of +10 degrees" `[lsst:minis]`. A 2008 design paper
put the northern limit of the whole survey at declination +34.5 degrees
`[lsst:overview-2008]`; the present limit was not found. **Open.**

What small telescopes have reached with synthetic tracking:

- A 127 mm telescope, 50 exposures of 3 minutes: an asteroid "detected at
  magnitude 20.8" `[tycho:sas-2020]`. This is the nearest published analog to
  the 185 mm telescope here.
- 11-inch (280 mm) telescopes: asteroids "beyond 20.5th magnitude"
  `[zhai:2024]`.

No list was found of objects first reported by small telescopes using this
technique since 2022, and no source states how faint an observer must reach
for new main-belt discoveries to be likely today. **Open.**

How complete the catalogs are: for near-Earth asteroids larger than 140 m, a
2023 paper estimates the known population at about 38% of the total
`[neos:known-model]`. No completeness figure for the main belt was found.

**Derived**, from the table and the latitude of the site (+32 degrees):

- Near the ecliptic, where most asteroids are, Rubin reaches about 3
  magnitudes fainter than the 20.8 above. New finds there by this telescope
  are unlikely.
- North of Rubin's reach and away from the ecliptic, the deepest routine
  survey in the table reaches 21.5. A multi-hour stack here might match that.
  How deep this rig goes has not been measured and is the first thing to
  establish.
- No saved source supports an expectation of frequent discoveries. The
  dependable value of this telescope is follow-up of objects that need more
  measurements, and whatever is already sitting in the archive.

Public records of where surveys pointed are incomplete. The MPC publishes raw
pointing files (4 corners and a limiting magnitude per frame) only for
surveys that agreed: "The raw pointing files are released only when the
observers give permission" `[mpc:pointing-data]`. The list of those that did
includes Catalina and Spacewatch and does not include Pan-STARRS, ATLAS, ZTF
or Rubin. The whole set is one 348 MB download, last changed on 2026-12-10
`[mpc:skycov-head]`. A separate MPC query form returns pointings near a
position but only for 48 hours around a chosen date
`[mpc:pointings-query]`. **Derived:** a map of public coverage built from
these files will understate what the surveys have done, and must say so
wherever it is shown.

Services that rank follow-up targets already exist. NEOfixer, run by the
Catalina Sky Survey, serves a prioritized list of near-Earth objects per site
through a public API; its required parameter is the site, "typically an MPC
observatory code" `[neofixer:api]`. The MPC's own planning aid is a web form,
not an API `[mpc:neaobs-tutorial]`.

## 6. Requirements

Priorities: **must** is needed for a first MPC-acceptable submission, **should**
is needed for parity with Astrometrica or for unattended use, **may** goes
beyond both.

### 6.1 Frames and time

- R-101 (must): read FITS in 8, 16 and 32-bit integer and 32 and 64-bit
  floating point, including compressed FITS.
- R-102 (must): handle Bayer-mosaic frames without interpolating colors into
  one another, since interpolation moves star centers.
- R-103 (must): map header keywords through a per-program dialect table held as
  data, covering at least N.I.N.A., TheSky and ASIAir.
- R-104 (must): derive mid-exposure UTC by a rule that is explicit per rig
  (which keyword, start or middle or end, fixed delay) and record the rule used
  with every measurement.
- R-108 (must): where a header offers 2 ways to compute the mid-exposure time,
  compute both, record their difference, and mark the frame's timing as
  suspect when the difference departs from the rig's usual value by more than
  a set tolerance. A suspect frame is not measured for an MPC report unless a
  person overrides it.
- R-105 (must): hold site coordinates in configuration and check header values
  against them, reporting a mismatch instead of trusting either silently.
- R-106 (should): apply dark, flat and bias calibration from master frames,
  with a bad-pixel map.
- R-107 (should): group frames into sets by field, rig and night without being
  told. Frames with different exposure, gain, offset, binning, size or filter
  form different sets, since they need different calibration frames.
- R-115 (should): take a frame's rig name from where it has already been
  decided (the folder a filing tool such as nightwatcher-ingest put the frame
  in, its log, or StarBase) before applying Objectica's own match rules, so
  that a rig is defined in one place. Report when the sources disagree, and
  when a rig named elsewhere has no settings in Objectica.
- R-109 (must): the observer selects which calibration frames apply to which
  imaging sequence, in the web interface and on the command line. The
  selection is stored with the sequence and recorded with every measurement
  made from it.
- R-110 (should): read PixInsight's XISF master frames directly.
- R-111 (must): build master dark, flat and bias frames from raw calibration
  frames, so that calibration needs no other program.
- R-112 (should): suggest calibration frames for a sequence by matching
  camera, image size, binning, gain, offset, exposure, sensor temperature,
  filter and date, giving each suggestion a stated reason. A suggestion is
  applied only when the observer accepts it or has set it as a rig's default.
- R-113 (should): let the observer set default calibration frames per rig, so
  an unattended run (R-602) has a selection without anyone present. What
  happens to a sequence with neither a selection nor a default is a setting
  per rig. The default is to hold the sequence for a person (decided
  2026-12-10). The alternative, which the observer must choose deliberately,
  is to process it uncalibrated and say so on every result.
- R-114 (may): import calibration choices from PixInsight WBPP logs as
  suggestions, taking the latest run when runs disagree and saying that they
  did.

### 6.2 Astrometry and photometry

- R-201 (must): detect sources and fit each with a profile model, giving
  position, flux, width, signal to noise and fit quality.
- R-202 (must): plate solve with no pointing hint, and faster with one.
- R-209 (should): gather pointing, image scale and site hints from every
  source available, in a fixed order of trust: coordinates already in the
  header, Objectica's own earlier solutions for the same rig and field, the
  StarBase index, and NightWatcher2. Record which source supplied the hint.
- R-203 (must): reference positions from Gaia DR3 with proper motion applied to
  the epoch of the frame, from a local copy, with an online fallback.
- R-204 (must): fit a distortion model of selectable order with outlier
  rejection, and report per-star residuals.
- R-205 (must): produce a 1-sigma uncertainty for every position and magnitude
  that combines centroid noise with the plate solution's own scatter, and test
  those uncertainties against the residuals actually obtained on known objects.
- R-206 (must): fit a photometric zero point per frame in a band the MPC
  accepts, and record which band and catalog.
- R-207 (should): write the solution back as standard coordinate keywords.
- R-208 (should): measure trailed images, since the exposures here trail most
  moving objects.

### 6.3 Finding objects

- R-301 (must): predict where every known minor planet and comet falls in a
  frame set from local orbit files, including the effect of the observer's
  position on the Earth, and measure at those places.
- R-302 (must): keep the local orbit files current on the MPC's update rate.
- R-303 (should): link detections across any number of frames into tracklets
  (runs of positions of one object), rejecting anything stationary. No fixed
  limit of 6 frames.
- R-304 (should): stack frames along a given motion (track and stack), with
  add, average and median.
- R-305 (may): search a grid of motions with no prior knowledge (synthetic
  tracking), on a GPU when present.
- R-306 (may): detect long streaks from fast objects and artificial satellites.
- R-307 (should): compute positions of known objects with planetary
  perturbations, so residuals are meaningful.
- R-308 (may): identify artificial satellites so they are not reported as
  minor planets.

### 6.4 Review

- R-401 (must): no measurement leaves the machine without an explicit approval
  by a person.
- R-402 (must): present each candidate with its evidence: blinking cutouts,
  profile fit, per-frame measurements, motion fit, nearby known objects.
- R-403 (should): blink, zoom, contrast, invert and overlay controls equivalent
  to Astrometrica's.
- R-404 (should): record who approved what and when, with the software version
  and settings that produced it.
- R-405 (should): annotate any plate-solved image, in single view and while
  blinking, with a marker and a label at the predicted position of every known
  minor planet and comet in the field. The label gives the designation and
  the name where one exists, and on request the predicted magnitude, the speed
  and direction of motion, and the uncertainty of the prediction where the
  orbit data supplies one.
- R-406 (should): the same annotation layer marks reference stars, other
  detections, candidates and measured positions, each kind in its own color
  and switchable on its own, with a faint-magnitude cutoff for known objects
  so a crowded field stays readable.
- R-407 (should): selecting a label opens what is known about the object
  (orbit class, predicted position against measured position if it was
  measured) and offers to measure it.
- R-408 (should): export the annotated view as an image file, and produce the
  same annotated image from the command line with no display.

### 6.5 Reporting and submission

- R-501 (must): write ADES in XML and PSV and validate against the IAU schema
  before anything else is done with the file.
- R-502 (must): enforce the tracklet rules of section 2.4 mechanically: no
  single positions, no near-duplicates, independent stacks, uncertainty
  precision.
- R-503 (must): read the MPC's lists of valid catalogs, bands and observatory
  codes at run time.
- R-504 (should): export MPC1992.
- R-505 (should): upload over HTTPS and poll for the outcome within the MPC's
  request limit. Every report goes to the MPC's test endpoint first.
- R-508 (must): sending to the MPC's live endpoint is disabled until enabled
  in the settings, and after that needs a separate approval for each report.
- R-506 (must): support the observatory code application: pick qualifying
  near-Earth asteroids for a night, track progress toward 10 objects on 2
  nights each, and assemble the qualifying report.
- R-507 (may): score new candidates with `digest2` and handle confirmation page
  follow-up.

### 6.6 Operation

- R-601 (must): every stage runs from the command line with no display.
- R-602 (must): a frame set arriving on disk can be processed through to a
  review-ready report with no interaction.
- R-603 (must): use all available cores.
- R-604 (should): use a GPU when present; give results on the CPU that agree
  within a stated tolerance, checked by the same tests.
- R-605 (should): a re-run with the same inputs, settings and catalog versions
  reproduces the same report.
- R-606 (should): appear in the NightWatcher2 web interface while running, and
  be triggerable from nightwatcher-ingest.
- R-607 (should): install from a Debian package with a systemd unit.
- R-608 (should): a data page in the web interface, and the same function on
  the command line, lists every external data set the pipeline uses (JPL
  planetary files, MPC orbit files, the reference star catalog) with whether
  it is installed, its size and its date, and downloads or refreshes each on
  request. The size is shown before a download starts, progress while it
  runs, and the result is checked against the size the server reported.
- R-609 (must): a stage that needs a data set that is not installed stops with
  a message naming the file and how to get it. It does not fall back silently
  to a less accurate method.

### 6.7 Orbits

- R-701 (should): for a tracklet from a single night, compute the range of
  orbits consistent with it. Use the result to reject tracklets that fit no
  possible orbit and to give a search region for the next night.
- R-702 (should): fit a full orbit, with the pull of the planets included, to
  measurements spanning several nights, and report the elements, their
  uncertainty and the residual of every measurement.
- R-703 (should): predict positions from a fitted orbit together with the
  region of sky the object could occupy given the orbit's uncertainty.
- R-704 (should): propose linkages between the site's own tracklets from
  different nights, and test each by whether one orbit fits them all.
- R-705 (must): never count an orbit fit as evidence that a detection is
  real. Vetting of the detection itself (R-402, R-502) stands apart from it.
- R-706 (should): show a fitted orbit in the review interface: elements in the
  conventional form, orbit class, and residuals against time.
- R-707 (may): prepare a linkage submission for the MPC when its thresholds
  are met (section 2.7), behind the approval of R-401.
- R-708 (should): the external orbit fitter is off until the person installing
  Objectica turns it on in the settings. The settings page shows that
  program's own usage terms and where to reach its author, and records that
  they were acknowledged, by whom and when.

### 6.8 Session planning

- R-801 (should): for a site and a night, list observable targets with the
  hours each is high enough, the Sun and Moon circumstances, predicted
  brightness, sky motion, and the longest exposure that will not trail.
- R-802 (should): draw targets from every list the site has a reason to
  observe: objects it measured that need another night, its own unconfirmed
  candidates (through R-703), the MPC's confirmation page, the near-Earth
  asteroids that qualify for the observatory code application, and an
  external priority service where one is configured.
- R-803 (should): rank targets by stated criteria that the observer can
  weight, and show the value of each criterion beside the rank.
- R-804 (should): learn how faint each rig reaches as a function of
  integration time and sky brightness from the pipeline's own results, and use
  that in place of a fixed limit.
- R-805 (should): keep a coverage map of the site's own work: for every frame
  set processed, its footprint on the sky, when, and how deep. Seed it from
  the existing archive.
- R-806 (may): build a coverage map of published survey pointings, naming on
  every view the surveys that are absent from it.
- R-807 (may): score candidate search fields by expected yield from own
  coverage, public coverage, distance from the ecliptic, and the depth the
  rig reaches there. Present the score as an estimate with its inputs shown.
- R-808 (should): compare the uncertainty region of each target with the
  field of view and say when more than 1 field is needed to cover it.
- R-809 (should): write the plan in a form a capture program can load, and as
  a plain list.
- R-810 (should): reprocess fields already in the archive as a search of
  their own.
- R-811 (may): report the site's pointings and non-detections to the MPC,
  behind the approval of R-401.
- R-812 (must): call outside services within their published usage terms, and
  send identifying contact details only when the observer has configured them
  for that service.
- R-813 (must): every outside service is a separate setting in the web
  interface, off by default, with its own contact address field where the
  service asks for one. No address, name, site code or credential is compiled
  into the software or stored in the repository, so that anyone can install
  Objectica and identify themselves, not its author.

## 7. Open questions

1. Answered 2026-12-10: the site holds no observatory code. Section 2.3 sets
   the first goal.
2. Which timestamp is the true mid-exposure for each capture program?
   Section 4 gives the measurements and the 2 explanations they allow.
3. Which passband should be reported for a one-shot color sensor: the green
   channel alone calibrated against Gaia G, or something else?
4. Which ADES version string does the MPC accept today (section 2.1)?
5. How are corrections to already-accepted measurements submitted? No
   documented procedure was found.
6. What residual size does the MPC treat as too large for a new code?
7. How faint does this telescope reach in a multi-hour stack? Section 5 rests
   on a published figure for a smaller instrument.
8. How far north does the Rubin survey reach in practice?
9. Answered 2026-12-10. JPL's services ask automated clients to identify
   themselves with "correct product name, version, and contact information"
   `[jpl:api]`. They may be used, with the contact address entered per
   installation in the settings (R-813).

## 8. Sources

All retrieved 2026-12-10. Saved copies with sha256 checksums are kept outside
the repository; the checksum ledgers list 235 MPC, 215 Astrometrica and 83
survey and planning files.
MPC documentation pages share the prefix
`https://docs.minorplanetcenter.net/mpc-ops-docs/`, written `docs:` below.

| Tag | Location |
|---|---|
| `[mpc:ades-format]` | docs:observations/ades-format/ |
| `[mpc:valid-ades-values]` | docs:observations/valid-ades-values/ |
| `[mpc:reporting]` | docs:astrometry/reporting-observations/ |
| `[mpc:getting-started]` | docs:astrometry/getting-started/ |
| `[mpc:discoveries]` | docs:astrometry/discoveries-and-credit/ |
| `[mpc:processing]` | docs:astrometry/mpc-processing/ |
| `[mpc:observatory-codes]` | docs:observatory-and-program-codes/observatory-codes/ |
| `[mpc:command-line-submissions]` | docs:observations/command-line-submissions/ |
| `[mpc:near-duplicates]` | docs:observations/near-duplicates/ |
| `[mpc:tycho-tracker]` | docs:observations/tycho-tracker/ |
| `[mpc:packed-designations]` | docs:designations/packed-designations/ |
| `[mpc:provisional-designations]` | docs:designations/provisional-designations/ |
| `[mpc:neocp-notes]` | docs:data-and-services/neocp-notes/ |
| `[mpc:faqs]` | docs:faqs/ |
| `[mpc:api-submission-status]` | docs:apis/submission-status/ |
| `[mpc:api-wamo]` | docs:apis/wamo/ |
| `[mpc:submission-tutorial]` | MPC documentation site, API submission tutorial notebook; locator unknown beyond the saved file name |
| `[mpc:goodsubmit]` | https://minorplanetcenter.net/iau/info/goodsubmit.xml.txt and goodsubmit.psv.txt |
| `[mpc:data-page]` | http://web.archive.org/web/20261205065222/https://minorplanetcenter.net/data |
| `[mpc:http-head]` | HTTP HEAD responses for the files under https://minorplanetcenter.net/iau/MPCORB/ |
| `[mpc:digest2-readme]` | https://raw.githubusercontent.com/Smithsonian/mpc-public/main/digest2/README.md |
| `[ades:description]` | https://raw.githubusercontent.com/IAU-ADES/ADES-Master/master/ADES_Description.pdf (title page "Version 16-Mar-2026") |
| `[ades:submit-xsd]` | https://raw.githubusercontent.com/IAU-ADES/ADES-Master/master/xsd/submit.xsd |
| `[ades:readme]` | https://raw.githubusercontent.com/IAU-ADES/ADES-Master/master/README.txt |
| `[mpc:identification-criteria]` | docs:identifications/acceptance-criteria/ |
| `[mpc:pointings-tutorial]` | MPC documentation site, Pointings API tutorial notebook; locator unknown beyond the saved file name |
| `[mpc:negative-observations]` | MPC documentation site, Negative Observations API tutorial notebook; locator unknown beyond the saved file name |
| `[mpc:neaobs-tutorial]` | MPC documentation site, NEA Observation Planning Aid tutorial notebook; locator unknown beyond the saved file name |
| `[mpc:api-get-orb]` | docs:apis/get-orb/ |
| `[mpc:pointing-data]` | docs:data-and-services/pointing-data/ |
| `[mpc:skycov-head]` | HTTP HEAD response for https://minorplanetcenter.net/iau/data/skycov.tgz |
| `[mpc:pointings-query]` | https://www.minorplanetcenter.net/mpcops/pointings/sky_coverage/ |
| `[css:telescopes]` | https://catalina.lpl.arizona.edu/about/facilities/telescopes |
| `[atlas:specs]` | https://atlas.fallingstar.com/specifications.php |
| `[ztf:home]` | https://www.ztf.caltech.edu/ |
| `[rubin:key-numbers]` | https://rubinobservatory.org/for-scientists/rubin-101/key-numbers |
| `[rubin:11000]` | https://rubinobservatory.org/news/11000-new-asteroids |
| `[rubin:feb2026]` | https://community.lsst.org/t/rubin-solar-system-february-2026-updates/11640.json |
| `[lsst:wfd]` | https://survey-strategy.lsst.io/baseline/wfd.html |
| `[lsst:minis]` | https://survey-strategy.lsst.io/baseline/minis.html |
| `[lsst:overview-2008]` | https://arxiv.org/abs/0805.2366 |
| `[tycho:sas-2020]` | https://storage.googleapis.com/tycho_data-1/docs/2020-sas-dparrott-paper.pdf |
| `[zhai:2024]` | https://arxiv.org/abs/2401.03255 |
| `[neos:known-model]` | arXiv 2310.20149, abstract as returned by the arXiv API |
| `[neofixer:api]` | https://neofixerapi.arizona.edu/targets/ |
| `[jpl:api]` | https://ssd-api.jpl.nasa.gov/ |
| `[assist:readme]` | https://raw.githubusercontent.com/matthewholman/assist/main/README.md |
| `[jpl:ephem-head]` | HTTP HEAD responses for 5 files under https://ssd.jpl.nasa.gov/ftp/eph/ (planets/bsp/, planets/Linux/de440/, planets/Linux/de441/, small_bodies/asteroids_de441/) |
| `[am:main]` | http://www.astrometrica.at/astrometrica.html |
| `[am:download]` | http://www.astrometrica.at/download.html |
| `[am:versions]` | http://www.astrometrica.at/versions.html |
| `[am:catalogs]` | http://www.astrometrica.at/catalogs.html |
| `[am:psf-paper]` | http://www.astrometrica.at/Papers/PointSources.pdf |
| `[am:help-*]` | Topics of the help file inside http://www.astrometrica.at/Astrometrica.zip: `ccd` is SettingsCCD, `program` is SettingsPrg, `dark` is LoadDarkFrame, `mod` is MovingObjectDetection, `verification` is Verification, `tutorial3` is Tutorial3, `objectid` is ObjectID, `overlay` is KnownObjectOverlay, `markings` is SelectMarkings, `export` is SaveAsJPEG |
| `[am:exe]` | Text strings read from the program file in the same archive. The program was not run. A string shows that a message or label exists, not how the program behaves |

What has and has not been checked: the 46 quoted passages in this document
were machine-checked against the saved copies on 2026-12-10 and all 46 were
found. Tables of field
names, column layouts and update rates were read from the sources but not
checked item by item. No independent review of this document has been done.
