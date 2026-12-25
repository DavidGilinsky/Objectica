<!--
  Author:        David Gilinsky
  File:          README.md
  Purpose:       Project overview, in this order: goals, planned features,
                 architecture summary, requirements summary, current
                 status, what each command does, building, the documents.
  Created:       2026-12-10
  Last Modified: 2026-12-18
  Version:       0.3.0
  License:       GPL-3.0-or-later
-->

# Objectica

A Linux pipeline that finds and measures solar system objects (asteroids,
comets, near-Earth objects) in a set of image frames, and reports the
measurements in the form the [Minor Planet Center](https://minorplanetcenter.net/)
(MPC) accepts. The MPC is the clearinghouse that collects such measurements
worldwide and computes orbits from them.

This page, in order:

1. [Goals](#goals)
2. [Planned features](#planned-features): the whole plan, built or not
3. [Architecture in brief](#architecture-in-brief), with the decisions made
4. [Requirements in brief](#requirements-in-brief), with the observatory code
5. [Status](#status): what exists today and what has been measured
6. [What each command does](#what-each-command-does)
7. [Building](#building)
8. [Documents](#documents)

The pipeline is partly built: milestones 0 to 3 of 10 are done and
milestone 4 is begun.

## Goals

- Cover what Astrometrica does: plate solving against a reference star
  catalog, photometry, moving object detection, track and stack, known object
  identification, and MPC report generation.
- Run unattended, from frames arriving on disk through to a report waiting for
  a person's approval.
- Use every core available, and a GPU when one is present, with a CPU path
  that agrees with it within a stated tolerance.
- Fit alongside the [NightWatcher2](https://github.com/DavidGilinsky/NightWatcher2)
  observatory tools and [StarBase](https://github.com/DavidGilinsky/StarBase),
  while still running without them.

The first concrete goal is an MPC observatory code for the author's site, which
does not have one. Every measurement sent to the MPC must name its site by such
a code, and a new site earns it with a qualifying report (see below).

## Planned features

This section describes the whole plan as it stood on 2026-12-10, built or
not. The table under [Status](#status) says which parts exist.

### Frames

- FITS input in integer and floating point, including compressed files.
- One-shot color cameras: each frame is split into its 4 color planes without
  interpolation, and measurement uses the 2 green planes. Astrometrica cannot
  read such frames at all.
- Header keywords mapped through a table per capture program (N.I.N.A.,
  TheSky, ASIAir), held as data so it can be extended without a rebuild.
- An explicit rule per rig for deriving the mid-exposure time, recorded with
  every measurement.
- Dark, flat and bias calibration, with a bad-pixel map. Master frames are
  built from your raw calibration frames, so no other program is needed.
- You choose which calibration frames apply to which imaging sequence.
  Objectica can suggest matches with reasons, and a rig can carry defaults
  for unattended runs, but it never applies a master nobody chose. Choices
  made in PixInsight's WBPP can be imported as suggestions.

### Astrometry and photometry

- Source detection with a fitted profile for each source, including sources
  trailed by motion during the exposure.
- Plate solving (working out exactly where on the sky each pixel points)
  against a local copy of the Gaia DR3 star catalog, with proper motion applied
  to the date of the frame.
- A starting guess for the solver gathered from several places in a fixed
  order: the frame's header, Objectica's earlier solutions for the same rig and
  field, the StarBase index, and NightWatcher2. When none works, a search with
  no guess using astrometry.net.
- A brightness scale fitted per frame against catalog stars.
- An uncertainty for every position and brightness, tested against the errors
  actually obtained on asteroids with well-known orbits. The MPC rejects
  measurements whose errors exceed what the observer claimed.

### Finding objects

Four detection paths, built in this order:

1. **Known objects.** Predict where every catalogued minor planet and comet
   falls in the frames from the MPC's orbit files, and measure there.
2. **Tracklet linking.** Link detections that move in a straight line at
   constant speed across any number of frames. Astrometrica's equivalent works
   on 3 to 6 frames.
3. **Track and stack, and synthetic tracking.** Shift and add frames along a
   motion so a faint object becomes measurable; with a GPU, do this for a whole
   grid of motions to find objects with no prior knowledge of them.
4. **Streaks.** Detect objects fast enough to leave a line in one exposure,
   and flag artificial satellite trails.

### Orbits

- For a single night's run of positions, the range of orbits that could
  explain it. This rejects candidates that fit no possible orbit and gives
  the patch of sky to search the next night.
- For several nights, a full orbit fit with elements, uncertainty and
  residuals, by running Find_Orb as a separate program. Find_Orb is optional
  and stays off until the person installing Objectica enables it in the
  settings, where its author's usage terms are shown and acknowledged.
- Linking of the site's own detections from different nights, tested by
  whether one orbit fits them.
- An orbit fit is never treated as proof that a detection is real. The MPC
  computes the official orbits; these are for vetting and for planning.

### Session planning

- A ranked target list for a site and night: when each object is observable,
  its predicted brightness against what the rig reaches, its motion, and the
  longest exposure that will not trail it.
- Targets drawn from objects the site has measured before, its own unconfirmed
  candidates, the MPC's confirmation page, and the near-Earth asteroids that
  qualify for the observatory code application. Optionally also from outside
  ranking services such as the Catalina Sky Survey's NEOfixer.
- How faint each rig reaches is learned from the pipeline's own results and
  the night's sky brightness, not typed in as a fixed number.
- Fields already in the image archive can be reprocessed as a search of their
  own, which costs no telescope time.
- A map of the site's own sky coverage, seeded from the existing archive, and
  a second map from the pointing records surveys publish through the MPC.
- A score for candidate search fields. It is an estimate: the research behind
  the requirements found no support for frequent new discoveries with a small
  telescope, since professional surveys now reach far fainter along the
  ecliptic. Follow-up work and reprocessing the archive come first.
- Plans written as a plain list and as a N.I.N.A. sequence made from the
  site's own template, 1 time window an object (built for the code
  application's targets).

### Review and reporting

- Nothing is sent without a person's explicit approval. Each candidate is
  shown with its evidence: blinking cutouts, profile fit, per-frame
  measurements, motion fit, and nearby known objects.
- Image annotation: every known minor planet and comet in a plate-solved field
  is marked and labeled with its designation, and optionally its predicted
  magnitude and motion. Reference stars, detections and candidates are marked
  in their own colors, each kind switchable. Annotated views can be blinked
  and exported.
- Reports in ADES, the current IAU format, in both its XML and its
  pipe-separated encodings, validated against the IAU schema before anything
  else is done with them. The older 80-column format as an export.
- The MPC's tracklet rules enforced mechanically: no single isolated
  positions, no near-duplicates, no frame used in more than 1 stack.
- Upload over HTTPS, followed by polling for the outcome. A returned
  submission ID confirms receipt only. Every report goes to the MPC's test
  endpoint first. Live submission is off until enabled in the settings, and
  then needs a separate approval for each report.

### Operation

- Every stage runs from the command line with no display.
- A daemon that watches for new frame sets, queues them, and keeps the local
  orbit and catalog data current.
- A web interface for review, served by the daemon.
- A settings page where each outside service (JPL, NEOfixer, the MPC's
  planning form, Find_Orb) is switched on separately. All are off by default,
  and none is needed for the pipeline to work.
- A data page that lists each external data set the pipeline needs, shows
  whether it is installed and how large it is, and downloads it on request.
  The largest are JPL's planetary files (766 MB for the 2 that are needed),
  the MPC's orbit catalog (about 325 MB) and the Gaia star catalog extract.
  The same function is available from the command line.
- Nothing personal is built in. Contact addresses that a service asks for,
  site coordinates, observatory codes and credentials are entered per
  installation and stored with its settings. The source code and this
  repository contain none, so anyone can install Objectica and identify
  themselves to those services.
- A Debian package with a systemd unit.

## Architecture in brief

```
  frames ──► frame set ──► calibrate ──► extract ──► plate solve ──► photometry
                                                          │
                                                          ▼
   orbit files ──► known objects │ tracklets │ stacking (GPU) │ streaks
                                                          │
                                                          ▼
              candidates ──► identify ──► score ──► review by a person
                                                          │
                                                          ▼
                    ADES report ──► validate ──► submit ──► poll status
```

Three programs over one core:

- **`libobjectica`**: the functional core as a set of small static libraries,
  one per job (frame input, calibration, extraction, reference catalog, hints,
  plate solving, photometry, orbits, orbit fitting, detection, vetting,
  planning, reporting, MPC access, computation, storage, API).
- **`objectica`**: the command-line program, one subcommand per stage and a
  `run` that chains them.
- **`objecticad`**: the daemon, with the review interface and a REST API.

Each stage reads the outputs of earlier stages from disk or database and
writes its own, so a stage can be re-run alone and an interrupted job resumes
where it stopped.

**Parallelism** works at 3 levels: across frames, across tiles within a frame,
and across motion hypotheses in synthetic tracking. The GPU is optional
throughout. Each accelerated operation is declared once and implemented for
both CPU and GPU, and the tests compare the two.

**Beside the other tools.** Objectica registers with NightWatcher2 as a
companion tool, which gives it a live status tab there. Image review happens in
Objectica's own web interface. A hook in
[nightwatcher-ingest](https://github.com/DavidGilinsky/nightwatcher-ingest)
tells the daemon when a frame has been filed. StarBase supplies pointing and
site hints, frame grouping, and calibration frame matching. All of these are
optional and read-only.

### Decisions made

All as of 2026-12-10. The reasoning for each is in the architecture document,
section 13, and for the 4 that concern milestone 2 in its design document,
section 12.

| Question | Decision |
|---|---|
| GPU interface | CUDA first, behind an interface that allows a second back end later |
| Plate solver | Written here, hinted, against a local Gaia DR3 copy; astrometry.net as a separate program when no hint works |
| One-shot color frames | Split into color planes without interpolation; measure on green, calibrated against Gaia G |
| Database | A separate `objectica` MariaDB database, plus one status table in the NightWatcher database |
| Report format | ADES first; the 80-column format as an export |
| Source extraction | Written here in full; the SEP library serves only as a reference in the tests |
| Positions of known objects | Two-body motion to screen the catalog, then precise integration with ASSIST and REBOUND for objects near the field |
| Submission | Every report goes to the MPC's test endpoint first; live submission is off until enabled, then needs approval per report |
| Orbit fitting | Find_Orb, run as a separate program, enabled per installation after its terms are acknowledged |
| External data files | Not shipped in the package; downloaded from the data page or the command line, with size shown first. A stage that lacks a file stops and names it |
| Reference star catalog | ESA's Gaia archive online with a disk cache first, then GRAPPA3E as the local source; the source and its location are settings |
| Star profile | Moffat (a core with wings), fitted to the green pixels where they sit, with no interpolation |
| Sky projection code | Written here; WCSLIB is not linked in milestone 2 |
| Source list files | FITS binary tables |
| First goal | An MPC observatory code for the author's site, which shapes the build order |
| Search-field scoring | Built last, because its value is the least certain |
| Outside services | Each is a setting in the web interface, off by default; contact addresses are entered per installation and never hard-coded |

No design choice is open. What remains are questions of fact: how faint this
telescope reaches in a long stack, which header time is the true middle of an
exposure, and several that only the MPC can answer (listed in the
requirements, section 7).

## Requirements in brief

[docs/requirements.md](docs/requirements.md) holds 78 numbered
requirements in 8 groups: frames and time, astrometry and photometry,
finding objects, review, reporting and submission, operation, orbits, and
session planning. Each is tied to what the MPC asks of a submission, to
what the Windows program Astrometrica does, or to what the author's own
frames need. 3 principles run through them:

- Nothing is sent to the MPC without a person's explicit approval.
- Every position and brightness carries an uncertainty that has been
  tested against the errors really made, since the MPC rejects
  measurements whose errors exceed what was claimed.
- Nothing personal is built in: site coordinates, observatory codes,
  contact addresses and credentials are entered per installation.

### The observatory code

The MPC's conditions for a new site's qualifying report, summarized from its
documentation as retrieved on 2026-12-10:

- At least 10 numbered near-Earth asteroids, each fainter than magnitude 16.
- Each on 2 separate nights, with 3 to 5 positions per night.
- In ADES format, under the placeholder code `XXX`.
- No comets, natural satellites or unnumbered objects.

None of this needs a search for unknown objects. It needs accurate positions,
accurate time and realistic uncertainties for objects whose orbits are already
known, so the build order reaches that first: frame input, then plate solving
and photometry, then known-object measurement and ADES output, then the review
and submission steps.

After that, in order: moving object detection with single-night orbit ranges,
synthetic tracking and reprocessing of the archive, the daemon and packaging,
full orbit fits with the general follow-up planner, then streaks, comets and
satellite checks. Scoring of search fields comes last, because its value is
the least certain.

## Status

As of 2026-12-14. Objectica is a set of command-line tools, tested on real
frames from 1 observatory. It takes a night of frames of known asteroids
from raw pixels to a report the MPC's schema accepts, and has posted 1 such
report to the MPC's test endpoint. It does not yet find objects nobody has
catalogued, has no database, web interface or daemon, and cannot send to
the MPC's live endpoints.

| Milestone | What it covers | State |
|---|---|---|
| 0 | Repository, build, tests, design documents | Done |
| 1 | Reading frames, rigs and sites, sequences, master frames, calibration | Done |
| 2 | Source extraction, star catalog, plate solving, photometry, checked uncertainties | Done |
| 3 | Known objects: predict, measure, report, plan targets | Done. Stacking along an object's motion moved to milestone 6 and comets to milestone 9 |
| 4 | Database, web review interface, submission to the MPC | A command that posts to the MPC's test endpoint, the database, the recording of a night a review server with pictures, the pages to look at a night on, signed-in accepting and rejecting of positions, reports built from what was accepted, approval and sending to the MPC's test endpoint, the live endpoint behind its 2 locks, and the settings and data page with annotation controls (steps 1 to 8 of 9) are built; the rehearsal of the whole path is not |
| 5 | Finding unknown moving objects, single-night orbits | Not started |
| 6 | Stacking (along a known object's motion too) and GPU synthetic tracking; reprocessing the archive | Not started |
| 7 | Daemon, NightWatcher2 tab, ingest hook, Debian package | Not started |
| 8 | Orbit fits with Find_Orb, cross-night linking, follow-up planner | Not started |
| 9 | Streaks, comets (measured against their orbits), satellite trails | Not started |
| 10 | Coverage map and search-field scoring | Not started |

The first goal, an MPC observatory code for the author's site, is not yet
reached. What stands between here and the application: 2 clear nights on 10
or more qualifying near-Earth asteroids, a test of the camera's timing
against an outside clock, and the live submission step with its safeguards.

### From a night of frames to a report

The commands, in the order a night goes through them:

```sh
objectica targets --date 2026-12-12          # what to observe that night
objectica nina --date 2026-12-12             # the same, as a N.I.N.A. sequence
objectica solve -o night/f1.sky.fits f1.fits # per frame: sources, plate solution, magnitudes
objectica known --measure --frames frames/ -o night.known.fits night/*.sky.fits
objectica report -o night night.known.fits   # night.xml and night.psv, checked twice
objectica submit night.psv                   # a rehearsal; --send posts to the MPC's test endpoint
```

`objectica data` fetches the outside files these need, each when you name
it and not otherwise: the MPC's orbit file, JPL's planetary files, the IERS
files of the Earth's rotation and of leap seconds, the MPC's report schema,
and the MPC's lists of valid codes.

### What has been measured

Every figure here was measured on real frames or against an independent
reference, and the design documents give the detail and the limits. Nearly
all the real data is from 1 telescope, a 185 mm refractor with a
61-megapixel color camera, and known objects have been tracked through a
night in 3 fields.

**Where the telescope was.** Time scales, the Earth's orientation and the
site's position are written here from the IAU's published formulas and
tested against ERFA, the open copy of the IAU's reference library. A site is
placed within 0.11 m of ERFA's answer over 1990 to 2060; 363 m would be
needed to shift a very close asteroid by 0.01 arcsecond.

**Where a known object should be.** The MPC's orbit file (1.6 million
orbits) is read in 2.7 seconds, or 0.15 second from Objectica's own binary
copy, and every orbit is tested against a frame's field in 0.07 second by
two-body motion. Those are screening positions: on 39 real objects they
were 7 to 46 arcseconds from JPL Horizons, each inside its stated margin.
Each candidate's orbit is then integrated under the Sun, planets, Moon and
16 massive asteroids (ASSIST and REBOUND over JPL's planetary files) and
seen from the site with light-time allowed for. From the orbit file's
elements, 40 real objects came out a median 0.04 arcsecond from Horizons,
and a near-Earth object passing 0.02 au from the Earth within 0.4 arcsecond
where two-body motion had it 0.9 degree off.

**Whether it is there, and how well it is measured.** `known --measure`
looks for each predicted object among a night's sources, holds the night's
candidates to each other, and reports the residuals (measured less
predicted), what they imply about the clock, and whether the claimed
uncertainties hold up. On 450 raw frames of the archive, objects were found
in 63% of the frames where they were predicted at V 17 to 18 and in 30% at
V 18 to 19. The 6 objects brighter than V 17.5 came out a median 0.06
arcsecond from their orbits. A later run on 2 more fields, further south
(232 of 240 frames solved), found them in 80% of frames at V 17 to 18 and
19% at V 18 to 19.

**Moving objects are measured as trails.** Positions of faint moving
objects at first scattered 1.8 times their claimed uncertainty along the
direction of motion, because they trail during the exposure and were fitted
as round stars. Given the frames (`--frames`), each object is measured
again as a trail whose length and direction come from its orbit. On 2 real
nights that took the ratio of scatter to claimed uncertainty from 1.52 to
1.22 and from 2.30 to 0.95, where 1 means the claims are right. The fix
held in 2 more fields.

**What remains of that.** Over 850 positions in 3 fields, scatter across
the direction of motion matches the claims for the bulk of positions
(ratio 0.97), with 1.6% of positions far off. Along the motion a real
excess of about 15% stands, and its cause is not found. On synthetic
frames of known truth the fit's claims are right for sources 8 or more
times the noise, so the fit is not the cause. Also ruled out: an error
shared by a frame's objects, a drift through the night, the plate solution
erring locally, the length of the trail, and uncalibrated frames. `report`
states the uncertainties as measured; whether to widen them along the
motion waits for nights taken for this purpose, with shorter exposures
than the archive's.

**The report.** `report` writes the positions in the MPC's ADES format, as
XML and as PSV (the same content with bars between fields), and checks it
twice before calling it valid: against the MPC's own schema, and against
the MPC's rules that the schema cannot express (codes from the MPC's lists,
no object with a single position on a night, no more than 2 significant
figures in an uncertainty, and so on). `--application` adds the rules of an
observatory code application. A trailed image that was fitted as a star is
left out unless you ask for it. From 2 real nights it wrote a valid report
of 111 positions of 22 numbered asteroids, which the IAU's own validator
(the `iau-ades` package) also passes. The names in a report, the
observatory code and the telescope's description come from your
observatory file; nothing personal is compiled in.

**Posting it.** `submit` posts a report to the MPC's test endpoint, which
the MPC provides for trying a submission out. Without `--send` it only
rehearses. The contact address the MPC's form requires comes from your own
settings and is never printed or recorded. That 111-position report was
posted there once, on 2026-12-14 UTC, and was received with a submission
ID. That is a receipt and not a verdict: the MPC gives an ID even to text
that is no report. The live endpoints are not in the program.

**Choosing targets.** `targets --date <night>` lists the numbered
near-Earth asteroids a site can observe that night: bright enough, high
enough, and for long enough in the dark hours. Its altitudes agree with
astropy's within 0.005 degree and its twilight times within 41 seconds. On
the first night it was run, 31 objects of V 16 to 18 were within reach,
where a code application needs 10. With JPL's files installed it keeps
targets 30 degrees from the Moon while the Moon is up, and gives for each
the longest exposure that trails the object no more than 1 star width. The
horizon's obstructions and how crowded a field is are not considered.
For a code application, `report --application` says where each object
stands toward the 10 needed and names those that need their second
night, and `targets --only` plans that night for them.

**A sequence for N.I.N.A.** `nina --date <night>` gives each of those
targets a time window of its own and writes the night as a N.I.N.A.
sequence, made from a template sequence the site saved in N.I.N.A.: 1
copy of its target block an object, each waiting for its start time,
imaging until its end time, and pointed at the object's place for the
middle of its window. Only the last block keeps the template's closure
steps, so the telescope parks once. A plain list of the plan goes beside
it. Nothing is sent to N.I.N.A. or started; a person opens the file and
starts it. `--first` puts the objects that need a second night ahead of
the rest. `--not-before <UTC instant>` plans a night begun late, or the
hours after moonset, and `--label <word>` names a second file for the
same night. When a GRAPPA3E folder is known (`--grappa` or the
observatory file's), a target whose field has no reference stars on disk
is left out and the archive that would bring them is named, since its
frames could not be solved; `--any-catalog` plans it all the same. The
file is checked against the template, field by field,
before it is written, because N.I.N.A. loads a faulty file without
complaint. N.I.N.A. 3.2.0 loaded and ran the first one on 2026-12-18.

**The MPC's API** is off unless you turn it on in the observatory file.
With it on, `known --measure --mpc-orbits` takes each orbit from the API
with every digit, where the orbit file rounds. On the 2 real nights that
changed the residuals by a few thousandths of an arcsecond, so the orbit
file's rounding is not what limits them.

### Open questions

- Which header time is the true middle of an exposure, to better than a few
  seconds. The clock offsets measured from asteroid residuals (-0.6 second,
  give or take 2.7, on the best night) do not contradict the header times
  and cannot confirm them to a second.
- What makes moving objects scatter about 15% more along their motion
  than their claimed uncertainties, and why a few percent of their
  positions fall far off.
- What the MPC's own checks make of a report. The test endpoint has
  returned a receipt and nothing more so far.
- Everything on the known-object path beyond 3 fields and 1 telescope,
  and on objects moving faster than about 1 arcsecond a minute.

## What each command does

In the order a frame meets them. `objectica --help` lists them all, and
`objectica --threads <n>` holds any of them to that many threads.

The `objectica frame` command
reads a FITS frame and reports what its header says in one vocabulary,
whichever capture program wrote it (N.I.N.A., TheSky, ASIAir or PixInsight),
with the keyword each fact came from. Given the observer's own observatory
file, it also names the rig and site, computes the mid-exposure time by that
rig's stated rule, and marks frames whose timing is suspect.

The `objectica sequences` command groups the light frames in a folder into
sequences: the frames of one field, taken with one rig on one night with one
set of camera settings. If a filing tool such as nightwatcher-ingest already
sorts frames into folders named for the rig, Objectica takes the rig name
from there, so each rig is defined once.

The `objectica master` command builds a master dark, flat or bias from raw
calibration frames, so no other program is needed. Built from the same 100
raw frames, its master dark matched PixInsight's to within 0.5 camera units
for 98.29% of pixels, and its master flat to a relative scatter of 0.003%.
Each took about 11 seconds for 100 frames of 61 megapixels.

Which master goes with which sequence is yours to decide, and Objectica
remembers it:

- `objectica masters add` registers master frames, whether built here or
  elsewhere.
- `objectica sequences --suggest` shows, for each sequence, the registered
  masters that fit and why (matching exposure, gain, offset and filter, how
  close in temperature, how many days apart). A fact a master's header does
  not state is reported as unverified.
- `objectica select` stores your choice for a sequence, or accepts the
  suggestions.
- `objectica defaults` sets what a rig uses when you have not chosen, for
  unattended runs.

A sequence with no choice and no rig default is held for a person, and
`objectica calibrate` refuses it. Objectica never applies a master nobody
chose.

The `objectica calibrate` command subtracts the chosen master dark and divides
by the chosen master flat. As a test, it was run with the masters
PixInsight had used for one frame: the result agreed with PixInsight's own
calibrated copy to 0.08 camera units of scatter after a common factor of
1.00145, for 99.28% of pixels. The requirements, section 4.2, give the rest.

Calibration also repairs bad pixels: those hot in the master dark, and those
whose response in the master flat is far from their neighbors'. Each is
replaced by the median of the nearest good pixels of its own color, and the
map of repaired pixels can be written out, since a repaired pixel is an
estimate. With its hot pixel limit set to match PixInsight's, the same test
frame agreed within 0.5 camera units for 99.87% of pixels.

The `objectica background` command reports a frame's sky level and noise, the
first step of source extraction. On a color camera it works from the green
pixels alone. On one 61-megapixel test frame it took 0.6 seconds, and its sky
agreed with an independent estimate (astropy's clipped median) to a median
difference of 0.01 camera units over 400 mesh cells, against a noise of 87.

The `objectica extract` command finds and measures the sources of a frame
and writes them as a FITS table. It finds everything whose smoothed peak
stands 4 or more times above the noise, describes the frame's star profile,
and fits that profile to each source's green pixels where they sit, giving
a position, a flux and their uncertainties. Sources that moved during the
exposure are fitted as trails, and each source is marked if it touches the
edge, holds saturated or repaired pixels, shares light with a neighbor, or
does not have a star's shape. On a 61-megapixel test frame this takes 2.9
seconds for 9206 sources. About 350 of those are expected to be noise at
that threshold (derived from synthetic frames), and are kept for later
stages to reject.

The uncertainties were checked on 2 real frames of one field taken 41
minutes apart, by comparing the positions of 6931 stars. For stars up to
100 times the noise, the positions differ by 1.04 to 1.10 times what the 2
uncertainties predict. For the brightest stars the difference stops
shrinking at a few hundredths of a pixel, about 0.01 to 0.02 arcsecond
(derived), which no photon-noise estimate can account for; a later step
measures that floor per frame.

The `objectica catalog` command lists the Gaia DR3 reference stars of a
frame's field, or of any position, with each star moved by its proper motion
to the date of the frame. Fields are kept in a cache on disk once fetched.
Asking a catalog service over the network (ESA's Gaia archive by default)
is off until you set `online` in the `catalog` section of the observatory
file; a request carries a sky position and radius and nothing about you or
your site. On one real field the first request took 19 seconds and every
later one a quarter of a second from the cache.

For working with no network at all, Objectica reads GRAPPA3E, a compact
copy of Gaia's early third release published by the Paris observatory's
IMCCE, from a folder on disk (`--grappa`, or the `catalog` section of the
observatory file). It comes as 10 archives by declination, 4 to 6 GB each;
`objectica catalog --grappa-bands` lists them and
`objectica catalog --grappa-fetch <dec>` downloads and unpacks the one that
covers a declination, when you ask and not otherwise. For one real field
the stars it gives are the stars ESA's archive gives: the same 22730 stars
in both, positions within 18 millionths of an arcsecond, and the same
quality marks on every star. The G magnitudes differ by up to 0.03 for a
minority of stars, a known difference between the early release and the
full one.

The `objectica solve` command takes the source table `extract -o` wrote,
matches its sources to the reference stars, and fits the plate solution:
where the frame's middle is on the sky, its pixel scale, its rotation,
whether it is mirrored, and the lens distortion as a polynomial. The
starting guess comes from the frame's header and may be minutes of arc off.
`--write` records the solution in the source table and `--frame` in the
frame itself, as the standard keywords (a tangent plane with SIP
distortion) that other astronomy software reads.

On one real 61-megapixel frame it matched 8248 of 9159 measured sources to
a catalog star in 0.7 second, where chance alone would match about 8. The
lens moves a star at the frame's corner by 7 pixels, and with that fitted
the bright stars scatter about the solution by 0.03 arcsecond, a twentieth
of a pixel (lower is better; a linear fit left 0.2 to 0.3). astropy, reading
the keywords Objectica wrote, places every matched star within 0.0001
arcsecond of where Objectica does.

No more distortion is fitted than the stars show: a polynomial of higher
order is less certain wherever stars are thin, so the order asked for (3
unless stated) is a ceiling. A solution is refused, with the reason, when
too few stars match, when they scatter by more than a quarter pixel beyond
their own uncertainties, when the fitted pixel scale is outside the guess's
tolerance, or when under half of the brightest sources are on a star. This
was first tried on 1 field with 1 rig; since then about 680 archive
frames of several fields have been solved, nearly all from that rig.

From the same matched stars `solve` sets the frame's brightness scale: a
zero point and a color term that turn a measured flux into a magnitude in
Gaia's G band. The color term is needed because the camera's green pixels
do not pass the same light as Gaia's G, so a red star and a blue star of
equal G measure differently. The zero point is stated at a color near the
Sun's, since asteroids shine by reflected sunlight; that color is an
assumption and is recorded with the result. On the same real frame, a
5-minute exposure, the scale came from 4148 stars with 0.025 magnitude of
scatter beyond their own noise, and the limiting magnitude came out at G
18.24. An independent count agrees: the frame found half of the catalog's
stars at about magnitude 18.2.

`solve` then checks its own uncertainties against the reference stars. The
MPC rejects measurements whose errors exceed what was claimed, so every
uncertainty a frame produces is compared with how far its stars really
fall from the catalog, and corrected: multiplied by a factor, with a floor
added for the best measured stars. A claim is never made smaller. On the
real frame the position uncertainties were 6% too small overall and needed
a floor of 0.015 arcsecond; after it they match what the stars show. Each
source is written with its place on the sky, its magnitude, and those
corrected uncertainties.

`solve` takes a calibrated frame directly (it finds and measures the
sources first) or the table `extract -o` wrote; from pixels to a written
solution takes 4.7 seconds on the 61-megapixel frame, on the 80 cores of
the machine it was measured on. A frame in which the
telescope moved during the exposure, so that every star appears twice, is
recognized and refused. That test found 3 such frames among 6 of one real
sequence.

The `objectica psf` command describes a frame's star profile: how wide and
how round its stars are, and how that changes from the center to the
corners. It fits a Moffat or Gaussian profile to the brightest clean stars,
using the green pixels where they sit. On synthetic stars the fitted
positions show no bias, and they scatter by 1.03 to 1.05 times the
uncertainty the fit claims. On one real frame from each of 4 rigs the
Moffat profile fitted better than the Gaussian every time. On the 3
short-focus rigs, whose stars are under 2 pixels wide, the 2 profiles
disagree about positions by 0.03 to 0.04 pixel (0.05 to 0.06 arcsecond,
derived), more than the fits claim for bright stars; the design document,
section 4.4, has the table. Where a frame's stars are too few or too
narrow for the description to hold everywhere, `psf` and `solve` say what
share of the frame falls back to a round star of the median width.

The `objectica data` command lists the outside files the later commands
need, says which are installed, and fetches one when you name it: the
MPC's orbit file, JPL's 2 planetary files (766 MB), the IERS files of the
Earth's rotation and of leap seconds, the MPC's report schema, and the
MPC's lists of valid codes. A fetched file is checked for size and content
before it replaces anything. The folder is `--dir`, `$OBJECTICA_DATA`, the
observatory file's `data.dir`, then `~/.local/share/objectica`.

The `objectica db` command is the start of milestone 4. `db init` makes
the tables of Objectica's own MariaDB database, named in the observatory
file's `database` section, and `db status` says whether it can be reached
and which step its tables are at. The password is never in that file: it
comes from the environment variable `OBJECTICA_DB_PASSWORD` or from a file
only you can read.

The `objectica night` command records a night in that database: the
sequence, its frames, each frame's plate solution in summary, and every
known object's place in every frame. Given solved tables it records them
as they are. With `--run <folder>` it does the work first: every frame is
solved and the known objects are measured, each as a run of the program
itself with its output kept in a log, and a frame that cannot be solved is
recorded with the reason. On 4 real frames of 61 megapixels that took 11
seconds. The files stay where they are; the database keeps their paths and
checksums. `night --list` shows what is on record, and `night --check`
compares every recorded file with the file on disk and names any that is
gone or changed. `night --forget` removes a night's record and leaves its
files alone.

The `objectica serve` command runs the review server until interrupted.
So far it answers, as JSON, what is on record: the nights, a night's
frames and plate solutions and objects, and an object's place in every
frame of a night. By default only the machine it runs on can reach it:
it binds a loopback address and refuses a request that came under another
host name.

To reach it from other machines on the LAN, run `objectica serve --bind
0.0.0.0`. It then speaks HTTPS, with a self-signed certificate it makes
the first time under the data folder's `tls/` (or your own, with
`--tls-cert` and `--tls-key`), and lists the addresses to open. A browser
warns about a self-signed certificate once; compare the SHA-256
fingerprint `serve` prints with the one the browser shows before
accepting it. From another machine every page needs a signed-in user;
from the machine itself reading still needs none. The host name, its
`.local` form and every interface's address are accepted as names, and
`--name` adds others.

It also gives pictures. `/api/frames/<id>/cutout` answers with a small
picture of a frame around a place on the sky, as PNG, turned north up and
east left, and `/api/frames/<id>/overlay` with what is in it: where a
known object was predicted and measured, and the frame's stars and other
sources. Only the rows needed are read, so a picture of a 61-megapixel
frame takes 0.04 second to make and is kept for the next time. On a real
night in which the mount changed sides, the stars fall on the same picture
pixels before and after, and the asteroid moves across them.

Open the address `serve` prints in a browser for the
review pages: the nights on record, a night with its objects and frames,
and an object's page, where its frames are blinked around a fixed point of
sky so that the stars stay still and the object moves, with its predicted
and measured places marked and its residuals plotted and listed beside
them. The pages need no build step and load nothing from any other site.
On the machine itself looking needs no sign-in. To accept or reject what was measured, make a
user with `objectica user add <name>` (the password is asked for unseen,
and only a key derived from it is stored) and sign in at the top of the
page. An object's night, or any 1 of its positions, can then be accepted
or rejected, with a note; each decision is recorded with who made it and
when, and can be taken back. Because a decision belongs to the
measurement it was made about, `objectica night` refuses to record a night
again while decisions about it are on record, unless told to discard
them.

The Reports page builds a report from what was accepted: the objects whose
night is accepted, less any position that was rejected. It is checked
against the MPC's schema and rules as `objectica report` checks, written
as XML and PSV under the data folder, and kept on record with its
checksums; its page shows what each check found, what was left out, where
a code application stands, and the text. On a real night with 4 objects
accepted it gave a valid report of 20 positions that the IAU's validator
also passes.

A valid report can then be approved and sent to the MPC's test endpoint
from its page. An approval is a signed-in person's record against the
exact text of the report, by its SHA-256, and sending needs one that
matches the file as it is at that moment; a report changed, or whose
positions were rejected, since it was approved is refused. What was sent
and what came back are kept on record.

The MPC's live endpoint is behind 2 locks. The first is a setting, off
when installed, that a signed-in person turns on from the Reports page.
The second is an approval for the live endpoint, separate from the one
for the test endpoint, given only after the test endpoint has received
the same text. The 1 function that posts live checks both itself against
the text it is handed, and a position the live endpoint has received is
not sent again. For a live submission the page can ask the MPC what became of
it and keeps each answer. All of this was built and tested against
stand-ins on this machine; nothing has been sent to the live endpoint.
An approval or a sending counts only for the address it was made for, so
a rehearsal against a stand-in neither permits nor blocks anything for
the MPC afterward. The whole path was rehearsed that way on 2 archive
nights (111 frames, a valid report of 60 positions of 7 objects) in a
network namespace with no route off the machine.

The "Settings and data" page lists the outside services and where each
is switched, and every outside data set with what is on disk. A
signed-in person can fetch a set from it: the page states the size
first, then shows progress, and 1 fetch runs at a time. On an object's
page the labels can carry the predicted V and motion, faint other
objects can be left unmarked, a label opens its object, and the view can
be saved as a PNG with its marks.
(From another computer, forward the port, for example
`ssh -L 8765:127.0.0.1:8765 <the machine>`, and keep the same port number
at both ends.)

The `objectica orbits` command reads the MPC's orbit file and shows what
it holds, or 1 object's orbit.

The `objectica known` command lists the catalogued minor planets
predicted in a frame's field, and with `--measure` finds them among a
night's solved tables and reports their residuals. `objectica targets`
plans a night, `objectica nina` writes that plan as a N.I.N.A. sequence, `objectica report` writes and checks the report, and
`objectica submit` rehearses or posts it to the MPC's test endpoint. The
[Status](#status) section describes these 4 with what each has measured.

## Building

What exists today needs a C++17 compiler, CMake 3.16 or later, pkg-config,
CFITSIO, libxml2, libcurl, zlib and MariaDB Connector/C (`libcfitsio-dev`,
`libxml2-dev`, `libcurl4-openssl-dev`, `zlib1g-dev` and `libmariadb-dev` on
Debian and Ubuntu). `-DOBJ_WITH_DB=OFF` builds without the last; only the
`db` command needs it so far. ASSIST and
REBOUND, which integrate orbits, are git submodules and are compiled by the
build; `-DOBJ_WITH_ASSIST=OFF` leaves them out, and Objectica then lists
known objects from the screening alone and says so:

```sh
git submodule update --init
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/objectica frame some_frame.fits
```

Sites, rigs and time rules are yours to supply. Copy
[config/observatory.example.json](config/observatory.example.json) to
`~/.config/objectica/observatory.json` and replace its invented values.
Without that file the `frame` command still reports the header.

CUDA will be optional at build time. External data files are fetched after installation.

## Documents

The documents behind this page are drafts and have not had an independent
review:

- [docs/requirements.md](docs/requirements.md): what the MPC asks of a
  submission, the feature set of the Windows program Astrometrica, what the
  professional surveys already cover, and 78 numbered requirements.
- [docs/architecture.md](docs/architecture.md): components, data flow,
  technology choices, the decisions made so far, and a build order of 10
  milestones.
- [docs/design-known-objects.md](docs/design-known-objects.md): the design
  of milestone 3, from an orbit to a validated report, with what each built
  step measured.
- [docs/design-extraction-solving.md](docs/design-extraction-solving.md):
  the design of milestone 2, with its decisions and build steps.
- [docs/design-nina-sequences.md](docs/design-nina-sequences.md): how a
  night's plan becomes a N.I.N.A. sequence, from what N.I.N.A.'s source
  and the site's own sequences show of the format.
- [docs/design-review-submission.md](docs/design-review-submission.md):
  the design of milestone 4 (the database, the review interface, approval
  and submission), a first draft with nothing built.

## License

[GPL-3.0-or-later](LICENSE).
