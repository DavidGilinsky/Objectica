<!--
  Author:        David Gilinsky
  File:          docs/architecture.md
  Purpose:       Proposed system architecture: components, data flow,
                 parallel and GPU execution, technology choices, how the
                 project sits beside NightWatcher2, and the build order.
  Created:       2026-12-10
  Last Modified: 2026-12-18
  Version:       0.0.1 (draft)
  License:       GPL-3.0-or-later
-->

# Objectica architecture

Draft proposal, as of 2026-12-10. Nothing here is built. Requirement numbers
(R-101 and so on) refer to [requirements.md](requirements.md). Section 13
lists the choices made.

The first goal is an MPC observatory code for the site, which has none.
Section 8 describes what that takes.

## 1. Shape of the system

Objectica is a library, a command-line program and a daemon.

```
  frames on disk ──► frame set ──► calibrate ──► extract ──► plate solve ──► photometry
  (archive tree,       (field,      (dark, flat,   sources     (Gaia DR3)     zero point
   ingest hook)       rig, night)    Bayer split)                │
                                                                 ▼
                        ┌──────────────── detection paths ─────────────────┐
   orbit files ───────► │ A known objects: predict, then measure           │
   (MPCORB, comets)     │ B tracklets: link detections across frames       │
                        │ C track and stack / synthetic tracking (GPU)     │
                        │ D streaks                                        │
                        └───────────────────────┬──────────────────────────┘
                                                ▼
                         candidates ──► identify ──► score ──► review queue
                                                                   │  a person
                                                                   ▼  approves
                                   ADES writer ──► validate ──► submit ──► poll status
```

- **`libobjectica`**: the functional core, split into small static libraries
  (section 2), following the layout StarBase uses. Everything else is a thin
  layer over it.
- **`objectica`**: the command-line program. Each stage is a subcommand, and
  `objectica run <frame set>` chains them. This covers R-601 and is the main
  way to use the system until the daemon exists.
- **`objecticad`**: the daemon. It watches for new frame sets, queues jobs,
  keeps the local orbit and catalog data current, and serves the review
  interface and a REST API.
- **Web interface**: static HTML and JavaScript with no build step, served by
  the daemon, as in NightWatcher2 and StarBase. It replaces Astrometrica's
  windows: blink, candidate verification, plate solution residuals, report
  preview.

Annotation is drawn by the browser, not burned into the image. The daemon
sends the picture and, separately, a list of what is in it (each known object,
reference star, detection and candidate, with its pixel position and its
label). Labels can then be switched by kind, filtered by magnitude and clicked
without fetching the image again, and the same list drives the blink view. The
command-line program renders that list onto an image file when an annotated
picture is wanted without a browser.

A design rule that follows from R-605: each stage reads the outputs of earlier
stages from disk or database and writes its own, and never holds state only in
memory. A stage can then be re-run alone, and a job interrupted by a restart
resumes at the stage it had reached.

## 2. Components

| Library | Job | Requirements |
|---|---|---|
| `frame` | FITS input through CFITSIO; header dialect table (data, not code); the time rule per rig; site check; Bayer plane handling | R-101 to R-105 |
| `calib` | Building masters from raw calibration frames; applying dark, flat and bias; bad-pixel map; frame set grouping; calibration selection per sequence (section 5) | R-106, R-107, R-109 to R-114 |
| `extract` | Background model, detection, separation of blended sources, profile fitting, trailed-source fitting, aperture flux; all written here | R-201, R-208 |
| `refcat` | Local Gaia DR3 store partitioned by sky cell; proper motion to epoch; online fallback | R-203 |
| `hint` | Collects pointing, scale and site hints from headers, earlier solutions, StarBase and NightWatcher2 (section 7) | R-105, R-209 |
| `solve` | Pattern matching with and without a hint; distortion fit; residuals; coordinate keywords | R-202, R-204, R-207 |
| `phot` | Zero point per frame; band and catalog bookkeeping; uncertainty model | R-205, R-206 |
| `orbit` | Orbit file readers; designation packing and unpacking; two-body screening of the catalog, then precise positions through ASSIST and REBOUND; local known-object search | R-301, R-302, R-307 |
| `orbfit` | Orbits from the site's own measurements: short-arc ranges, full fits, prediction regions, linkage tests (section 9) | R-701 to R-707 |
| `plan` | Target lists, ranking, the rig depth model, coverage maps, field scoring, plan export (section 10) | R-506, R-801 to R-812 |
| `detect` | The 4 detection paths of section 3 | R-301, R-303 to R-306 |
| `vet` | Candidate metrics, cutouts, `digest2` score, satellite check, rule enforcement | R-308, R-502, R-507 |
| `report` | ADES XML and PSV writers, schema validation, MPC1992 export, logs | R-501, R-503, R-504 |
| `mpc` | HTTPS submission to the test endpoint, live submission behind its 2 locks, status polling, rate limiting | R-505, R-508 |
| `data` | Download, verification and refresh of external data sets: MPC orbit files, JPL planetary files, the star catalog | R-302, R-608, R-609 |
| `compute` | Thread pool, tiling, the CPU and GPU back ends (section 4) | R-603, R-604 |
| `store` | MariaDB access through `libmariadb`; job ledger; audit trail | R-404, R-605 |
| `api` | REST handlers and static file serving through cpp-httplib; image tiles, cutouts and the annotation layer | R-402, R-403, R-405 to R-408 |

## 3. Detection paths

Four ways to find an object, in the order they will be built. They share one
candidate format, so vetting, review and reporting do not care which path
produced a candidate.

**A. Known objects.** For each frame set, compute where every catalogued minor
planet and comet should be, then measure there, stacking along the predicted
motion when the object is too faint in single frames. This needs no search and
has a known right answer, so it is where the uncertainty model gets tested
(R-205). It is also all that the observatory code application needs
(requirements, section 2.3).

**B. Tracklet linking.** Detections that match a catalog star or stay fixed
across frames are discarded. The rest are linked into straight, constant-speed
runs across as many frames as the set holds. This is Astrometrica's moving
object detection without its 6-frame ceiling. The `make_tracklets` stage of the
heliolinx project (BSD-3-Clause, C++) is the reference design.

**C. Track and stack, and synthetic tracking.** Track and stack shifts frames
along one given motion and combines them. Synthetic tracking does the same for
every motion on a grid and looks for peaks, so it finds objects too faint to
detect in any single frame. The work is the same arithmetic repeated across
millions of motion and pixel combinations, which is the case a GPU suits. KBMOD
(BSD-2-Clause, C++ and CUDA) and the fast-synthetic-tracking method (MIT) are
the open references. Because the MPC reports that submissions from this
technique contain false detections often enough to warrant a warning page,
every path C candidate carries extra checks: it must appear in 2 independent
halves of the frame set, and the review screen shows both.

**D. Streaks.** An object fast enough to leave a line across one exposure is
missed by paths B and C. A line detector handles these and also flags
artificial satellite trails for masking.

## 4. Parallel and GPU execution

The machine this is developed on has 80 cores, 754 GB of memory and 1 Tesla T4
with 15 GB (observed 2026-12-10). A frame from the main camera is 245 MB as
32-bit floats (requirements, section 4).

Three levels of parallelism:

1. **Across frames.** Calibration, extraction, plate solving and photometry of
   one frame do not depend on any other frame. A thread pool runs them side by
   side. A set of 100 frames holds about 24.5 GB in memory at once (100 x
   245 MB), which fits here but not everywhere, so the pool is bounded by a
   memory budget as well as by core count.
2. **Within a frame.** Background estimation, convolution and profile fitting
   work on tiles of the image. Tiles overlap by the width of the largest
   profile so that sources on a boundary are measured once.
3. **Across motions.** Synthetic tracking evaluates many motion hypotheses
   over the same pixels. On the GPU the frame set is tiled to fit 15 GB; on the
   CPU the same tiles are spread over the thread pool.

The GPU is optional at every point. Each accelerated operation is declared once
as an interface in `compute` and implemented twice, for CPU and for GPU. The
test suite runs every such operation on both and compares results within a
tolerance stated per operation (R-604). Stages that have no GPU implementation
yet simply use the CPU one, so GPU support can arrive one operation at a time,
starting with the stacking arithmetic of path C, where the gain is largest.

Measured speedups do not exist yet. Which operations are worth moving to the
GPU after stacking is to be decided from profiles of real frame sets.

## 5. Data and storage

- **Frames** stay where nightwatcher-ingest files them. Objectica reads them
  and never moves or rewrites them. Derived images (calibrated planes, stacks,
  cutouts) go to a separate work tree.
- **Database**: its own `objectica` database on the MariaDB instance the other
  tools already use, sharing no tables, as StarBase does. It holds frame sets,
  per-frame solutions, detections, candidates, measurements, reports,
  submissions and their status, and the audit trail. The daemon creates its
  tables on first start.
- **Reference catalog**: a local extract of Gaia DR3 (position, proper motion,
  3 magnitudes) partitioned by sky cell, so a field lookup reads a handful of
  files. Its size depends on the magnitude limit chosen and has not been
  measured; a first estimate will come from building one sky region.
- **Orbit files**: `MPCORB.DAT` (about 325 MB) and the comet file, refreshed on
  the MPC's schedule, indexed at load for fast sky-region queries.
- **JPL planetary files**: `de440.bsp` (120 MB) and `sb441-n16.bsp` (646 MB),
  read by the orbit integration. They are too large to ship in the package
  and do not change, so they are downloaded once.
- **The data page.** One page in the web interface, mirrored by
  `objectica data` on the command line, lists every external data set above
  with its state (installed or missing), size and date, and has a button to
  download or refresh each (R-608). A download shows its size before it
  starts and its progress while it runs, resumes if interrupted, and is
  checked against the size the server reported. The daemon refreshes the MPC
  files on schedule without being asked; the JPL files and the star catalog
  are fetched only on request because of their size. Where the files live is
  a setting. A stage that needs a missing file stops and names it (R-609).
- **Calibration frames are chosen by the observer, per sequence.** A sequence
  is a frame set: one field, one rig, one night. Its calibration selection
  (a master dark, a master flat, a master bias, or none of a kind) is stored
  with it. A selection comes about in one of 3 ways, and the record says
  which:
  1. The observer picks masters for the sequence, in the web interface or on
     the command line.
  2. The rig has defaults the observer set earlier, for example "this dark
     library, and the newest flat for this filter". Unattended runs depend on
     this.
  3. Objectica suggests masters by matching camera, size, binning, gain,
     offset, exposure, temperature, filter and date, each with a reason, and
     the observer accepts.

  A sequence with no selection and no rig default is held for a person. A rig
  can be set instead to process such sequences uncalibrated, with that marked
  on every result, but only by the observer's deliberate choice. Objectica
  never applies a master nobody chose.
  Until the database exists (milestone 4), registered masters, rig defaults
  and selections are kept in one JSON file in the observer's configuration
  folder, written whole and moved into place so that an interruption cannot
  leave it half written. The same records move into the database unchanged.
- **Suggestions carry their reasons.** A registered master is offered for a
  sequence only if its size and binning match and nothing both sides state
  contradicts: gain and offset for darks and biases, exposure for darks,
  filter for flats. A fact the master's header does not state does not rule
  it out, but is reported as unverified and ranks it below a master that
  states and matches everything. Among those that fit, a closer sensor
  temperature and fewer days from the sequence rank higher.
- **Masters are built here** from raw dark, flat and bias frames, so a
  sequence taken only for detection needs no other program. Frames are read
  a strip of rows at a time, so memory use is set by a budget and not by the
  number of frames, and each pixel is combined across frames by a mean that
  leaves out values far from the median (cosmic ray hits). Flats have a dark
  or bias the observer names subtracted first and are scaled to a common
  level per color before combining. Masters made
  elsewhere (PixInsight's XISF files, or FITS) can be registered and used as
  they are.
- **Bad pixels come from the masters in use.** A pixel is marked when the
  master dark there stands well above its surroundings (hot), or when the
  master flat there is far from its neighbors of the same color (abnormal
  response). The map is derived from whichever masters a sequence uses, so
  it needs no choosing of its own. Marked pixels are replaced by the median
  of the nearest good pixels of the same color. The map is kept as a file
  beside the calibrated frame, because a repaired pixel is an estimate and
  the stages that fit star profiles need to know which pixels those are.
- **PixInsight's WBPP logs** are an optional import: they can pre-fill
  suggestions for frames that were also processed there. They are also the
  reference the test suite compares Objectica's calibration against.
- **Provenance**: every measurement row records the frame, software version,
  settings hash, catalog version, time rule and plate solution that produced
  it.

## 6. Beside NightWatcher2

NightWatcher2 hosts companion tools through its `extensions` table: a tool
registers a name, a label and the name of a table, heartbeats while it runs,
and the web interface shows a tab listing recent rows of that table. Observed
in the NightWatcher2 source on 2026-12-10, the tab is a read-only table view.

That is enough for status and not enough for review, which needs images. So:

- Objectica registers as an extension and writes one row per job to a small log
  table in the NightWatcher database, giving a live **Objectica** tab: frame
  set, stage, counts of known objects and candidates, report status.
- Review happens in Objectica's own web interface on its own port, the way
  AirWatcher and StarBase serve theirs. The status tab links to it.
- **Rig names come from ingest.** nightwatcher-ingest decides each frame's rig
  and files the frame in a folder named for it. Objectica reads the name back
  from the path, through a layout the observer describes once, and only falls
  back to its own match rules for frames outside the archive. A rig is thus
  defined in one place. What Objectica keeps per rig is only what no other
  tool holds: the time rule, how the clock is kept, and default calibration
  frames, stored under the same name. Reading the name from the ingest log
  or from StarBase, for archives whose folders do not carry it, is planned
  and not built.
- **Triggering**: nightwatcher-ingest already runs configured commands on each
  filed frame. A hook calling `objectica notify <path>` tells the daemon a
  frame arrived; the daemon decides when a frame set is complete (no new frame
  for a configured interval) and queues it. Nothing in ingest changes.
- **Sky brightness**: ingest stamps frames with the sky brightness reading
  nearest in time. Objectica can carry that into its own records as a quality
  measure.
- No code is shared by linking. Patterns are reused: the cpp-httplib server,
  PBKDF2 login, self-signed TLS, CPack and debconf packaging, the systemd unit.

Objectica also runs with none of this present. The NightWatcher tab, the ingest
hook and the sky brightness value are each optional.

## 7. Hints for the plate solver

A plate solver with a good starting guess is fast and rarely wrong; one with no
guess has the whole sky to search. Each frame's guess (field center, image
scale, rotation, site) is assembled from the sources below, tried in this
order. The first source that yields a solution wins, and its name is stored
with the solution.

| Order | Source | What it supplies | Checked 2026-12-10 |
|---|---|---|---|
| 1 | The frame's own header | Coordinate keywords if a capture program or solver wrote them; otherwise approximate `RA` and `DEC`, focal length, pixel size, binning | N.I.N.A. frames carry `RA`, `DEC`, `FOCALLEN`, `XPIXSZ`; the TheSky frame sampled carries no pointing |
| 2 | Objectica's earlier solutions | Exact scale, rotation and distortion for the same rig; the field center of the neighboring frames in the same set | Not built yet |
| 3 | StarBase | Per frame: `ra_deg`, `dec_deg`, the canonical target name, night, rig and site. Per rig: focal length range and `pixel_scale_arcsec`. Per site: latitude, east-positive longitude, elevation | Columns present in StarBase's schema |
| 4 | NightWatcher2 | Site latitude, longitude and elevation from the sensor registered for the site; target name and rig per filed frame from the ingest log | Columns present in the NightWatcher2 and nightwatcher-ingest schemas |
| 5 | None | Search without a hint, using `solve-field` | |

Notes on the order:

- Source 2 is the strongest once it exists. After the first frame of a set is
  solved, every other frame of that set starts from its solution, so the other
  sources matter mostly for the first frame of a new field.
- A target name alone (sources 3 and 4) becomes a field center only through a
  name lookup. StarBase already canonicalizes names and can resolve them
  through the CDS Sesame service; Objectica asks StarBase and does not repeat
  that work.
- Site coordinates from StarBase or NightWatcher2 also feed the header check of
  R-105. This addresses the sign disagreement between capture programs noted
  in the requirements: StarBase stores longitude east-positive by definition.
- StarBase can supply more than hints. Its queries already answer which frames
  form a set and which calibration frames match them, so where StarBase is
  present the `calib` library can take its groupings and offer its matches as
  suggestions (R-107, R-112). The observer still makes the selection.

Both integrations go through the other tool's HTTP interface where one exists
for the data needed, and are read-only. StarBase is documented as independent
of the NightWatcher tools, and this keeps it so: Objectica depends on
StarBase optionally, and StarBase gains no dependency on anything.
**Open:** whether StarBase's present API exposes every field listed above was
not checked; a small addition there may be needed.

## 8. The observatory code application

The MPC's conditions are in the requirements, section 2.3. What the software
has to provide for them:

- **Site coordinates** to 0.1 arcsecond in latitude and longitude on WGS-84,
  with altitude, and a note of how they were obtained. The MPC form asks for
  this precision. The header values seen so far are given to fewer digits.
- **A target planner.** For a given night it lists numbered near-Earth
  asteroids that are fainter than magnitude 16, bright enough for the rig, and
  high enough in the sky for long enough to take 3 to 5 exposures spread over
  about an hour. It prefers objects that will still be observable on a second
  night within a week.
- **Exposure guidance.** A near-Earth asteroid moves faster than a main-belt
  one, and the 120 to 300 second exposures in the archive would trail it. The
  planner states the longest exposure that keeps each target's trail under the
  seeing width, from its predicted speed.
- **A progress ledger.** Per object: nights observed, positions per night,
  whether a magnitude was obtained. The report is complete when 10 objects
  each have 2 nights of 3 to 5 positions.
- **A residual check before sending.** Each measured position is compared with
  the position predicted from the published orbit. The MPC publishes no
  pass mark, so the check reports the scatter and any systematic offset in
  position or along the direction of motion, the second being the signature of
  a clock error.
- **The qualifying report** in ADES with the placeholder code `XXX`, validated
  locally, sent first to the MPC's test endpoint, then, on approval, to the
  live one. The returned submission ID goes into the MPC's application form,
  which a person fills in.

The timing question in the requirements (which header time is the true
midpoint) has to be answered before this report is sent, since a near-Earth
asteroid moving 10 arcseconds per minute shifts 0.1 arcsecond in the 0.67
seconds at issue (**derived:** 10 / 60 x 0.67 = 0.11).

## 9. Orbit determination

Three levels, matched to how much data there is. The requirements give the
background (section 2.7) and the rules (R-701 to R-707).

1. **One night: a range of orbits.** A tracklet spanning minutes to hours does
   not fix an orbit. It fixes the direction and rate of motion on the sky and
   leaves distance and line-of-sight speed open. `orbfit` steps through the
   plausible values of those 2 unknowns and keeps the combinations that give
   an orbit bound to the Sun. An empty result means the tracklet is not a
   solar system object and it is rejected. A non-empty result gives the patch
   of sky to search on the next night. This is written here, in C++, because
   vetting needs it on every candidate and it parallelizes across the thread
   pool.
2. **Several nights: a fitted orbit.** Objectica runs Find_Orb's command-line
   program `fo` as a separate process, passing its own measurements as an
   ADES file and reading back the JSON that `fo` writes (elements, residuals,
   ephemerides). Find_Orb already handles short arcs, planetary pulls and
   uncertainty, and is maintained by a specialist. Running it at arm's length
   keeps its license terms separate from Objectica's code.
3. **Known objects: no fitting.** The MPC's orbits API supplies elements and
   covariance, which `orbit` turns into predictions.

What the rest of the system does with the result:

- `vet` uses level 1 as one test among several. A good fit never raises a
  candidate's standing by itself (R-705), since the MPC warns that noise can
  be fitted too.
- `detect` proposes pairs of tracklets from different nights that could be
  one object, and level 2 decides.
- `plan` takes the prediction region for tonight from whichever level
  applies.
- The review interface shows elements, orbit class and a residual plot.

Find_Orb is an optional dependency, off until enabled in the settings
(R-708). The settings page shows its author's usage terms, links to his
contact page, and records the acknowledgment. Objectica sends him nothing by
itself. Without Find_Orb, level 1 and level 3 still work and level 2 reports
that no fitter is enabled.

## 10. Session planning

The planner answers one question: given this site, this rig and this night,
what should be imaged, in what order, with what exposure. It extends the
observatory code planner of section 8, and the requirements are R-801 to
R-812.

**Following up known and previously observed objects.** Candidate targets
come from several lists, merged and de-duplicated:

| List | Source | Needs |
|---|---|---|
| Objects this site measured that need another night | Objectica's own database | nothing |
| This site's unconfirmed candidates | `orbfit` prediction regions | nothing |
| Numbered near-Earth asteroids for the code application | local orbit files | nothing |
| Confirmation page candidates | the MPC's `neocp.txt` | nothing |
| Near-Earth objects ranked for this site | the NEOfixer API | usually an observatory code |

Each target is then filtered and ranked on quantities the planner computes
locally: hours above a minimum altitude in darkness, Moon separation and
phase, predicted brightness against what the rig reaches (below), sky motion
and the exposure limit it implies, and the size of the prediction region
against the 1.6 by 1.1 degree field. The observer sets the weights, and the
plan shows each quantity beside the rank so the ordering can be questioned.

**How faint the rig reaches** is learned, not configured. Every processed
frame set yields a measured limit for its integration time and sky
brightness, the second taken from the NightWatcher2 reading stamped into the
frames. The planner fits a simple relation to those points per rig and uses
it. Until enough sets exist it falls back to a configured estimate and says
so.

**Searching where nothing has been found** rests on 2 maps and a score:

- *Own coverage.* For every frame set processed: footprint, date, depth
  reached. It is stored per sky cell, so "how deep have I been here, and when"
  is a lookup. It is seeded from the archive through StarBase, which already
  holds the pointing of every frame.
- *Public coverage.* The same structure filled from the MPC's published
  pointing files. Several major surveys do not publish theirs (requirements,
  section 5), so every view of this map lists who is missing.
- *Field score.* An estimate of yield for a candidate field from own
  coverage, public coverage, distance from the ecliptic and the depth
  reachable in the time available.

The requirements record that no source supports an expectation of frequent
new finds with this aperture, and that the regions surveys reach least are
north of the Rubin footprint and away from the ecliptic. The score is
therefore presented as a ranking aid with its inputs visible. Two cheaper
sources of detections come first in the build order: follow-up targets, and
reprocessing the 28 fields already in the archive (R-810), which costs no
telescope time.

**Output.** A plan is written as a plain list and as a CSV that N.I.N.A.'s
Target Scheduler plugin imports. Proposed on 2026-12-18 in
[design-nina-sequences.md](design-nina-sequences.md), not yet decided: a
N.I.N.A. sequence built from the site's own template in place of that CSV,
since Target Scheduler chooses when to point and an asteroid's place holds
only for the time it was computed for. No import route into the ASIAir was found
beyond a forum statement that it accepts mosaic plans only, so for that device
the plain list is entered by hand.

**Outside services.** Each one (NEOfixer, JPL's Horizons and Scout, the MPC's
planning form) has its own switch in the settings, off by default, and its own
contact address field where the service asks clients to identify themselves.
The address is stored with the installation's settings in the database and
sent only to the service it was entered for. The source code and the
repository contain none (R-813), so a copy installed elsewhere identifies its
own operator.

**After the night.** Once the site holds a code, Objectica can report its
pointings and non-detections to the MPC (R-811), behind the same approval
step as measurements.

## 11. Technology

| Concern | Choice | License | Note |
|---|---|---|---|
| Language, build | C++17, CMake 3.16 or later | | Same as NightWatcher2 and StarBase |
| FITS | CFITSIO | MIT-style | Already installed |
| Sky coordinates | Written here (tangent plane with SIP distortion) | | WCSLIB (LGPL-3.0) is not linked in milestone 2; it may be added if more conventions are needed |
| Linear algebra | A small Cholesky solver written here (`src/core/small_solve.hpp`) | | Enough for fits of a dozen unknowns. Eigen (MPL-2.0) is not linked so far and may be added if larger systems need it |
| HTTP client | libcurl | MIT-style | Catalog query services (in use since milestone 2), MPC uploads and downloads |
| XML and schema validation | libxml2 | MIT | The IAU's own C validator uses it |
| Database | MariaDB Connector/C | LGPL-2.1 | Not Oracle's client, for GPL compatibility |
| HTTP server, JSON | cpp-httplib, nlohmann/json | MIT | Vendored, as in the sibling projects |
| GPU | CUDA, behind the `compute` interface | proprietary toolkit, optional at build time | See section 13, item 1 |
| Precise orbit integration | ASSIST with REBOUND | GPL-3.0 | C libraries; need 766 MB of JPL planetary data files |
| Reference extractor, tests only | SEP | LGPL-3.0 | Not linked into the programs |
| NEO scoring | `digest2` | public domain per its README | Linked as a library or run as a program |
| Satellite orbits | Bill Gray's `sat_code` | MIT | For R-308 |
| Tests | CTest with a small bundled framework | | Plus recorded real frames as regression data |

Only the `digest2`, `sat_code`, SEP, ASSIST and REBOUND licenses in this table
were checked against saved sources on 2026-12-10. The rest are stated from
general knowledge and
will be verified before the first release. The licenses given in the text for
heliolinx, KBMOD, fast-synthetic-tracking and astrometry.net were checked the
same way.

Naming follows Sun's cstyle with capitalized typedefs for user programs
(`typedef struct node Node;`), 4-space indentation, and an 80-column target.

Python is confined to test tooling.

## 12. Build order

Each milestone ends with something usable from the command line.

| Milestone | Delivers | Why here |
|---|---|---|
| M0 | Repository, CMake scaffold, CI, these documents | |
| M1 | `frame`, `calib`: read any frame in the archive, resolve its time, site and Bayer layout, calibrate it | Everything else reads frames |
| M2 | `extract` (written in full, checked against SEP), `refcat`, `hint`, `solve`, `phot`: a plate-solved, photometrically calibrated frame with residuals | Astrometrica's "data reduction". Accuracy is measurable against Gaia from this point |
| M3 | `orbit`, `data` (command line), path A, `report`, the target planner: measure known objects and write a validated ADES file | The first complete path from frames to a report |
| M4 | `store`, `api`, review interface, the settings and data pages, `mpc` submission, the progress ledger and residual check of section 8 | The approval gate has to exist before anything can be sent. The observatory code application goes out at the end of this milestone |
| M5 | Path B (tracklets), `vet`, `orbfit` level 1 (single-night orbit ranges) | Parity with Astrometrica's moving object detection |
| M6 | Path C: track and stack on CPU (including along a known object's predicted motion, moved here from M3 on 2026-12-14), then synthetic tracking on GPU; reprocessing of the archive; own coverage map and the rig depth model | Goes beyond Astrometrica; needs M5's vetting. The archive supplies the first deep data sets |
| M7 | `objecticad`, NightWatcher2 tab, ingest hook, `.deb` | Unattended operation |
| M8 | `orbfit` level 2 (Find_Orb), cross-night linking, the general follow-up planner and plan export | Needs measurements from several nights to exist |
| M9 | Path D (streaks), comets (including measurement against their orbits, moved here from M3 on 2026-12-14), satellite check, `digest2`, confirmation page follow-up | |
| M10 | Public coverage map, field scoring, pointing and non-detection reports | Last, because its value is the least certain |

Accuracy is tested from M2 onward against a fixed set of real frames: plate
solution scatter against Gaia, and from M3 the residuals of numbered asteroids
against their published orbits, compared with the uncertainties Objectica
claims for them.

## 13. Choices

Decided on 2026-12-10:

1. **GPU interface.** CUDA first, behind the `compute` interface so that a
   second back end stays possible. AMD and Intel GPUs use the CPU path until
   one is written.
2. **Plate solver.** A hinted solver written here against the local Gaia DR3
   store, with hints gathered as in section 7, and astrometry.net's
   `solve-field` run as a separate program when no hint works.
3. **One-shot color frames.** Each frame is split into its 4 color planes
   without interpolation. Astrometry and photometry use the 2 green planes,
   with brightness calibrated against Gaia G. Which band code the MPC wants
   for that remains an open question in the requirements.
4. **Database.** A separate `objectica` database, plus one status table in the
   NightWatcher database for the tab.

5. **Orbit fitting.** Find_Orb, run as a separate program (section 9), and
   enabled per installation in the settings after its author's terms are
   shown and acknowledged. Its source headers grant GPL-2.0-or-later, while
   its author's web page adds that use "in or with commercial software" needs
   his permission. The project's author will also write to him before the
   integration is released.
6. **Outside services.** JPL's services may be used. Every outside service is
   a setting in the web interface, off by default, with its contact address
   entered per installation and never hard-coded.
7. **Search-field scoring** stays last in the build order.
8. **Source extraction.** Written here in full: sky background, source
   finding, separation of blended sources, and profile and trail fitting. No
   extraction library is linked. This gives one code base that handles color
   planes, trailed sources and the GPU path the same way, at the cost of a
   larger milestone 2. SEP (LGPL-3.0), the detection core of SExtractor, is
   used only by the test suite as an independent reference: Objectica's
   detections on the regression frames are compared with SEP's.
9. **Ephemerides.** Two stages. Two-body motion, written here, screens the
   whole orbit catalog for objects near the field. For those few, positions
   come from a precise integration using ASSIST with REBOUND, C libraries
   under GPL-3.0 that the MPC's own tutorials use. They need 2 JPL data
   files installed locally, 766 MB together (requirements, section 2.6),
   fetched through the data page of section 5. JPL Horizons, behind its settings switch, serves as a cross-check
   in tests.
10. **Submission: two locks.** Every report is validated locally and sent to
    the MPC's test endpoint automatically. Sending to the live endpoint is
    disabled until enabled in the settings, and after that still needs a
    separate approval for each report. A fresh installation cannot submit
    real data by accident.

11. **Milestone 2 design.** The choices for source extraction, the
    reference catalog and plate solving are recorded in
    [design-extraction-solving.md](design-extraction-solving.md), section
    12: green pixels measured in place, a Moffat star profile, ESA's archive
    online and then GRAPPA3E as the catalog source, projection code written
    here, and source lists as FITS binary tables.

No design choice is open as of 2026-12-10. The questions that remain are
factual and are listed in the requirements, section 7.
