<!--
  Author:        David Gilinsky
  File:          docs/design-known-objects.md
  Purpose:       Design for review: how milestone 3 predicts where known
                 minor planets fall in a frame, measures them, checks the
                 measurements against their orbits, and writes a validated
                 report, with the interfaces, the decisions made and the
                 order of building.
  Created:       2026-12-11
  Last Modified: 2026-12-14
  Version:       1.0 (milestone complete at step 8; steps 9 and 10 moved
                 to milestones 6 and 9)
  License:       GPL-3.0-or-later
-->

# Design: known objects, from orbit to report

Draft for review, as of 2026-12-11. It covers milestone 3 of the
[architecture](architecture.md): the `orbit` and `report` libraries, the
command-line part of `data`, the measurement of known objects (the
architecture's path A), and the target planner. Section 11 lists the
decisions already made and the ones still David's to make, and section 12
the order of building.

Two research reports and one survey stand behind it, all saved locally under
`evidence/m3/` with checksum ledgers: `mpc/REPORT.md` (orbit files,
designations, ADES, the observatory code application; 563 quotations
machine-checked), `ephem/REPORT.md` (ASSIST, REBOUND, the correction terms,
JPL Horizons; 227 quotations machine-checked) and `archive/` (known objects
in the frames already taken). They are cited below as the MPC report and the
ephemeris report with a section number. A figure marked **observed** was
read from a saved file; one marked **derived** was computed, and says from
what. Text in quotation marks is copied from a saved source and was checked
against the saved copy. Neither report has had an independent review.

## 1. What goes in and what comes out

In:

- The solved frames of a sequence, each with its source table (positions on
  the sky with checked uncertainties, magnitudes) and its mid-exposure time,
  as milestone 2 writes them.
- The observing site: longitude, latitude and height from the observatory
  file.
- The MPC's orbit file for minor planets, and JPL's 2 planetary data files.

Out:

- For each frame, the known objects predicted to lie in it, with predicted
  position, motion and magnitude.
- For each object found, a measurement per frame: position, magnitude,
  uncertainties, and the residual against the orbit (measured minus
  predicted, along and across the direction of motion).
- For a night, a report in ADES form that passes the MPC's schema and
  Objectica's own checks of the rules the schema cannot express. Nothing is
  sent anywhere in this milestone.

The first use is the observatory code application: measurements of at least
10 numbered near-Earth asteroids, each on 2 nights, whose residuals show
that the site, the clock and the reductions are sound (requirement R-506).

## 2. What the archive already holds

**Derived** on 2026-12-11 (`evidence/m3/archive/`): the 93 sequences of the
archive were screened against the 1599031 orbits of the MPC's file by
two-body motion seen from the Earth's center.

| | |
|---|---|
| Object-in-sequence cases brighter than V 19 | 242, in 43 of the 93 sequences |
| Distinct objects | 103 |
| Brighter than V 16 / 17 / 18 | 5 / 10 / 27 objects |
| Motion on the sky | median 0.55 arcsecond per minute, fastest 7.65 |
| Fields with the most cases | M1 (82), M104 (53), NGC 4438 (44), NGC 1514 (30) |

These are frames taken for other purposes, so they are test material and not
a plan for the code application, which needs numbered near-Earth asteroids
fainter than magnitude 16 on 2 nights each (MPC report, section 9). The
103 move at a median 0.55 arcsecond per minute, a main-belt rate, and how
many of them are near-Earth asteroids was not counted. Slow objects exercise
the same code but test the clock less sharply.

One object was followed through by hand to see whether milestone 2's output
is good enough to build on. (1241) Dysona is in 4 raw frames of 2025-11-09
(UT) at magnitude 14.5 to 14.7. Measured minus JPL Horizons' prediction, in
arcseconds; closer to 0 is better:

| Frame | In right ascension | In declination | Uncertainty Objectica claimed |
|---|---|---|---|
| 1 | +0.001 | -0.009 | 0.028, 0.029 |
| 20 | -0.000 | +0.041 | 0.044, 0.046 |
| 40 | +0.047 | +0.021 | 0.075, 0.076 |
| 60 | +0.090 | +0.156 | 0.129, 0.136 |

Every residual is within 1.2 times its claimed uncertainty. The limits of
this check: 1 object on 1 night, moving 16.5 arcseconds per hour, which
tests the clock only to about 5 seconds; and Horizons was asked for the
position seen from a public survey site standing in for the real one, a
difference of about 0.02 arcsecond at that distance.

## 3. Orbit data

### 3.1 The MPC's orbit file

`MPCORB.DAT` is fixed-width text, 202 characters a record, after a header
that ends at a line of dashes (MPC report, section 1). It was 95 MB
compressed on 2026-12-11 and nearly all of its records share 1 epoch of
osculation (2026-06-09). `orbit` reads it once and keeps a compact binary
copy, tied to the text file's size and time of last change, because the
screening of section 4.1 wants all the records in memory at every run.

The record gives elements rounded to 0.00001 degree. **Derived** in the
ephemeris report, section 5.4: 1 step of that rounding in mean anomaly is
0.06 arcsecond for a main-belt object and 0.7 arcsecond for one 0.05 au
from the Earth. The file therefore serves to find objects, and not to judge
measurements.

#### As built (step 2)

`src/orbit/orbit_file.cpp` reads the file, plain or gzip, on all cores, and
`objectica orbits <file>` shows what it holds or one object's orbit
(`--find`). The file's own header is carried into the binary copy, since
the MPC allows software to keep the data "as long as this header is
included".

**Observed** on the file of 2026-12-11 (`evidence/m3/orbit_file/`):

| | |
|---|---|
| Orbits read / lines not understood | 1599031 / 0 |
| Numbered | 895910 |
| Near-Earth, by the file's flag | 43411, of which 3874 numbered |
| At the commonest epoch / other epochs | 1597213 / 314 |
| Time to read the gzip text | 2.7 seconds |
| Time to read the binary copy (154 MB) | 0.15 second |

As an independent check, a Python script that slices the same columns read
the same file: all 16 fields of all 1599031 records agree (25584496 values
compared, 0 differing). Every designation in the file also unpacks and packs
back to itself.

The file answered 2 questions the research left open: the 3 sections are
separated by 1 blank line each, and 132 records have a blank H, which the
reader keeps as "not a number". 1238 have a blank uncertainty parameter.

The 3874 numbered near-Earth asteroids are the pool the code application's
targets come from, before brightness, motion and sky position cut it down.

### 3.2 Orbits good enough for residuals

Decided (section 11): the MPC's orbits API supplies the orbit for any object
Objectica measures, as a Cartesian state with its covariance, 1 object per
request (MPC report, section 4). Responses are cached on disk by object and
by the orbit's epoch. The API is an outside service, so by requirement R-813
it is a setting, off by default. With it off, residuals are computed from
the rounded file and marked as limited by that rounding.

#### As built (step 8)

`src/data/mpc_api.cpp` reads the API's answer, asks for 1 object, and
keeps what came back in the data folder (`mpc_orb/<packed>.json`).
`objectica known --measure --mpc-orbits` takes each candidate's orbit
from it. The API is asked only when the observatory file's `mpc` section
sets `online`; an answer kept from before is used either way, and one
older than `orbit_max_age_days` (30) is asked for again. Requests are
half a second apart, against the MPC's limit of 5 a second. A request
carries the object's designation and nothing else.

**Observed** in 5 answers fetched on 2026-12-12 (`evidence/m3/mpcapi/`):

- The answer holds 3 element sets, Cartesian, cometary and Keplerian,
  each with uncertainties and a covariance. Its system is named
  `Ecliptic`, frame `ICRF`, with the obliquity 84381.448 arcseconds, and
  its epoch is a modified Julian date in `TDT`.
- For (433) the Keplerian set is the orbit file's record with more
  digits (a 1.4582437174251626 against 1.4582437), at the same epoch.
- **Derived** (`check_car_against_kep.py`, 4 objects): the Cartesian
  set rebuilt from the Keplerian one as heliocentric, ecliptic, with the
  Gaussian constant agrees with the Cartesian set given within 5e-15 au
  in position and 4e-14 au a day in velocity. So the Keplerian set is read and put
  through the same code as the orbit file's elements; no second path
  from a state was written.
- An object the MPC does not know comes back with status 200 and an
  empty list, not an error.

What is not read: the covariance, and non-gravitational terms. An orbit
that says it has such terms is refused.

**The design changed here.** The draft meant the API to remove the
rounding from residuals. Measured on the 2 M1 nights, it changes little:

| | 2025-12-15, orbit file | API | 2025-12-17, orbit file | API |
|---|---|---|---|---|
| Objects' mean residuals differ by, in RA | 0.161" | 0.158" | 0.426" | 0.394" |
| The same in declination | 0.093" | 0.092" | 0.115" | 0.124" |
| Scatter over claimed uncertainty | 1.22 | 1.22 | 0.95 | 0.96 |
| Clock offset, seconds | -0.6, give or take 2.7 | -0.2, give or take 2.7 | -16.5, give or take 16.9 | -19.1, give or take 15.9 |

The rounding of the orbit file is therefore not what limits these
residuals; the measurements are. The API's real addition is the orbit's
uncertainty, which is not yet used: `--orbit-sigma` is still 1 figure
for every object.

The MPC's lists of bands, catalogs and observatory codes come the same
way: `objectica data fetch lists` asks the API for each (the 3 answers
fetched through it on 2026-12-12 equal, byte for byte, the copies saved
by hand that morning: 58 bands, 70 catalogs, 2745 codes). `report` uses
them in place of the shipped lists when the data folder holds them, and
then also requires the observatory code to be one the MPC lists, or XXX.
Modes and notes have no API and stay with the shipped file.

### 3.3 Designations

Packed and unpacked forms of numbers, provisional designations and comet
designations are converted both ways by rule (MPC report, section 3), with
the MPC's worked examples as test cases. 3 corners are open there: numbers
above 15396335, 2-letter comet fragments, and the 10-character form the API
returns. Built in step 2 for minor planets (`src/orbit/designation.cpp`, 38
examples both ways); comet designations wait for step 10.

### 3.4 Comets

The comet file has a different layout and no reliable brightness: for
2P/Encke the MPC's and JPL's parameters give magnitudes 3.3 apart
(ephemeris report, section 10.2). Comets also need non-gravitational
forces, and where the MPC publishes those parameters is not established.
Comets are read and screened in this milestone so that one in the field is
reported as present; measuring them against an orbit waits (section 12,
step 10).

## 4. Predicting positions

### 4.1 Stage 1: screening by two-body motion

Every orbit in the file is advanced from its epoch to the frame's time as a
fixed ellipse about the Sun and tested against the field, widened by a
margin. The margin has to grow with the time between the orbit's epoch and
the frame, because the planets' pull is left out. The ephemeris report,
section 9, estimates the drift from a model of random orbits (**derived**,
not from real objects): for main-belt orbits at most 1.3 arcseconds after
30 days, 13 after 100 and 11 arcminutes after 500. What real objects
showed is in the record below.

The rule proposed: margin = 3 times the model's largest drift at that span,
added to the field's half-diagonal. Near-Earth objects are few (43395
records in the saved file) and drift far more near the Earth, so every one
within a few degrees goes to stage 2 regardless. The margin rule is to be
replaced by measurement once stage 2 exists: the distance between stage 1
and stage 2 positions over the archive's 242 cases is the real drift.

The survey script did this for 93 sequences in 6 minutes 19 seconds in
Python. In C++ over all cores the target is under 1 second a frame.

#### As built (step 3)

`src/orbit/two_body.cpp` solves Kepler's equation and places a body on its
ellipse in the star catalog's axes. `earth_approx.cpp` gives the Earth's
place about the Sun from JPL's approximate elements of the Earth-Moon
barycenter, with no data file. `screening.cpp` forms the observer (at the
site, or at the Earth's center when no site is known), allows for
light-time, computes the H, G magnitude, and tests every orbit of the file
against a field on all cores. `objectica known <frame or sources.fits>`
lists the candidates; with `--date`, `--ra`, `--dec` and `--radius` it
needs no frame. The orbit file is named with `--orbits` or
`$OBJECTICA_ORBITS` until the `data` command exists.

The margin of each object is 3 times the model's drift at its span, plus
the observer's position error seen from the object's distance, and never
more than 0.5 degree. A near-Earth object within 2 degrees of the field is
kept whatever its margin. An orbit whose margin had to be cut to 0.5 degree
is marked as too old to place.

Each piece against a reference that shares no code with it (**observed**,
`evidence/m3/screening/`, 2026-12-11; smaller is better throughout):

| Piece | Reference | Largest difference |
|---|---|---|
| Position on the ellipse | 50-digit arithmetic, 40 ellipses, eccentricity to 0.99 | 2.8e-15 of the semimajor axis; 6.8e-13 with full Julian dates, whose rounding (40 microseconds) sets the limit |
| Astrometric place, with Horizons' own Earth | Horizons, Eros and Phaethon, 2 days from the elements' epoch | 0.0094 arcsecond |
| H, G magnitude | the same tables | 0.0006 magnitude (Horizons prints 3 decimals) |
| Shift from the Earth's center to a site | 2 Horizons tables of Eros, 5 instants, shifts of 1.0 to 3.2 arcseconds | 0.0001 arcsecond |
| The approximate Earth | Horizons' Earth, 3653 dates, 1990 to 2060 | 0.000135 au (20222 km); median 0.000047 au |

The 0.0094 arcsecond is the Sun's own motion during the light-time, which
a heliocentric calculation leaves out; stage 2 works from the solar
system's barycenter and does not have it. The 4 constants of the H, G
phase function are in no saved source; the agreement with Horizons'
printed magnitudes is what holds them.

The approximate Earth is the largest error of stage 1 at spans under 100
days: 0.000135 au is 28 arcseconds seen from 1 au. JPL states its elements
valid for 1800 to 2050; the measurement above runs to 2060 and the code
refuses dates outside 1800 to 2060.

**The whole command against Horizons on real objects** (40 objects from the
archive's fields, each at its sequence's middle time, seen from the Earth's
center; `drift_check_2026-12-11.txt`). A ratio under 1 means the margin
held.

| Objects | Span from the orbit's epoch | Distance | Off Horizons | Off, over the margin |
|---|---|---|---|---|
| 39 not near the Earth | 59 to 212 days | 0.76 to 4.32 au | 6.7 to 46 arcseconds, median 24.5 | at most 0.49 |
| 2026 CC, a near-Earth object | 125 days | 0.021 au | 3259 arcseconds (0.9 degree) | 1.8 |

The margin held for all 39. Within one night's set the distance off falls
as 1 over the object's distance (**derived**: on 2026-03-26 the product is
13.9 to 14.5 arcsecond au for 6 objects), which is the signature of the
observer's position and not of the orbit; so most of what is seen here is
the approximate Earth. 2026 CC passed 0.021 au from the Earth and was 0.9
degree from its two-body place, outside its capped margin and inside the
2 degree reach that keeps near-Earth objects; it is 1 case, and Horizons'
orbit for an object observed for days may itself differ from the MPC's.
(1241) Dysona, the object measured by hand in the research pass, is put
11.0 to 11.2 arcseconds from where it was measured in 4 frames, 212 days
before its orbit's epoch (**derived**, `summary_2026-12-11.txt`); the 24
arcseconds quoted earlier came from the Python prototype, which left out
light-time and the site.

**Against the Python survey**: given the survey's fields, times and limit,
`objectica known` finds 242 of its 242 cases and puts no other object in
those fields (`compare_survey_2026-12-11.txt`).

**Speed**: all 1599031 orbits are screened in 0.064 to 0.066 second on this
machine's 80 threads (7 runs), and a whole run of the command, loading the
binary copy included, takes 0.24 second. The target was under 1 second.

16 deliberate faults were put into the 3 files one at a time. The tests
caught 15; the one missed put the site on the wrong side of the Earth, and
the site-shift row of the table above is the test added for it, after
which all 16 are caught. The first run of that harness reported 16 of 16
falsely, because a restored file kept its old time stamp and the faulty
object was never rebuilt. Step 2's own fault injection had used the same
method, so it was repeated with the corrected harness: 4 of its 6 faults
were caught, not the 6 reported at the time. The orbit file tests now
have a record whose numbers fill their columns and a binary copy tested
for size and time separately, and catch all of 16 faults
(`evidence/m3/orbit_file/fault_injection_repeat.txt`).

What step 3 does not do:

- Positions are for finding, not judging. Nothing here is compared with a
  measurement, and `objectica known` says so in its output.
- The drift figures in the margin are still the model's. The check above
  mostly measured the approximate Earth; the drift of real orbits is to be
  measured when stage 2 supplies an exact Earth (step 5), and the observer
  is already an input to the screening so that it can be exchanged.
- Orbits with epochs years from the frame (1818 records in the file have
  an epoch other than the commonest) cannot be placed by two-body motion;
  they are tested with the 0.5 degree margin and marked.
- The near-Earth reach of 2 degrees rests on 1 real case.
- UT1 - UTC and polar motion are taken as 0, which is far below what
  screening can see. The site's height is taken as given in the
  observatory file, above sea level, where the formula wants it above the
  ellipsoid; the tens of meters between them do not matter here and will
  in step 5.
- Comets are not read or screened yet (step 10).

### 4.2 Stage 2: precise positions with ASSIST

ASSIST integrates a test particle under the Sun, planets, Moon and 16
massive asteroids read from JPL's files, with relativity, on top of
REBOUND's integrator. A trial was built and run on 2026-12-11
(`evidence/m3/assist_trial/`). All of the following is **observed** in that
trial unless marked.

| Question | Result |
|---|---|
| Which versions | REBOUND tag 4.6.0; ASSIST commit `69e003e` on `main`, whose `version.txt` reads 1.2.0 |
| Does it build without REBOUND's display and web server | Yes: 32 and 5 C files, no errors, 38 compiler warnings, about 23 seconds on 1 core |
| What it needs from the system | The C library and the math library only |
| Earth's position against Horizons, 4 dates | 0.03 m apart |
| Eros carried 186, 190 and 194 days from Horizons' own state | 1.8, 1.9 and 2.0 m from Horizons' state at those dates |
| The same orbit run back to its start | 0.005 m from where it began |
| Time for 1 orbit over 500 days | 0.005 second (62 steps) |
| 100 orbits in 1 simulation, and in 100 simulations | 0.16 and 0.51 second |

For scale, 2 m at Eros's distance that month (2.65 au) is 0.000001
arcsecond. The model and the integration are therefore not what limits a
residual; the orbit is (section 3.2). The timing replaces the ephemeris
report's estimate, which was 2 to 100 milliseconds an orbit.

3 things the trial settled that change how the libraries are used:

- **The tags cannot be trusted.** ASSIST's tags `v1.2.0`, `v1.2.1` and
  `v1.2.2` all name one commit whose `version.txt` reads 1.1.9. The
  libraries are pinned by commit hash.
- **The headers do not compile as C++** (61 errors from `rebound.h`). One C
  file in `src/orbit/` includes them and offers plain C functions and
  types; nothing else in Objectica sees REBOUND or ASSIST.
- **Integrating replaces the program's SIGINT handler** on every call.
  Objectica's daemon will want its own handling of an interrupt, so the C
  file saves and restores the handler around each call. Whether that is safe
  with several threads integrating at once is open; until it is tested,
  integrations run on 1 thread, which the timing above allows.

They enter the build as git submodules under `third_party/`, pinned by
commit (decided 2026-12-12, section 11). Objectica's own CMake compiles
them as 2 static C libraries without the project's warning flags. Both are
GPL version 3 or later (ephemeris report, section 3.6).

JPL's 2 data files (`de440.bsp` and `sb441-n16.bsp`, 765527040 bytes
together, **observed** on download) are found through the `data` command of
section 8. A stage that needs them and does not find them stops and says
which file is missing (requirement R-609).

#### As built (step 5)

REBOUND (tag 4.6.0, commit `e3b07aa`) and ASSIST (commit `69e003e`) are
submodules, compiled when `OBJ_WITH_ASSIST` is on, which is the default.
`src/orbit/assist_shim.c` is the one file that includes their headers; it
offers 5 plain C functions (open, close, the files' span, the Sun's or the
Earth's state, and carrying a body from a state to a list of times).
`src/orbit/precise.cpp` is stage 2 in C++, behind an `Ephemeris` interface
that the program fills with ASSIST and the tests can fill with a stand-in:

- `orbit_start`: the state on the ellipse at the elements' epoch, moved from
  the Sun's center to the barycenter with JPL's Sun. The speed comes from
  the semimajor axis and the Gaussian constant, since the file's mean
  motion is the same quantity rounded to 8 decimals.
- `precise_observer`: JPL's Earth plus the site's vector of section 4.3,
  with UT1 - UTC from the IERS file when it reaches the date.
- `predict_precise`: 3 light-time passes, then the astrometric place,
  distances, phase angle and H, G magnitude.

`objectica known` integrates every screening candidate and reports where
each falls, with its motion from a second place 10 minutes later. When
JPL's files are not installed it stops and names them (R-609); `--screen`
lists the screening alone. A build without ASSIST lists the screening and
says that no orbit was integrated.

Against JPL Horizons (**observed**, `evidence/m3/assist/`, 2026-12-12;
smaller is better throughout). Horizons shares no code with Objectica,
ASSIST or REBOUND.

| What | Reference | Largest difference |
|---|---|---|
| The Earth from the files | Horizons' Earth, 4 dates | 0.030 m |
| Eros carried 186 to 194 days from Horizons' state | Horizons' states there | 1.97 m; run back to its start, 0.0046 m |
| Eros's astrometric place from a survey site, starting from Horizons' state | Horizons' observer table, 5 instants over 8 days | 0.000017 arcsecond |
| The same from the Earth's center | the same table | 3.18 arcseconds, so the site's vector is doing its work |
| Distance from the observer | the same table | 4.3e-11 au (6 m) |
| H, G magnitude | the same table | 0.0005 (Horizons prints 3 decimals) |

3 of Horizons' columns are defined differently from Objectica's, by the
table's own notes, and are held only loosely. Its distance from the Sun is
to where the Sun was when its light left for the body (4.8e-9 au from
Objectica's, and 1.1e-11 when the Sun is taken its way). Its
Sun-target-observer angle includes stellar aberration (0.0018 degree
apart). Its rates are of the apparent place in the equator of date, not of
the astrometric place (0.24 arcsecond per hour apart on a motion of 89).
Objectica's motion on the sky therefore has no reference of its own; it is
the difference of 2 places that each have one.

**From the MPC orbit file's elements** the result is limited by the file
and not by the integration. The 40 real objects of the step 3 check were
run again through `objectica known`, seen from the Earth's center, against
the same saved Horizons places (**observed**,
`stage2_vs_horizons_2026-12-12.txt`):

| | Two-body (step 3) | Integrated (step 5) |
|---|---|---|
| 39 objects not near the Earth, 59 to 212 days from the epoch | 6.7 to 46 arcseconds off | at most 0.096 arcsecond off |
| 2026 CC, 0.021 au from the Earth, 125 days from the epoch | 3259 arcseconds off | 0.39 arcsecond off |
| All 40: median / 90th percentile / largest | | 0.038 / 0.084 / 0.388 arcsecond |
| Within 0.05 / within 0.1 arcsecond | | 28 of 40 / 39 of 40 |

What is left has 2 causes this check cannot separate: the file's rounding
(a mean anomaly to 0.00001 degree is 0.02 arcsecond along the orbit seen
from 1 au, **derived**), and the difference between the MPC's orbit and
JPL's for the same object. Residual-grade orbits come from the MPC's orbits
API in step 8.

Time (**observed**, `known_real_frame_2026-12-12.txt`): 1 candidate
integrated over 212 days in 0.003 second.
Integrations run 1 at a time behind a lock; 4 threads asking at once get
answers equal to the bit to 1 thread's.

2 things the tests found:

- **ASSIST crashes for a time far outside its files** (a segmentation
  fault at 10 million days, in `assist_spk_target_pos`) where its header
  promises an error code. The C file now checks the files' span, JD
  2287184.5 to 2688976.5, before every call.
- A heliocentric calculation leaves out the Sun's motion during the
  light-time. A stand-in ephemeris whose Sun drifts (at an invented
  speed) showed it as 0.003 arcsecond; step 3 measured the real effect as
  0.0094 against Horizons.

**On real frames** (`dysona_stage2_2026-12-12.txt`): for (1241) Dysona in
the 4 frames of section 2, 212 days before the file's epoch, the integrated
place from the frame's own site is 0.044 to 0.050 arcsecond from the
Horizons table used there, where the two-body place was 11 arcseconds off.
That table is for a survey site standing in for the real one, about 0.02
arcsecond of parallax away.

**Whether the tests can fail** (`fault_injection.txt`): 31 faults were put
in 1 at a time. The first run caught 28, missed 2 (2 digits of the
Gaussian constant exchanged; the direction of motion when the second place
is the earlier one) and 1 fault did not compile. Tests were added for the
2, the third was rewritten, and all 31 are now caught. 7 of the 31, all in
the C file, are caught only by `assist_test` with JPL's files at hand
(`OBJ_TEST_JPL`); CI has no such files and would not see them.

Limits:

- **The site's height** is taken from the observatory file as if above the
  ellipsoid; the file holds height above sea level. The tens of meters
  between them move an object 0.05 au away by under 0.001 arcsecond
  (**derived**: 30 m over 7.5e9 m).
- **UT1 - UTC is used only when the data folder's file reaches the date.**
  The daily file covers 90 days either side of its fetch, so archive frames
  fall outside it and take 0, which the command reports; the cost is in
  section 4.4.
- **Bending of light by the Sun is not applied** (0.004 arcsecond at 90
  degrees from the Sun).
- **No object within 0.05 au has a Horizons reference from a site.** 2026
  CC was checked from the Earth's center only.
- **Thread safety is by exclusion**, not by proof that ASSIST is safe.
- **Nothing here is compared with a measured source**; that is step 6.

### 4.3 The observer

Built (step 1, pull request 21): `src/orbit/` gives the site's position
relative to the Earth's center in the star catalog's axes at a UTC instant,
with the time scales it needs. It was written here from USNO Circular 179
and the IERS Conventions' tables and tested against ERFA, which it matches
within 0.11 m over 1990 to 2060. Its limits are stated in its headers; the 2
that matter here:

- UT1 - UTC and the pole's position are inputs. Left at 0 they cost up to
  419 m and 11 m, which is 0.012 arcsecond for an object 0.05 au away and
  0.0003 at 2 au. The reader for the IERS file is built (step 4,
  section 8); stage 2 is the first to use it.
- Height is taken above the ellipsoid. The MPC asks for altitude above the
  geoid, and its own pages name 3 different geoid models (MPC report,
  conflict 6). The site record must say which height it holds.

### 4.4 From a state to a position on the sky

The steps, with what leaving each out costs for an object 0.05 au away and
for one 2 au away (**derived**, ephemeris report, section 6.2):

| Step | Cost if left out | Done |
|---|---|---|
| Light-time, iterated twice | 13.8 arcseconds at either distance | yes |
| Observer at the site, not the Earth's center | up to 176 and 4.4 arcseconds | yes |
| Leap seconds | 0.83 and 0.021 arcsecond per second | yes |
| Precession and nutation of the site vector | 1.16 and 0.029 arcsecond | yes |
| UT1 - UTC | up to 0.012 and 0.0003 arcsecond | when the file is at hand |
| Bending of light by the Sun | 0.004 arcsecond at 90 degrees from the Sun | no |
| Stellar aberration | none: object and reference stars shift alike | no |

The result is the astrometric position, the kind the MPC's residuals and
Horizons' first quantity both use. Motion on the sky is taken by
differencing 2 such positions.

### 4.5 Predicted brightness

For minor planets the H, G formula, which reproduces Horizons' magnitude for
Eros to its last printed digit (ephemeris report, section 10.1). It gives V,
and the frames are on Gaia G. 2 readings of the V to G step differ by 0.1 to
0.2 magnitude (ephemeris report, section 10.3); until that is settled the
prediction is used only to decide whether an object is worth looking for,
with a margin of 1 magnitude, and never as a measurement.

## 5. Finding and measuring the object

### 5.1 In single frames

For each predicted object in each frame, the source table is searched within
a radius of the prediction: 3 times the combined uncertainty of prediction
and measurement, and not less than 2 arcseconds. Then:

- 1 source inside: it is the candidate. Its position, magnitude and
  uncertainties are already in the table.
- None: the object is recorded as not found in that frame, with the frame's
  limiting magnitude beside the prediction.
- More than 1, or a source that is also a catalog star: the frame is set
  aside for that object. A measurement blended with a star is worse than
  none, and the MPC's note for it ("I Involved with star") exists for the
  cases a person decides to keep.

Across the frames of a night the candidates must then agree with each other:
their residuals should not jump, and the motion they show should be the
motion predicted. A candidate that disagrees with the rest is dropped and
said to be.

A source trailed by its own motion during the exposure is already fitted as
a trail by milestone 2, and its middle is the position at mid-exposure.
That holds for bright trails only: milestone 2 tries the trailed model on
a source that is visibly stretched, and a faint minor planet is not. Step
6a below is what measures those.

#### As built (step 6a): known objects measured as trails

`objectica known --measure --frames <folder>` measures every object it
finds a second time, from the frame's pixels, as the trail its motion left
(`src/phot/known_trail.cpp`):

- The trail's length on the sky is the predicted rate times the exposure,
  and its direction the predicted position angle. Both ends are carried to
  the detector through the frame's plate solution.
- The frame's star shape at that place is drawn along that segment and
  fitted with only the position and the flux free, starting from the
  table's source. The middle of the segment is the object's place at
  mid-exposure.
- The fit's uncertainty replaces the star fit's inside the total the
  table carries: the frame's own factor is applied to it, and the floor
  and the plate solution's part are kept. The magnitude moves by the ratio
  of the 2 fluxes.
- A trail fit is used only if it is of the source the table found: at
  least half that source's flux, and no further from it than half the
  trail's length and 1 star width.
- Where the trail fit fails or is not used, or the frame is not in the
  folders given, the table's own measurement stands and the count of such positions is
  printed. With no `--frames` the command says its positions fit moving
  objects as stars.

The frame of a table is found by name: the table's name with `.sky.fits`
or `.sources.fits` replaced by `.fits`. The frame is read and its sky and
star shape found again, without measuring its other sources. The `KNOWN`
table gains `TRAILED` and `TRAIL` (the length in arcseconds).

**On synthetic trails of known place** (`tests/known_trail_test.cpp`,
about 195 faint trails 2 star widths long): fitted as trails their errors
along the motion are 1.16 times the claim and 1.12 across; fitted as
stars, 2.62 and 1.28. The trail fit's positions are also closer to the
truth along the motion (1.07 against 1.47 pixels).

**On the 2 real nights** (`evidence/m3/trail/known_measure/`). A ratio
of 1 means the claimed uncertainties are right:

| | 2025-12-15, 300 s, from tables | with frames | 2025-12-17, 600 s, from tables | with frames |
|---|---|---|---|---|
| Positions measured as trails | none | 589, and 4 kept as stars | none | 31, and 3 kept as stars |
| Positions kept, dropped | 581, 4 | 584, 1 | 22, 2 | 24, 0 |
| Scatter over claimed uncertainty | 1.52 | 1.22 | 2.30 | 0.95 |
| Floor that would bring it to 1 | 0.295" | 0.199" | 0.638" | none needed |
| Objects' mean residuals differ by, in RA | 0.256" | 0.161" | 0.653" | 0.426" |
| Clock offset | -2.6 s, give or take 3.1 | -0.6, give or take 2.7 | -38.0, give or take 23.5 | -16.5, give or take 16.9 |

A report written from those 2 nights measured as trails passes both
layers; its median `rmsRA` is 0.45 arcsecond where step 7's report of
the same field had 0.36, and its median magnitude is 0.10 brighter, the
trail fit catching light the star fit left out.

**Limits.**

- The 1.22 that remains on the first night is not explained. The
  synthetic trails show 1.12 to 1.16 with the right model, so part of it
  may be how the fit's claim behaves for sources this faint, which is not
  established.
- Uniform motion in a straight line over the exposure is assumed, and
  that the header's exposure is the time the shutter was open.
- The trail comes from the orbit, so an object whose orbit is poor gets a
  wrong trail. On synthetic trails a length twice the true one gives
  worse positions than the right one.
- 1 field, 1 rig, 2 nights.
- Measuring from frames reads every frame again: the first night's 72
  frames of 61 megapixels took 61 seconds, against 12 from the tables
  alone.
- The trail fit as wired into the command is tested end to end only where
  JPL's files are, since predicting needs them; CI runs the arithmetic's
  tests alone. Fault injection, second pass: of 22 faults, 14 (all those
  in the library) are caught as CI runs the tests and 7 (in the command)
  only with JPL's files; 1 of those 7 was run alone after being rewritten
  to compile. 1 is missed: taking a fit that reported failure, which the
  check on its flux and place also turns away in every case tried. The
  first pass (23 faults: 13, 5, 3 missed, 2 not compiled) found that a
  fit of bare sky could have been used, which that check now prevents.

#### Beyond the M1 field (2026-12-14)

The 15 archive sequences south of declination +17, never run before,
were solved and measured with the frames after the star catalog's bands
for declination -18 to +16 were installed
(`evidence/m3/south/`). Up to 16 frames a sequence, raw: 232 of 240
frames solved. 4 of the 8 refused had too few stars that could be fitted
for the star shape, 1 failed with "the starting shape is not a shape",
and 3 left no message in the log. That 1 was a fault, since mended: on a
frame whose stars are 1.4 pixels wide the polynomials describing the
star shape gave no shape at all at 1 place in 81, and the first source
there stopped the whole frame. The description now answers with a round
star of the frame's median width wherever it gives no shape, says over
how much of the frame that is, and the frame solves
(`Psf_field::shape_at`, `unusable_share`).

12 sequences gave predictions: 5 nights of M104 and 7 of NGC 4438, all
with the 185 mm refractor. 830 predicted positions, 262 found, 261 of
those measured as trails.

| | M1 field (step 6 and 6a) | M104 | NGC 4438 | The 12 together |
|---|---|---|---|---|
| Found at V 17 to 18 | 63% | 85% | 77% | 80% |
| Found at V 18 to 19 | 30% | 19% | 19% | 19% |
| Cases of 3 or more positions | 46 | 16 | 11 | 27 |
| Median of the cases' mean residuals | 0.215" | 0.259" | 0.205" | 0.245" |
| Scatter over claimed uncertainty, along the motion | 1.22 to 1.28 | 1.31 | 1.18 | 1.26 |
| The same across the motion | 1.16 | 1.19 | 1.26 | 1.22 |

The M1 column's first 3 rows are from step 6's run without trail fits
and its last 2 from step 6a's 2 nights with them, so the columns are
not measured alike in every row. What the new fields show:

- With trail fits the excess along the motion is no larger than across
  it, in 2 more fields. The trail fix holds beyond the field it was
  found in.
- About 1.2 remains in both directions, as on the M1 nights and on
  synthetic trails. It is the same in every field tried, which points
  at how a faint source's uncertainty is stated and not at any 1
  field.
- The 2 brightest cases, (2869) at V 15.5 on 2 nights, have mean
  residuals of 0.064 and 0.067 arcsecond.

**The remainder, studied (2026-12-14).** Derived from the 850 kept
positions of 50 object-nights (M1, M104, NGC 4438) and from synthetic
frames; outputs and scripts under `evidence/m3/faint/`. A ratio is scatter
over claimed uncertainty, and 1 means the claims are right.

- *The fit itself is not the cause.* On synthetic stars and synthetic
  trails of known place, each frame with its own noise and every source
  fitted whether or not it would be detected, the ratio is 0.98 to 1.02
  at a signal to noise of 8 or more. It rises below that: 1.05 to 1.08
  near 6, 1.18 near 4.5, 1.35 to 1.4 near 3.3, with 4% to 8% of fits
  beyond 3 claimed sigmas. The 1.12 to 1.16 this section reported for
  synthetic trails came from sources that faint.
- *Real objects do not follow that curve.* Their ratio along the motion
  grows with brightness (1.22 below a signal to noise of 7, 1.4 to 1.55
  above), as an error of fixed size would make it: 0.27 arcsecond added
  in quadrature along the motion, 0.16 across.
- *Ruled out:* an error shared by a frame's objects (correlation 0.035),
  a drift through the night (a line taken out of each track changes
  nothing), and the plate solution erring locally frame by frame (the
  mean residual of reference stars within 3 arcminutes of an object
  scatters by 0.04 arcsecond, all of it the stars' own noise). The excess
  does not grow with trail length either.
- *Across the motion the bulk is right.* The robust ratio is 0.97, and
  1.04 with the 1.6% of positions beyond 3 claimed sigmas left out; those
  few make the 1.19.
- *Along the motion a real excess stands:* robust ratio 1.16, 1.11 with
  the far 3.8% left out, in most object-nights (median 1.29 over the 31
  of 8 or more positions; 11 are under 1.1). Its cause is not found.
  Not yet tested: uneven light along the trail during an exposure.
- *Calibration is not the cause.* The M1 night of 2025-12-15 measured
  again from frames with the master dark taken off (72 frames, 113,823
  hot pixels repaired in each), and 4 M104 nights with dark and flat (16
  frames a night), give the same ratios as the raw frames: along the
  motion 1.31 against 1.33 and 1.34 against 1.34; across it 1.13
  against 1.14 and 1.19 against 1.29 (`evidence/m3/calibrated/`). No
  WBPP log names these nights; the masters were the only ones in the
  archive of each night's settings, used for this test alone.
- *Decision (David, 2026-12-14): `report` stays as it is.* Whether to
  widen a moving object's uncertainty along its motion by a measured
  allowance waits for the first night taken for this purpose, with
  exposures chosen by `targets` so that trails stay under 1 star width.
  The archive's frames are deep-sky exposures of 300 and 600 s, a
  different regime. To read from that night's `known --measure`: the
  ratio along and across the motion, by brightness, and whether it
  falls with shorter trails. A wrong clock or site height is not
  expected to change it: a constant offset drops out of scatter about a
  track's mean, and a line taken out of each track changed nothing.
- *Reference stars cannot show such far values.* A source is matched to
  its star only within about 3 claimed sigmas, so the per-frame error
  model is tuned on a sample with its far values already removed. For
  faint stars the robust ratio is 1.03 to 1.08; their far values are not
  measured (open).

The other 3 sequences gave nothing to measure. The 2 nights of NGC 4438
with the 73 mm refractor reach a limiting magnitude of 16.2 to 16.3, and
no catalogued object that bright was in the field; IC 434's 1 screened
object was not on a frame. So the known-object path is still untried on
any rig but the 185 mm refractor.

### 5.2 By stacking along the motion

An object too faint for 1 frame can be measured in a stack of frames shifted
to follow it (requirement R-304). The 3 objects screened in the NGC 891
frames were all such cases or off the edge. The stack is built from
calibrated frames resampled along the predicted motion, the reference stars
come from the middle frame, and the time is the mean of the mid-exposure
times. The MPC wants such measurements marked ("K Stacked image") and wants
stacks to be independent: "the stacks have to be independent, so an image
cannot be used in more than one stack."

This is the largest piece of new image handling in the milestone, and the
code application does not need it if the targets are chosen bright enough.
It was to be built last (section 12, step 9) and has moved to milestone
6.

## 6. Residuals and what they say

For every measurement: measured minus predicted, in right ascension (times
the cosine of declination) and declination, and resolved along and across
the predicted motion. Along-track residuals shared by every object on a
night point to the clock: an error of 1 second moves an object by its motion
in 1 second. Residuals shared across the field point to the site's position
or the reduction.

The night's summary reports, per object and overall, the mean and scatter of
both components, the ratio of scatter to claimed uncertainty (1 when the
claims are right), and the clock offset the along-track mean implies with
its uncertainty. This is the check milestone 2 could not make: its
uncertainties were tested only against the stars the solution was fitted to.
If the ratio is above 1 here, the error model's floor is raised for moving
objects, and never lowered.

What residual the MPC counts as too large for a code application is not
stated in any saved source (MPC report, open item 13).

#### As built (step 6)

Built 2026-12-12. `src/orbit/known_objects.cpp` holds the arithmetic
(predictions per frame, matching, residuals, the track test, the
summaries) on plain numbers, so it is tested with a stand-in ephemeris and
no data file. `objectica known --measure <sources.fits>...` reads a
night's solved tables, and more than 1 table implies it. `--list` prints
every position, and `-o` writes the `KNOWN` table: 1 row for each frame an
object is predicted on, with the outcome in words. For that,
`write_fits_table` and `read_fits_table` in `obj_frame` gained columns of
words.

What differs from sections 5.1 and 6 as designed:

- **The circle has a ceiling of 6 arcseconds.** On real frames a source
  whose fit had gone wrong claimed an uncertainty of arcminutes, and
  under "3 times the combined uncertainty" it answered to predictions
  hundreds of arcseconds away. In the first run on 72 frames of M1 that
  produced 267 false "crowded" outcomes and 165 false "on a star"; with
  the ceiling, 0 and 14.
- **The orbit's own uncertainty is 1 number for every object**, 0.1
  arcsecond by default (`--orbit-sigma`), since the orbit file carries no
  covariance. It comes from step 5's comparison with Horizons (39 of 40
  objects within 0.1).
- **A source that is blended, saturated or on the frame's edge is set
  aside** ("spoiled"), as well as one with a reference star on it.
- **A track of fewer than 3 positions cannot be judged**, and is listed
  but left out of the night's sums. The command prints, for each object,
  how many sources chance alone would put in its circles, from each
  frame's own density of sources.
- **The night's clock uncertainty is widened** when the objects disagree
  about the offset by more than their uncertainties allow.
- **The floor is reported and not applied.** The summary gives the ratio
  of scatter to claimed uncertainty and the floor that would bring it to
  1; nothing yet writes that floor back into the uncertainties a report
  would carry. That belongs with step 7.
- Candidates are screened at the first, middle and last frame of the
  night and the 3 lists joined, not at every frame.

**The first run on the archive (DERIVED from the saved outputs,
`evidence/m3/known/archive_run/`).** The 27 archive sequences that hold a
screened object and lie where the local star catalog is installed
(declination +17 and north; IC 1805's 404 frames left out) were solved
from raw, uncalibrated frames: up to 16 frames spread over each sequence,
and all 72 of the first M1 night. 450 tables came out; the sampled pass
logged 361 solved and 36 refused. 15 sequences south of +17, with 98 of
the 242 cases, were not run. The counts below are of objects stage 2
puts on a frame, to each night's own faint limit, so they are not the
screening's cases counted again.

| | |
|---|---|
| Rows (an object predicted on a frame) | 2849, in 23 sequences |
| Object-in-sequence cases / distinct objects | 95 / 59 |
| Found and kept / dropped by the track test | 794 / 6 |
| Set aside: spoiled / on a star | 62 / 19 |
| Not found | 1968 |

How often an object was found, by predicted V (300 s raw frames for most):

| Predicted V | Rows | Found | Fraction |
|---|---|---|---|
| 11 to 12 | 9 | 9 | 1.00 |
| 14 to 15 | 15 | 15 | 1.00 |
| 17 to 18 | 469 | 296 | 0.63 |
| 18 to 19 | 1487 | 451 | 0.30 |
| 19 to 20 | 869 | 23 | 0.03 |

46 cases had 3 or more positions (758 positions). Their mean residuals,
measured less predicted, in arcseconds; 0 is agreement:

| | Median | Median size | 90th percentile of size | Largest |
|---|---|---|---|---|
| Right ascension (times cos dec) | +0.050 | 0.119 | 0.410 | 0.980 |
| Declination | -0.003 | 0.053 | 0.329 | 0.885 |
| Along the motion | -0.011 | 0.108 | 0.529 | 0.977 |
| Across it | -0.002 | 0.065 | 0.331 | 0.806 |

The total (both coordinates) has a median of 0.215; 14 of the 46 are under
0.1, 24 under 0.25 and none over 1. The 6 cases brighter than V 17.5 have
a median of 0.056 and a largest of 0.559, the last on a night taken
through a narrow-band filter.

**The uncertainties claimed are too small along the motion.** Scatter
about each case's own mean, against what was claimed (1 is right, above 1
means the claims are too small):

| | Along the motion | Across it |
|---|---|---|
| Scatter, arcseconds (root mean square) | 0.562 | 0.426 |
| Ratio to the claimed uncertainty | 1.76 | 1.17 |

These objects move a median 0.6 arcsecond a minute, so in 300 s each is
a streak about 3 arcseconds (5 pixels) long, and most are too faint for
milestone 2 to have tried its trailed model on them. A star's profile
fitted to a short streak is the likely cause, and it was not tested by
fitting the trailed model to them. On the best night (M1, 2025-12-15 by
the archive's date: 72 frames, 19 objects, 581 positions) the ratio over
both coordinates is 1.52, and 0.295 arcsecond added to every claim would
bring it to 1.

**The clock.** That M1 night gives -2.6 s, give or take 3.1: what would
have to be added to the frames' times. No other night constrains it
better than 11 s. One night stands out: 2 objects of V 18.5 in the Abell
426 field of 2026-11-08 both sit about 0.4 arcsecond behind their
predictions, which reads as -45 s, give or take 11. With claims known to
be 1.5 times too small and 2 faint objects, that is not a finding about
the clock; it is recorded as unexplained.

**Dysona again.** The 4 frames followed by hand in section 2 give, through
the program, residuals of (-0.045, -0.028), (-0.044, +0.021), (+0.006,
+0.000) and (+0.051, +0.136). Section 2's measured-less-Horizons figures
less step 5's stage-2-less-Horizons figures come to the same within 0.001
(DERIVED). The ratio there is 0.70 over 6 degrees of freedom.

Measuring the M1 night (72 tables, 58 candidates integrated) takes 20 s.

Fault injection (`evidence/m3/known/fault_injection_first.txt` and
`fault_injection.txt`): of 43 faults put in one at a time, the tests as
first written caught 34 and missed 5; 3 did not build and 1 was not
applied. With tests added for the misses and the 4 rewritten, 47 faults
gave 45 caught and 2 missed, and each of those 2 was then caught alone
after a further test (a search at declination 60, and the chance figure
moved into the library). 9 of the 47 are caught only by the end-to-end
test with JPL's files, which CI does not have.

Limits:

- **Raw frames.** Nothing was calibrated, so hot pixels are among the
  sources. A calibrated run was not made.
- **Chance.** In the M1 field chance alone puts 0.68 source in an
  object's circles over 72 frames. An object "found" once or twice among
  many frames is as likely chance as real, which is why such tracks are
  left out of the sums; a track of 3 or 4 among 72 may still hold a
  chance source that happens to agree within 0.5 arcsecond.
- **Mean residuals of faint objects are noisy**, so the table of case
  means mixes orbit error with measurement noise; only the 6 bright cases
  speak to the orbits and the reduction.
- **1 rig for all but 1 sequence**, and no near-Earth object: the fastest
  object moved 0.74 arcsecond a minute.
- UT1 - UTC was taken as 0 for every frame, the fetched file not reaching
  these dates (under 0.001 arcsecond at these distances).
- The end-to-end test of measuring runs only where `OBJ_TEST_JPL` names
  JPL's files. CI checks the arithmetic through the stand-in and the
  command's refusals.

## 7. The report

### 7.1 Writing ADES

`report` writes ADES in XML and in PSV from the same records (requirement
R-501). Settled by the MPC report, sections 5 to 8:

- `version` is 2022. The MPC's sample files still say 2017, and whether the
  live server accepts that is open; 2022 is what its schema says.
- Times are UTC at mid-exposure, ISO 8601 ending in Z, with at most 6
  decimals of a second.
- `rmsRA` and `rmsDec` are in arcseconds, `rmsRA` includes the cosine of
  declination, both have at most 2 significant figures and are never 0.
- Photometry in Gaia G is band `G`; the catalog codes are `Gaia3` for DR3
  and `Gaia3E` for the EDR3 that GRAPPA3E holds.
- `mode` is `CMO` for a CMOS camera.
- The header needs the observatory code (`XXX` until one is assigned),
  submitter, measurers and telescope (design, aperture, detector).
- When 1 file holds 2 nights of the same object, as the code application
  does, each night's measurements carry a `trkSub` to tell the tracklets
  apart.

Nothing personal is compiled in. Names, the contact address and the
telescope's description come from the observatory file (requirement R-813).

### 7.2 Validation

2 layers, both run before a report is called valid:

1. The MPC's schema, `submit.xsd`, applied with libxml2, which Objectica
   already links. The MPC report confirmed with `xmllint` that libxml2
   accepts the schema, passes a correct example and rejects 4 deliberate
   faults.
2. Objectica's own checks of what the schema cannot express (MPC report,
   section 11, lists 9): membership of `mode`, `band`, `astCat` and `stn` in
   the MPC's lists; significant figures; no object with a single position on
   a night, since "if a batch contains any single positions, the entire
   batch will not be accepted"; no 2 positions of an object within 5 seconds
   and 2 arcseconds; the header's code equal to the code on every line.

The schema's license is not established (MPC report, open item 15). Until it
is, the schema is fetched by the `data` command and not shipped in the
repository.

Objectica also keeps a record of every measurement it has put in a report,
so that a later run cannot silently send a changed measurement of the same
exposure. The MPC refuses a resubmitted tracklet that drops an observation
of the one it overlaps, and asks to be contacted before remeasurements are
sent.

#### As built (step 7)

Library `obj_report` (`src/report/`) and the command `objectica report`.
Nothing is sent to the MPC by any of it.

**The file as words.** `ades.cpp` holds an ADES file as the text of its
values: header groups with their children, and observations as ordered
fields. The MPC's rules are about that text (how many digits, which codes),
so a file about to be written and a file read from disk go through the same
checks. It writes and reads both forms. PSV columns are the fields any
observation has, in the order the schema fixes; the MPC "convert[s] PSV
submissions to XML for validation", so the command reads its own PSV back,
turns it into XML and refuses to go on unless that equals the XML it wrote.

**Printing numbers.** An uncertainty is printed with 2 significant figures
and never as 0. A position takes the decimals of the description's formula,
"DP = CEILING(1 - LOG10(SIGMA))", with the uncertainty in degrees; for
right ascension that is the uncertainty on the sky over the cosine of
declination. An uncertainty of 0.1 to 0.36 arcsecond gives 6 decimals of a
degree, as the description's own example says. Magnitudes follow the same
formula, held to 1 to 3 decimals. Times are printed to 0.01 second.

**Which positions.** `report` reads `KNOWN` tables and takes the rows
found, kept and of a judged track (3 or more positions). Then, by choices
made here and not by a source:

- positions whose frame time is marked suspect are left out
  (`--suspect-times` lets them in);
- nights are told apart by gaps of more than 12 hours;
- an object with fewer than 3 positions on a night is left out;
- of more than 5 on a night, 5 are reported, spread evenly through the
  track with both ends kept (`--per-night`), following "Reporting more than
  five measurements in a single night is generally not useful".

What is left out is listed. An object reported on more than 1 night gets a
`trkSub` for each night's tracklet (`trk0001` and so on).

**The header** comes from the observatory file: a `report` section
(observatory code, or none for `XXX`; submitter, observers, measurers;
where the site's position came from) and each rig's `telescope` (design,
aperture, detector, and `mode`, the MPC's code for the kind of detector). A
report is refused when any of it is missing; nothing is assumed and nothing
personal is compiled in. Each rig makes its own block, since the telescope
is part of the header. `rmsTime` and `uncTime` are written only when the
rig's time rule states them.

**What `known --measure -o` now records** for this: the rig, the star
catalog's MPC name, the band of the brightness scale, the exposure, the
plate solution's fit and star count, the object's near-Earth and numbered
flags from the orbit file, and whether the frame's time is suspect. A
`KNOWN` table written before this step lacks those columns and is refused.
The band is recorded as the solution names it ("Gaia G") and `report` turns
it into the MPC's code (`G`); a scale it has no code for is refused. The
first real run caught this: the name went out as the band, and both layers
refused all 110 lines.

**Layer 1, the schema.** `check_ades_schema` applies `submit.xsd` with
libxml2. The schema is the `ades` data set: `objectica data fetch ades`
brings it from the IAU-ADES repository and installs it only if it reads as
a schema naming the `ades` element and a version. The copy fetched on
2026-12-12 is byte for byte the one saved on 2026-12-08 (same SHA-256).
With no schema at hand `report` stops and says how to get it; `--no-schema`
checks the rules alone, and what it writes is then named a draft.

**Layer 2, the rules** (`check_ades_rules`), each with its source in the
header of `ades_check.hpp`: values of `mode`, `astCat`, `photCat`, `band`
and `notes` from the MPC's lists; `stn` equal to the header's code; at most
2 significant figures in `rmsRA`, `rmsDec` and `rmsMag`; no single position
of an object on a night; no 2 positions at 1 time, and none within 5
seconds and 2 arcseconds unless `fltr` differs; names as initials and
surname; no `|` and no `@` in any value; no location fields; `trkSub` not
in the form of a designation. Warnings, which do not make a file invalid: 2
positions on a night, 2 nights of an object with no `trkSub`, a deprecated
catalog or note, more decimals than the uncertainty supports.

The MPC's lists are `config/ades_values.json`: 11 modes, 70 catalogs, 58
bands and 41 notes, made by `evidence/m3/ades/scripts/make_ades_values.py`
from the saved MPC page (tables dated 2026-12-08) and compared with it by
the same script. Refreshing them from the MPC's API belongs to step 8,
with the rest of the API client.

**The code application** (`--application`): the header gains the comment
line with the site's position in the MPC's form, and `check_application`
requires code `XXX`, that line, and at least 10 objects that are each
numbered, flagged near-Earth in the orbit file, predicted fainter than V
16, on 2 nights, with 3 or more positions and at least 1 magnitude on each.
More than 5 on a night, or nights more than a week apart, draw warnings.
These rules were to come in step 8 and were built here, since the report
is where they are checked.

**The result.** Files are written only when both layers pass. `--draft`
writes them as `<name>.draft.xml` and `.psv` and the command still fails.
`report --check <file>` runs both layers on any ADES file, XML or PSV.

**Measured, 2026-12-12** (outputs under `evidence/m3/ades/`):

- The MPC's own 2 sample files fail layer 1 on the 2 points the research
  found with `xmllint`: the version 2017 and an `ra` of `+0.1`. Layer 2
  adds that their band `w` is deprecated, their note `l` is not in the
  list, and each of their 4 objects has a single position.
- 3 nights of the M1 field (2025-12-15 to 17, the tables of step 6 measured
  again): 606 positions offered; 22 left out for suspect times; 1 object's
  2 positions on a night left out; 110 positions of 22 numbered objects
  reported, 3 to 5 an object a night, 1 object on 2 nights. Both layers
  pass with no warning. The report's uncertainties run from 0.09 to 0.93
  arcsecond (median 0.37 in right ascension, 0.31 in declination) and its
  magnitudes from 16.8 to 18.7.
- Independent check 1: `xmllint --schema` on the written XML says it
  validates. It is another program over the same libxml2.
- Independent check 2: a Python script sharing no code with Objectica
  (`scripts/check_report.py`) found each of the 110 PSV lines again in the
  3 `KNOWN` tables read with astropy and recomputed every printed value
  from the table's numbers: 0 fields differ. Printing moved a position by
  at most 0.018 arcsecond and a magnitude by at most 0.005.

- Independent check 3, the IAU's own validator (the Python package
  `iau-ades`, version 0.1.3): `valsubmit.py` says "submit is OK" of the
  XML. Its converter `psvtoxml.py` turns Objectica's PSV into XML that it
  also passes, and that XML holds the same header and the same 110
  observations, field for field, as the XML Objectica wrote. It refuses
  the same file with the version changed to 2017.

**Tests.** 3 unit test programs (number printing and both writers and
readers against text typed by hand; 1 fault at a time against each rule;
building a report and the application's rules), and the end-to-end test,
which writes reports from an invented `KNOWN` table, a valid 10-object
application among them, and so runs where JPL's files are not. The MPC's
schema is tested only where `OBJ_TEST_ADES_XSD` names it; a stand-in schema
written by the tests takes its place elsewhere, CI included. Fault
injection, 2 passes: the first, of 83 faults, had 65 caught by the tests as
CI runs them, 8 only with JPL's files or the schema named, 4 missed and 6
that did not compile or apply. After tests were added and those faults
rewritten, of 86 faults 80 are caught as CI runs the tests and 5 only with
JPL's files (they are in what `known --measure` records, which needs an
integration). 1 is missed: the command's check that its own PSV reads back
as its XML, which no input can make fail while the writer and reader
agree. 1 of the first pass's misses was a real gap: a `trkSub` of the
form `2023AB` was accepted, and is now refused.

**Limits.**

- Nothing was posted to the MPC's test endpoint, so what the MPC's
  further checks make of such a file is unknown. That is milestone 4.
- The record of what has been reported (section 7.2's last paragraph) is
  not built. Nothing is sent yet; it comes with submission.
- Station codes are not checked against the MPC's list, and a number is
  not checked to name a real object beyond its having come from the orbit
  file.
- The 5 positions are chosen by time alone. On the M1 night the first and
  last frames of a track are its lowest and least certain (0.6 to 0.9
  arcsecond against 0.15 in the middle); choosing by uncertainty within
  thirds of the track would report better positions.
- **Trailed images** (added after step 6a). An image counts as trailed
  when the object moved at least half a star width during the exposure
  (1 arcsecond where the stars' width is unknown). Such a position fitted
  as a star, which is what measuring without `known --frames` gives, is
  left out of a report and counted, because its uncertainty along the
  motion is understated and the MPC's stated consequence of that is
  rejection; `--star-fits` lets it in with a warning. Every trailed image
  reported carries the MPC's note `t`, "Trailed image", and each
  observation states the frame's `seeing`. On the 2 M1 nights: measured
  from the tables alone, all 603 positions are left out; measured with
  the frames, 6 are (their trail fits failed) and a valid report of 111
  positions results, each with note `t`, which the IAU's validator also
  passes (`evidence/m3/trail/report_loop_2026-12-12.txt`).
- "Fainter than 16" is judged on the predicted V magnitude. The MPC does
  not say which magnitude it means.
- The longitude in the application's comment line is written east, 0 to
  360, as in the MPC's example. Whether a west longitude is also taken is
  not stated in the saved pages.
- No application report was built from real frames: the archive holds no
  set of 10 near-Earth asteroids on 2 nights. That needs the planner and 2
  fresh nights.
- 1 rig, 1 field. Comets and unnumbered objects with temporary
  designations are not handled.

### 7.3 The code application

Requirement R-506. The report for an application has extra rules (MPC
report, section 9): "at least ten numbered Near-Earth Asteroids", every one
"fainter than 16th magnitude", each on 2 nights, 3 to 5 positions each
night, no comets or unnumbered objects, with the site's coordinates in a
header comment in a fixed form. `report` checks those rules and refuses to call a file an
application report when one is broken. Choosing which objects to observe is
the target planner's job (section 12, step 8): from stage 1 and the MPC
file's near-Earth flag, the numbered near-Earth asteroids of suitable
brightness and motion that are well placed from the site on a given night.
How many of those the 185 mm rig reaches on a typical night is not known
yet; the planner's first output answers it.

### 7.4 The target planner (as built, step 8)

`objectica targets --date <YYYY-MM-DD>` lists the numbered near-Earth
asteroids a site can observe on the night that begins on that date
(`src/orbit/planner.cpp`): those of predicted V 16 to 18 that stand 30
degrees or more above the horizon for an hour or more while the Sun is
12 degrees or more below it. Every limit is an option, as are other
orbits and unnumbered objects.

- The site's zenith is the difference of the site's place at 2 heights,
  so it rests on the Earth orientation code of step 1. The Sun comes
  from the approximate Earth. Objects are placed by two-body motion at
  each 10 minutes of the dark hours.
- For each object the list gives when it stands highest in the dark, its
  altitude then, the hours it is above the least altitude, and its
  place, rate and position angle at that time. With JPL's files
  installed those last come from the integrated orbit.

**Measured against astropy 6.0.0** for an invented site
(`evidence/m3/planner/`, no refraction on either side): 16 altitudes of
fixed directions over 2026 to 2030 within 0.0052 degree, 4 of the Sun
within 0.0098 degree, and the start and end of the dark hours on 3
nights within 41 seconds. astropy's places are apparent; aberration (up
to 0.006 degree) is not applied here, and UT1 - UTC is taken as 0.

**The question section 7.3 left open** (how many qualifying objects a
night offers). For the night of 2026-12-12 at the home site, of 3874
numbered near-Earth asteroids in the orbit file:

| Faintest V | Objects up 30 degrees for an hour or more |
|---|---|
| 18.0 | 31 |
| 18.5 | 54 |
| 19.0 | 72 |

All 31 were placed by integration, in 3 seconds. An application needs
10, each on 2 nights. Step 6 found objects in 63% of frames at V 17 to
18 and 30% at V 18 to 19 in 300-second frames, so the 31 are within
reach and the fainter ones are not dependable. Their rates run from 0.1
to 19 arcseconds a minute; at 5 a minute an object crosses a star's
width in 36 seconds, so the exposure has to be chosen per target, which
the planner does not yet do.

**Tests of step 8.** 2 new unit test programs (the API client against a
stand-in doorway, never the network; the planner against the astropy
values and an invented catalog), more cases in 4 others, and the
end-to-end test extended with `targets`, kept API answers and fetched
lists. Fault injection (`evidence/m3/step8/`): of 53 faults, 47 were
caught by the tests as CI runs them, 2 only with JPL's files, 3 missed
and 1 did not compile. After 2 tests were added, the 2 real misses are
caught, and the fault that did not compile, rewritten, is caught with
JPL's files. The third miss is an equivalent: a check that an unknown
trail length is not a trailed image, which the comparison after it
already answers.

**The Moon and the exposure** (added after step 8).

- The Moon's place comes from JPL's files through the same doorway as the
  Sun and the Earth, so it is there only when they are installed. The
  list's header says how much of it is lit (geometry: half of 1 plus the
  cosine of the angle at the Moon between the Sun and the site) and for
  how many of the dark hours it is up. A target within 30 degrees of it
  while it is above the horizon, at the target's best time, is left out
  and counted (`--moon`); each target listed shows its angle from the
  Moon, or that the Moon is down. How much the Moon brightens the sky is
  not modeled: 30 degrees is a rule of thumb chosen here, not a source's.
- `exp` is the longest exposure, in seconds, in which the object trails
  no more than 1 star width: 60 times the stars' width over the rate
  (`--seeing`, 3 arcseconds unless given, and `--trail`). Past that a
  longer exposure spreads the object's light along the trail and gains
  it nothing against the sky. It is an upper bound, not a
  recommendation: whether the object is detected in that time is not
  computed.

Measured against astropy 6.0.0 at 4 instants: JPL's Moon from the
invented site within 0.0018 degree in altitude and 0.0067 degree in its
angle from a fixed place, and its lit fraction within 0.0001.

Fault injection (`evidence/m3/planner/`): of 16 faults, the 7 real ones
in the library are caught as CI runs the tests and an eighth is an
equivalent; the 1 in the doorway to JPL's files is caught only with
those files. Of the 7 in the command, 3 are caught as CI runs the tests
and 4 only with JPL's files, since the Moon needs them; 2 of those 4
were missed until tests were added for them. My first run of the
command's faults began from a failing test and was discarded.

For the home site: on 2026-12-12 the Moon is 15% lit and up for 2.0 of
the 12.0 dark hours, and 1 of the 31 targets is left out for it. On
2026-12-23 it is full and up all night, and 7 of 30 are left out. For
the 30 listed on the first night the longest exposure runs from 9 to 521
seconds, with 1 object slow enough for a quarter hour or more; 10 of the
30 allow under 100 seconds.

**Limits.** The horizon's obstructions are not considered, nor how
crowded the field is (the M1 field's crowding cost many positions in
step 6). 2 nights were run. The list was not compared with
another planner or with JPL Horizons; the precise places rest on step
5's comparison with Horizons. Without JPL's files the places are
screening places, which the command says.

#### A dry run of the application, and what it added (2026-12-13)

The archive holds no set of 10 near-Earth asteroids on 2 nights, so it
cannot make a real application. Its 2 M1 nights, measured with the
frames, were put through `report --application` to see what the path
refuses (`evidence/m3/ades/dry_application_2026-12-13.txt`): the MPC's
schema and rules pass, and the application's rules refuse all 22
objects as no near-Earth asteroids and 21 of them as on 1 night, so 0
of the 10 needed qualify and nothing is written.

2 things the dry run showed were missing, now built:

- **Where each object stands.** In application mode `report` prints a
  line for each object (whether it is a near-Earth asteroid, its
  predicted V, its positions on each night, and whether it qualifies,
  needs a second night, or does not qualify) and how many of the 10
  qualify. The application's rules are reported apart from the MPC's
  rules for any report.
- **The second night.** The objects that have 1 good night and need
  another are named in a ready command, `objectica targets --date
  <night> --only <list>`, and `targets --only` plans for those alone,
  under the same limits of brightness, altitude and Moon.

### 7.5 Posting to the MPC's test endpoint (as built)

This belongs to milestone 4 and was brought forward, because nothing
built so far had been judged by the MPC itself. `objectica submit
<report>` posts a report to the MPC's test endpoint
(`src/report/submit.cpp`). The live endpoints are not in the program at
all; requirement R-508's 2 locks do not exist yet, and until they do
there is nothing for them to guard.

The MPC's page on command-line submissions gives the request: a POST of
form fields `ack` (a message), `ac2` (the address acknowledgments go
to), `obj_type` (optional) and `source` (the file's text), to
`.../submit_xml_test` or `.../submit_psv_test`. It asks that testing use
those: "Please do not use the commands listed above for testing
purposes", and says "The test script runs the same basic checks as the
functional script."

- **A rehearsal unless told.** Without `--send` the report is checked,
  what would be sent is shown, and nothing leaves.
- **Only a valid report is sent.** Both layers of section 7.2 run first.
- **The contact address** comes from `OBJECTICA_MPC_CONTACT` or the
  observatory file's `mpc.contact`. It goes into the request and
  nowhere else: it is not printed, and it is not in the record.
- **Every post is recorded** in the data folder (`submissions/`): when,
  where, the file's name, size, SHA-256 and count of observations, and
  the MPC's answer, with the text sent kept beside it. `submit --list`
  shows the record. A post that got no answer is recorded too.

What an answer means is limited. The MPC's tutorial shows a submission
ID returned for text that is no report, and says "the assignment of a
submission-id does not mean that the ADES file passes validation". The
saved pages do not say what the test endpoint does with a file after
its checks, nor whether it sends the acknowledgment email.

Tests never reach the MPC: the library's use a stand-in doorway, the
network doorway's multipart and JSON requests go to a web server inside
the test on the loopback address, and the end-to-end test posts under a
root on a port nothing listens on. Fault injection
(`evidence/m4/submit/`): of 22 faults, 19 were caught as CI runs the
tests and 3 did not compile; rewritten, those 3 are caught too. None of
the faults could have made a test post to the MPC.

Not built: the live endpoints and their locks; reading the outcome
afterward (the submission status API); refusing to send a changed
measurement of an exposure already sent, which the record is the
ground for.

## 8. Data sets

`objectica data` lists, fetches and checks the outside files this milestone
needs (requirements R-608 and R-609). The web page for it comes in
milestone 4.

| Data set | Size | Refreshed |
|---|---|---|
| MPC orbit file | 95 MB compressed (**observed**) | daily at most; the MPC updates it daily |
| JPL planetary and asteroid files | 766 MB (**observed**) | never; they are dated 2020 and 2021 |
| Leap seconds | 3 KB | compiled in through 2027-06-30; a newer file replaces it |
| UT1 - UTC and pole position | 34 KB (**observed**, the daily file) | weekly, when wanted |
| MPC lists of bands, catalogs and codes | small | with the orbit file |
| ADES schema | 30 KB | when the MPC changes it |

Each has a location setting, a size and checksum check after download, and a
date. A download resumes where it stopped, using the downloader written for
GRAPPA3E.

#### As built (step 4)

`src/data/data_sets.cpp` (library `obj_data`) holds the registry, and
`objectica data` lists the sets, `data fetch <set>` fetches one, and
`data check` reads every installed file through. 4 sets were built in
step 4, step 7 added a fifth, `ades` (the MPC's report schema,
`submit.xsd`, from the IAU-ADES repository on GitHub), and step 8 a
sixth, `lists` (the MPC's bands, catalogs and observatory codes, each 1
answer of its API):

| Set | Files | From |
|---|---|---|
| `orbits` | `MPCORB.DAT.gz` | the Minor Planet Center |
| `jpl` | `de440.bsp`, `sb441-n16.bsp` | JPL |
| `earth` | `finals2000A.daily` | IERS, through the U.S. Naval Observatory |
| `leap` | `tai-utc.dat`, `bulletinC.txt` | the U.S. Naval Observatory and IERS |

The MPC's lists of bands, catalogs, modes and notes ship as
`config/ades_values.json`, made from the saved MPC page (section 7.2);
fetching them from the MPC's API comes with the API client in step 8.

How a fetch goes, which is where requirement R-608 is met on the command
line:

- The server is asked for the file's size, and the size is printed before
  anything is fetched. A server that states none is refused, since the
  download could not be checked.
- The download goes to `<name>.part`. It replaces the installed file only
  when its size is the server's and its content reads as what it should
  be: the orbit file through the orbit reader, a JPL file by its opening
  characters `DAF/SPK`, the Earth file through its reader, the leap table
  and the bulletin through theirs. A download that fails either test is
  discarded and the installed file is left as it was.
- An unfinished download is continued only while the server still states
  the size it stated when the download began; otherwise the file has been
  replaced and the part is discarded.
- A file that never changes (JPL's) is not fetched again once installed
  whole. A file that does change is always fetched anew, since a fixed
  width file such as the Earth file keeps its size when its values change.
- None of the publishers states a checksum, so there is none to hold a
  download to. What is recorded (in `manifest.json` in the data folder) is
  the SHA-256 digest of what was installed, and `data check` holds the file
  to that, which catches later damage on disk. The digest is computed by
  `src/core/sha256.cpp`, written from FIPS 180-4 with its constants
  computed and not typed in, and tested against `sha256sum` and Python's
  `hashlib`.

Where things are: the data folder is `--dir`, then `$OBJECTICA_DATA`, then
the observatory file's `data.dir`, then `~/.local/share/objectica`. The
observatory file's `data.sources` replaces a file's address by name, for a
mirror or a copy on the same machine.

What is sent (requirement R-813): nothing is fetched unless a person names
the set. Every request carries the User-Agent `objectica/<version>` and
nothing else, with 1 exception. JPL asks automated clients for a contact
address; when the person installing Objectica has entered one
(`$OBJECTICA_JPL_CONTACT`, or `data.jpl_contact`), it is added to the
User-Agent of requests to `jpl.nasa.gov` and its subdomains and to no
other server. The command says when it is being sent and never prints it.
The shipped example enters none.

`objectica known` now finds the orbit file in the data folder when no
option names one, and keeps its binary copy beside it. When the file is
not installed it stops and says which file and how to get it (requirement
R-609). It takes its leap seconds from the data folder when the bulletin
there vouches further than the table compiled in.

**Observed** against the real servers on 2026-12-12 UTC
(`evidence/m3/data/data_command_real_2026-12-11.txt`), into a folder where
`de440.bsp` had been copied by hand and `sb441-n16.bsp` left 5 MB short:

| File | Size stated | What happened | What it holds |
|---|---|---|---|
| `MPCORB.DAT.gz` | 95.4 MB | fetched | 1599031 orbits, 0 lines not understood |
| `de440.bsp` | 119.8 MB | found whole, recorded, not fetched | a JPL ephemeris file |
| `sb441-n16.bsp` | 645.7 MB | the last 5 MB fetched | the same bytes as the whole file fetched earlier |
| `finals2000A.daily` | 34.0 KB | fetched | 181 days, measured through MJD 61385 |
| `tai-utc.dat` | 3.3 KB | fetched | 28 values since 1972, the last 37 s from 2017-01-01 |
| `bulletinC.txt` | 1.5 KB | fetched | no leap second at the end of December 2026; known until 2027-07-01 |

The whole run took 37 seconds, and `data check` afterward 8 seconds, all 6
files passing. The leap table from those 2 files vouches to the same date
as the one compiled in.

**The Earth orientation reader** (`src/orbit/eop_file.cpp`) reads the
file's fixed columns and takes values between days on a straight line.
Against the saved real file read by plain column slices in Python: 181
rows, 1086 values, 0 differing. Against the UT1 - UTC column of a saved
Horizons table at 5 instants: within 0.37 ms, which moves a site on the
equator by 0.17 m (`evidence/m3/data/eop_compare.txt`). Those 5 dates were
predictions in both sources, so this bounds the reader and the 2
predictions together, not the reader alone. The file is installed and
read; nothing uses its values yet, since screening does not need them.
Stage 2 will (step 5).

34 deliberate faults were put into the new code, one at a time, with the
corrected harness of step 3. In the first run of 30 the tests caught 26;
1 fault did not compile, which tests nothing, and was rewritten. The 3
missed were a 1-column shift of the pole's x (the invented value did not fill
its columns), a JPL file accepted by its first 3 characters, and the
contact note never being sent, which no test could see. Tests were added
for each: a row whose values fill their columns, a JPL file of another
kind, and a web server started inside the test on the loopback address,
which shows the User-Agent really sent, with and without a note. With 4
more faults in the downloader, all 34 compile and 34 of 34 are caught
(`evidence/m3/data/fault_injection.txt`).

What step 4 does not do:

- No web page; that is milestone 4. No automatic refresh; that is the
  daemon's (milestone 7).
- A download is not held to a published checksum, because there is none.
  The content tests are what stand between a wrong file and an installed
  one, and for JPL's files that test is the 8 opening characters only.
- The orbit file is fetched whole each time (95 MB). The MPC's daily
  update file is not used.
- GRAPPA3E keeps its own fetch command (`catalog --grappa-fetch`) and is
  not in this list.
- Only the daily Earth file is fetched: 90 days back and 90 ahead of the
  day it is fetched. A frame older than that needs the long file
  (`finals2000A.all`), which is not in the registry.
- A leap second announced in a bulletin is used only when the table file
  already holds it. No such bulletin exists to try it on; the case is
  tested with invented files.

## 9. Interfaces

| Library | Holds | New in this milestone |
|---|---|---|
| `obj_orbit` | time scales, Earth orientation, site position (built); orbit file reader and cache; designations; two-body screening; the C file over ASSIST; state to sky position; H, G brightness | all but the first |
| `obj_report` | ADES as XML and PSV, schema and rule validation, the choice and printing of positions, the code application's rules (built); the record of what was reported (with submission, milestone 4) | all |
| `obj_data` | data set registry, fetch, verify | all |

Commands: `objectica known <frame or sources.fits>` lists the predicted
objects; `objectica known --measure <sources.fits>...` looks for them in a
night's solved source tables and gives the measurements and residuals;
`objectica report <known.fits>... -o <name>` writes and validates a
report, and `report --check <file>` validates one that exists; `objectica data`
manages the files; `objectica targets <date>` proposes objects for the code
application.

Measurements of known objects are written as a FITS table per sequence,
`KNOWN`, beside the `SOURCES` table: object, frame, time, predicted and
measured positions, residuals, magnitude, uncertainties, flags. The database
of milestone 4 takes them over.

## 10. Testing

Every numerical piece follows the standard set in step 1: cited source,
stated units and validity, measured accuracy, a reference that shares no
code with Objectica.

- Designations: the MPC's own worked examples, both ways.
- Orbit file: an invented file in the real layout, written by a test
  fixture; the real file when present, otherwise the test skips itself.
- Two-body motion: against states from the saved Horizons tables with the
  perturbations small (short spans).
- Stage 2: the trial's Eros and Earth comparisons become tests that run when
  JPL's files are present and skip themselves when not, so CI stays
  self-contained.
- State to sky: the saved Horizons observer tables for Eros, Vesta and Encke
  from a site and from the Earth's center. They are not close objects; a
  reference for one within 0.05 au is still to be fetched.
- ADES: the schema itself, the MPC's sample files, and files with 1 fault
  each that must be refused.
- End to end: `tests/selection_workflow.cmake` grows an invented moving
  object drawn into a sequence of synthetic frames, found, measured and
  reported.

## 11. Decisions

Made by David, 2026-12-11:

1. The MPC's orbits API supplies residual-grade orbits; JPL Horizons is the
   reference in tests.
2. The time scale and Earth orientation formulas are written here, with ERFA
   as the test reference only.
3. JPL requests made in the course of this work may carry his contact
   address, as JPL's policy asks. In the program the address is a setting
   (R-813).

Carried over from the architecture: two-stage prediction with ASSIST and
REBOUND; reports go to the MPC's test endpoint first and the live one is
behind 2 locks; nothing is uploaded in this milestone.

Made by David, 2026-12-12:

4. ASSIST and REBOUND enter the build as git submodules pinned by commit.
5. They are optional at build time (`OBJ_WITH_ASSIST`, on by default).
   Without them Objectica still screens and says that precise positions
   are not in the build.
6. Whether stacking along the motion stays in this milestone is decided
   when step 8 is done, on whether the code application's targets need it.
7. The whole path is proved on archive frames first (M1, M104 and NGC 1514
   have the most objects); the planner is then used for 2 fresh nights.

Made by David, 2026-12-14:

8. Stacking along the motion (step 9) moves to milestone 6, where the
   architecture already has track and stack. The planner found 31
   qualifying targets of V 16 to 18 on 1 night, and objects of V 17 to 18
   were found in 63% to 80% of single frames, so the code application does
   not need it.
9. Comets against an orbit (step 10) move to milestone 9, where the
   architecture already has comets. A code application may not include
   them.
10. With those 2 moved, milestone 3 is complete at step 8.

## 12. Build order within milestone 3

1. **Done.** Time scales, Earth orientation, site position.
2. **Done.** Designations and the orbit file reader with its binary copy.
3. **Done.** Two-body motion and stage 1 screening; `objectica known`
   lists what is predicted in a frame.
4. **Done.** The `data` command for the orbit file, JPL's files, the
   Earth's rotation and leap seconds; the reader for UT1 - UTC.
5. **Done.** ASSIST and REBOUND in the build behind the C file; stage 2;
   state to sky position, tested against the saved Horizons tables.
6. **Done.** Matching predictions to sources, residuals, the `KNOWN`
   table and the night's summary. The first run covered the sequences
   holding 143 of the archive's 242 screened cases, those north of
   declination +17 less 1 sequence.
   6a. **Done.** Known objects measured from the frames as the trails
   their motion left (`known --measure --frames`), after step 6's open
   question was traced to trailing.
7. **Done.** ADES writing and both layers of validation; `objectica
   report`; the code application's rules, brought forward from step 8.
8. **Done.** The MPC orbits API client and its kept answers
   (`known --measure --mpc-orbits`); the MPC's lists from its API (`data
   fetch lists`); the target planner (`objectica targets`). Before it,
   `report` was made to leave out trailed images fitted as stars.
9. Moved to milestone 6 (decision 8 of section 11): stacking along the
   motion. Section 5.2 stays as its design.
10. Moved to milestone 9 (decision 9): comets against an orbit, if their
    force parameters can be found.

Steps 2 to 4 need nothing from outside but the orbit file. Step 5 is the
first to compile third-party code into the program.

## 13. Open questions and conflicts

The reports list 28 open items and 19 conflicts between sources between
them (MPC report, sections 12 and 13; ephemeris report, sections 11 and 12).
The ones that can change this design:

- Whether the MPC still accepts ADES version 2017, and what to put in the
  telescope's `detector` field for a CMOS camera. A question for the MPC's
  helpdesk, or 1 post to its test endpoint in milestone 4.
- How many positions a night: the MPC's pages say 3, 2, and 3 to 5. The
  third is the page about code applications and governs there.
- The force model behind the MPC's orbits (an older planetary ephemeris and
  3 asteroids) differs from ASSIST's (the current one and 16). **Derived**
  in the ephemeris report: under 2 km over a year, 0.0002 arcsecond at 2 au.
  Step 6 will show whether residuals bear that out.
- Why positions of faint moving objects scatter 1.76 times their claimed
  uncertainty along the motion (step 6). **Answered in the main,
  2026-12-12:** they are trailed and were fitted as round stars. In an
  experiment (`evidence/m3/trail/`), every position of 2 nights' judged
  tracks was fitted again on the raw frames twice, with only position and
  flux free: as the frame's star shape, and as that shape drawn along a
  segment whose length and direction come from the orbit's rate and the
  exposure. The star fit reproduces step 6's positions within 0.009
  arcsecond. A ratio of scatter to claimed uncertainty of 1 means the
  claims are right:

  | Night, exposure | Positions | Trail, star widths | Ratio along, star | Ratio along, trail | Ratio across, star | Ratio across, trail |
  |---|---|---|---|---|---|---|
  | M1 2025-12-15, 300 s | 577 | 0.5 to 1.9 | 1.80 | 1.28 | 1.17 | 1.16 |
  | of those, trails under 0.8 width | 111 | 0.5 to 0.8 | 1.19 | 1.06 | 1.19 | 1.19 |
  | of those, trails of 0.8 and over | 457 | 0.8 to 1.9 | 1.90 | 1.30 | 1.14 | 1.13 |
  | M1 2025-12-17, 600 s | 20 | 1.4 to 3.1 | 3.28 | 0.96 | 0.93 | 0.95 |

  The excess grows with the trail's length under the star model and
  mostly goes under the trailed one. The trailed model does 2 things: it
  claims a larger uncertainty along the motion (median 0.39 against 0.31
  arcsecond on the first night), and the positions themselves scatter
  less (0.52 against 0.55 arcsecond on the first night, 0.62 against 1.02
  on the second). What is left on the first night, about 1.2 to 1.3 in
  both directions, is not explained by trailing. The trailed fit is now
  in `known --measure --frames` (section 5.1, step 6a). The experiment's
  own option, `extract --refit`, was in a working tree only and is not in
  the program.
- The 2026-11-08 Abell 426 night, where 2 faint objects both sit 0.4
  arcsecond behind their predictions.
- Which height the site record holds, and which geoid the MPC means.
- The V to G step for predicted magnitudes.
- Where the MPC publishes comets' non-gravitational parameters.
- Thread safety of integrating with a signal handler being replaced. Step 5
  sidesteps it with 1 lock; whether ASSIST is safe without it is untested.
- A Horizons reference for an object within 0.05 au seen from a site. 2026
  CC (0.021 au) was checked from the Earth's center only.
