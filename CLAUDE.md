# Objectica

A Linux pipeline that finds and measures solar system objects in image frames
and reports them in the form the Minor Planet Center accepts. Personal project
of David Gilinsky, GPL-3.0-or-later. Read [README.md](README.md) first, then
[docs/requirements.md](docs/requirements.md) and
[docs/architecture.md](docs/architecture.md) before changing any design.

## State

Milestones 0 (scaffold), 1 (frames and calibration), 2 (source
extraction, the Gaia reference catalog, plate solving, photometry) and 3
(known objects, the report, the planner) are done; milestone 4 (the
database, review and submission) is begun. David moved milestone 3's
stacking along the motion to milestone 6 and its comets to milestone 9
(2026-12-14), so milestone 3 ended at its step 8. Milestone 2's design, decisions and
build steps are in
[docs/design-extraction-solving.md](docs/design-extraction-solving.md),
with what each step measured. Step 1: `obj_extract` builds the detection image
(the 2 greens of each mosaic cell averaged; used for finding sources, never
for measuring them) and estimates sky and noise on a mesh, and `objectica
background <frame>` shows the result. `tests/synth_frame.hpp` draws frames
with known sky, noise and stars for the extraction tests. Step 2:
`src/extract/find.cpp` smooths the detection image, thresholds it, and
divides what runs together into sources with edge, saturated, repaired and
blended flags; `objectica extract <frame>` lists them. Positions from it are
starting points for fits, not measurements. `calibrate` records the
saturation level after calibration as the `SATURATE` card. Step 3:
`profile.cpp` is the Moffat and Gaussian model with its slopes, `fit.cpp`
the weighted least squares fit of it to a source's green pixels in place,
and `psf_field.cpp` the frame's star shape as polynomials in position
(where they give no shape, `shape_at` answers with a round star of the
median width and `unusable_share` says how much of the frame that is);
`objectica psf <frame>` shows it. `src/core/small_solve.hpp` is the only
linear algebra (Cholesky, a dozen unknowns at most); Eigen is not linked.
Step 4: `measure.cpp` fits every source with the frame's shape held, checks
brighter ones with the shape free, tries the trailed model on stretched
ones, and sums an aperture; `objectica extract -o` writes the `SOURCES`
table through the generic `write_fits_table` in `obj_frame`. Blended
sources are still fitted one at a time. Step 5: `obj_catalog` is the
reference star interface (`Reference_catalog::cone`), Gaia DR3 through a
cache on disk and, only when the observatory file's `catalog.online` is
true, a TAP query service through the `Http` interface (libcurl);
`objectica catalog` lists a field's stars. Tests use a stand-in service and
never the network. Step 6: `obj_solve` matches a source table to the
reference stars by triangles (`match.cpp`), confirms the transformation by
how many sources land on a star, and fits the linear solution
(`solve.cpp`, with the tangent-plane projection in `projection.cpp`);
`objectica solve <sources.fits>` shows it. `tests/synth_sky.hpp` makes
invented star fields of known solution. Step 7: the fit is a polynomial
on the tangent plane, kept as a linear matrix with SIP distortion
(`Sky_wcs` in `projection.hpp`); the order asked for is a ceiling, lowered
when the stars cannot hold it or do not show it. `solve.cpp` refuses a
solution for scatter, scale or too few bright matches, and
`wcs_cards.cpp` turns a solution into the standard keywords and back;
`solve --write` and `--frame` record it through `update_fits_header` in
`obj_frame`, which first removes every keyword of an older solution. The
SIP specification is saved under `evidence/sip/`. Step 8: `obj_phot`
(`src/phot/zero_point.cpp`) fits the zero point and color term in Gaia G
from the stars the solution matched, stated at a pivot color near the
Sun's (an assumption, 0.82, `--color`), and the limiting magnitude;
`solve` prints and writes them, and `magnitude_of` gives a source's
magnitude on that scale. Step 9: `src/core/error_model.cpp` finds the
factor and floor that make claimed uncertainties match residuals of known
truth (the factor is never under 1); `src/phot/sky_sources.cpp` applies
it per frame to positions and magnitudes and gives every source its place
on the sky; `src/extract/frame_quality.cpp` recognizes a frame whose stars
are doubled, which `solve` refuses unless `--any-quality`. `solve` takes
a frame (extraction first, shared with `extract` through `run_extraction`
in the CLI) or a source table, and writes the table with sky columns.
Step 5a: `src/catalog/grappa_catalog.cpp` reads GRAPPA3E (Gaia EDR3, MPC
name `Gaia3E`) from 1 file per square degree on disk, chosen with
`--grappa` or `catalog.source`; `catalog --grappa-bands` and
`--grappa-fetch` list and download its 10 archives (`download_file` in
`http_curl.cpp`; unpacking runs a 7-Zip program, not linked).
`tests/grappa_fixture.hpp` writes invented GRAPPA3E files. Milestone 3
has begun with `obj_orbit` (`src/orbit/`): `time_scales.cpp` (UTC to TAI
by the leap second table, TT, TDB, UT1, as 2-part Julian dates),
`earth_orientation.cpp` (frame bias, IAU 2006 precession, the 36 largest
nutation terms, sidereal time, the Earth-fixed to celestial rotation) and
`site_position.cpp` (a site's geocentric position in the star catalog's
axes at a UTC instant), then `designation.cpp` (the MPC's packed
designations and dates) and `orbit_file.cpp` (the MPC's orbit file, text
or gzip through zlib, with a binary copy that loads in 0.15 s);
`objectica orbits <file>` shows the file or one orbit. Step 3 is stage 1
of predicting known objects: `two_body.cpp` (Kepler's equation and the
place on an ellipse), `earth_approx.cpp` (the Earth from JPL's approximate
elements, good to 0.000135 au, for screening only) and `screening.cpp`
(observer, light-time, H, G magnitude, a margin per object, every orbit
tested on all cores); `objectica known <frame or sources.fits>` lists the
candidates, with the orbit file from `--orbits` or `$OBJECTICA_ORBITS`.
Screening positions are never compared with a measurement. Reference
values are in `tests/two_body_reference.hpp`, generated by a script under
`evidence/m3/screening/scripts/` from 50-digit arithmetic and saved JPL
Horizons tables. When injecting faults to prove a test can fail, give the
restored file a fresh time stamp, or the faulty object stays built (this
gave 2 false reports). Step 4: `obj_data` (`src/data/data_sets.cpp`) is the
registry of outside data files (`orbits`, `jpl`, `earth`, `leap`), their
state, and fetching with a size and content check before anything is
replaced; `objectica data`, `data fetch <set>` and `data check`. The data
folder is `--dir`, `$OBJECTICA_DATA`, the observatory file's `data.dir`,
then `~/.local/share/objectica`; `known` finds the orbit file there.
Nothing is fetched unasked. A contact address goes to JPL's servers only,
and only if entered (`$OBJECTICA_JPL_CONTACT` or `data.jpl_contact`); it
is never printed. `src/core/sha256.cpp` is the digest, and
`src/orbit/eop_file.cpp` reads the IERS file of UT1 - UTC and the pole.
Step 5: ASSIST and REBOUND are git submodules under `third_party/`, pinned
by commit and compiled by our CMake (`OBJ_WITH_ASSIST`, on by default);
`src/orbit/assist_shim.c` is the only file that includes their headers,
which do not compile as C++. It checks the files' time span itself (ASSIST
crashes far outside it), holds 1 lock around integrating, and puts the
SIGINT handler back. `precise.cpp` is stage 2: the starting state from an
orbit's elements (`heliocentric_state` in `two_body.cpp`, speed from the
semimajor axis and the Gaussian constant, not the file's rounded mean
motion), the observer from JPL's Earth and the site, 3 light-time passes
and the astrometric place, behind an `Ephemeris` interface that tests fill
with a stand-in. `objectica known` integrates every screening candidate and
stops when JPL's files are missing (`--screen` lists the screening alone).
`tests/assist_test.cpp` holds stage 2 to saved Horizons tables
(`tests/precise_reference.hpp`) and runs only when `OBJ_TEST_JPL` names the
folder of JPL's 2 files; run it before moving either pin. Step 6:
`known_objects.cpp` is the arithmetic of measuring known objects (places
per frame, the source that answers within a circle of 2 to 6 arcseconds,
residuals along and across the motion, the track test, the night's
summary with its clock offset and the ratio of scatter to claimed
uncertainty); `objectica known --measure <sources.fits>...` runs it over a
night's solved tables and `-o` writes the `KNOWN` table, whose columns of
words `write_fits_table` now supports. A track of fewer than 3 positions
is listed and never summed. `tests/stand_in_ephemeris.hpp` is the
ephemeris tests use in place of JPL's files, and `tests/plant_known.cpp`
plants a moving object of known residual into copies of a solved table
for the workflow test, whose measuring part runs only with `OBJ_TEST_JPL`
set. Measured on the archive: claimed uncertainties of faint moving
objects are 1.76 times too small along the motion, because they are
trailed and were fitted as stars. Step 6a mends it: `known --measure
--frames <folder>` measures each object found again from the frame's
pixels as the trail of its motion (`src/phot/known_trail.cpp`: length and
direction from the orbit through the plate solution, position and flux
fitted, the fit's uncertainty exchanged for the star fit's in the table's
total). Without `--frames` the tables' star fits stand and the command
says so. `tests/known_trail_test.cpp` holds it to synthetic trails of
known place; the command's part runs in the workflow test only with
`OBJ_TEST_JPL`. About 1.2 remains unexplained (open). `report` leaves
out a trailed image that was fitted as a star (`is_trailed_image`: moved
half a star width or more) unless `--star-fits`, and marks trailed images
with the MPC's note `t`. Step 7:
`obj_report` (`src/report/`). `ades.cpp` holds an ADES file as words (the
text of every value), writes and reads it as XML and PSV, and prints
numbers by the ADES description's rules (2 significant figures in an
uncertainty, decimals from the uncertainty); `ades_check.cpp` is the 2
layers of checking, the MPC's schema through libxml2 and the MPC's rules
beyond it; `report.cpp` chooses positions from `KNOWN` tables (at most 5
an object a night, none of fewer than 3, none with a suspect time), builds
the file from the observatory file's `report` section and each rig's
`telescope`, and holds the code application's rules. `objectica report
<known.fits>... -o <name>` writes `<name>.xml` and `<name>.psv` only when
both layers pass (`--draft` writes them marked as drafts), and
`report --check <file>` checks any ADES file. Nothing is ever sent. The
schema (`submit.xsd`) is not in the repository, since its license is not
established: `objectica data fetch ades` brings it, and its tests run
only when `OBJ_TEST_ADES_XSD` names it; a stand-in schema written by the
tests exercises the libxml2 path everywhere. `config/ades_values.json` is
the MPC's lists of valid modes, catalogs, bands and notes, made from the
saved MPC page by `evidence/m3/ades/scripts/make_ades_values.py`; make it
again from a newly saved page, never edit it by hand. `known --measure -o`
records what a report needs (rig, catalog, band, exposure, the solution's
fit, the near-Earth and numbered flags, suspect timing), so a `KNOWN`
table written before step 7 is refused by `report`. Step 8:
`src/data/mpc_api.cpp` reads an answer of the MPC's orbits API (its
Keplerian set, which is the orbit file's record with every digit), asks
for 1 object by GET with a JSON body (`Http::send_json`), and keeps
answers under the data folder's `mpc_orb/`; `known --measure
--mpc-orbits` uses them. The API is asked only when the observatory
file's `mpc.online` is true, and tests use a stand-in doorway. Measured:
API orbits change the residuals of the 2 M1 nights by a few thousandths
of an arcsecond, so the orbit file's rounding is not what limits them.
`data fetch lists` brings the MPC's bands, catalogs and observatory
codes through the API (`Data_file::method` and `body`), and `report`
then uses them and checks the station code. `src/orbit/planner.cpp`
(zenith from the site's place at 2 heights, the dark hours, objects by
two-body motion every 10 minutes) and `objectica targets --date` list
the numbered near-Earth asteroids of V 16 to 18 a site can observe on a
night; `tests/planner_test.cpp` holds altitudes and twilight to astropy
values made by `evidence/m3/planner/scripts/reference.py`. The Moon
comes from JPL's files (`Ephemeris::moon`, `moon_from`): a target within
30 degrees of it while it is up is left out (`--moon`), and without the
files the list says the Moon is not considered. `exp` is the longest
exposure that trails an object 1 star width (`exposure_for_trail`,
`--seeing`, `--trail`). In application mode `report` prints where each
object stands (`Application_object`, filled by `check_application`) and
names the ones needing a second night as a `targets --only` command;
`targets --only <list>` plans for those alone. `objectica submit <report>` posts a report to the
MPC's TEST endpoint (`src/report/submit.cpp`, `Http::post_multipart`);
the live endpoints are not in the program. It is a rehearsal without
`--send`, sends only a report that passes both layers of checking, takes
the contact address from `OBJECTICA_MPC_CONTACT` or `mpc.contact` and
never prints or records it, and records every post under the data
folder's `submissions/`. Tests post to a stand-in doorway or a loopback
port, never to the MPC; when injecting faults into this code, never
remove the `submit_test_root` the workflow test sets, or the test would
post to the MPC.
Milestone 4's design and build order are in
[docs/design-review-submission.md](docs/design-review-submission.md);
keep its "As built" records current. Step 1: `obj_store` (`src/store/`,
built when `OBJ_WITH_DB` is on, the default). `database.cpp` is the only
file that includes the MariaDB Connector/C headers; statements take a `?`
for each value and values are escaped by the client library, never pasted
into the text. `migrations.cpp` holds the numbered steps that make the
tables: never edit a released step, add a new one, and write every
statement so it can run again (`IF NOT EXISTS`). `db_settings.cpp` finds
the password outside the observatory file (`OBJECTICA_DB_PASSWORD` or a
file only its owner can reach). `objectica db status` and `db init`.
Step 2: `night_store.cpp` reads a night from the files the pipeline
writes (a solved table's primary header is the frame's header plus the
solution; the `KNOWN` table gives the rows) and records it in 1
transaction, replacing an earlier record of the same sequence; `objectica
night <tables>`, `night --run <folder>` (solves and measures first, each
solve a child run of the program through `run_program` in `src/core/`)
`night --list`, `night --check` (recorded files against the disk) and
`night --forget <label>`. A test that records a night forgets it again.
`require_current` in `migrations.cpp` is what a command calls before it
uses the tables. Step 3: `obj_api` (`src/api/`): `api_queries.cpp` makes
the JSON (numbers as numbers, NULL as null) and `review_server.cpp` is
the cpp-httplib server, read-only so far; `objectica serve` (port 8765).
Without a certificate it binds only a loopback address; with `--bind`
beyond it (David's decision of 2026-12-18) it speaks HTTPS with a
self-signed certificate (`src/api/tls.cpp`, OpenSSL, `OBJ_WITH_TLS`) and
every path but the page and signing in needs a session for a client that
is not this machine (`open_without_login`). A request whose Host header is
not a loopback name or 1 of the LAN names is refused; keep all of this
when adding paths, and give every new path a test in
`tests/api_test.cpp`, whose `test_lan_access` binds this machine's own LAN
address for a moment. Step 4:
`src/frame/png_file.cpp` writes 8-bit gray PNG on zlib (libpng is not
linked); `src/api/cutout.cpp` cuts a picture from a frame's rows (a
mosaic cell's 2 greens averaged), turned north up and east left by 1 of
the 8 whole-pixel turns chosen from the plate solution, stretched from
the picture's own sky and noise; `frame_pictures.cpp` serves it as
`/api/frames/<id>/cutout` and lists what is in it as `.../overlay`. A
request names a frame by id, never a file. Pictures are for looking,
never for measuring. Do not run the tests against a database a server is
showing someone: they empty it. Step 5: the review pages are `web/`
(`index.html`, `app.css`, `app.js`; no build step, nothing loaded from
another site), given out by `serve` from the installed copy, the source
tree or `--pages`. The script builds the page with text nodes only (never
`innerHTML`: names come from files on disk), and the server's
Content-Security-Policy header forbids script or style written into a
page, so keep both in their own files. What the pages do in a browser has
no automatic test: after changing them, load them (Chrome is on this
machine: `google-chrome --headless=new --screenshot`) and go through
`web/CHECKLIST.md`. Step 6a: `src/core/pbkdf2.cpp` (HMAC-SHA-256 and
PBKDF2, written here, not taken from OpenSSL, which is linked only for
the server's HTTPS; test vectors copied from the
saved RFCs by script), `src/store/accounts.cpp` (users, passwords stored
as PBKDF2 keys with 600000 iterations, sessions whose tokens are stored
only as SHA-256) and `review_store.cpp` (decisions about a track or a
position, each a new row, the latest in force; the audit trail);
`objectica user`. A server path that changes anything goes through
`post_allowed` in `review_server.cpp` (the `X-Objectica-Request` header,
the Origin, a JSON body) and needs a session; keep both for every new
POST. Tests store passwords with 1000 iterations, never the default.
Step 6b: `make_report` in `src/report/report_builder.cpp` builds and
checks a report in 1 call (valid only when the schema was checked and no
error found); `src/api/report_store.cpp` builds one from the accepted
objects of the recorded nights, less rejected positions, reading each
night's `KNOWN` table again after comparing its SHA-256, writes it under
the data folder's `work/reports/` and records it (migration step 4).
Reports outlive their nights. `cmd_report` still has its own copy of the
steps `make_report` takes; change both or fold one onto the other.
Step 7a: `src/api/submission_store.cpp` records an approval (a person,
a report, an endpoint, the SHA-256 of the PSV to be sent) and sends an
approved report to the MPC's test endpoint, checking again at each step
that the report is valid, unchanged, and its positions still accepted
(migration step 5). Step 7b: the live addresses are in 1 function,
`submit_live` in `src/report/submit.cpp`, which sends nothing unless its
permit says live submission is enabled and names the SHA-256 of the text
it was handed. Lock 1 is the setting `mpc.live_enabled`
(`src/store/settings.cpp`), lock 2 an approval for "live", given only
after the test endpoint received the same text; a position received live
is not sent again, in any report. A record counts only for the address
it was made for: an approval names its address (`approval.url`,
migration step 7), and `test_received` and `already_sent_live` count
only sendings to where a sending would go now (`Send_roots`), so a
rehearsal against stand-ins opens and closes nothing for the MPC; keep
that when adding any check that reads approvals or submissions. `ask_submission_status` asks the MPC about a live
submission, at most once in 60 seconds (migration step 6). Never use the
live address in a test, a trial or a fault: by hand, set
`mpc.submit_test_root`, `mpc.submit_live_root` and
`mpc.submission_status_url` to a loopback stand-in, all 3. Step 8:
`src/api/data_page.cpp` puts the data registry behind the server
(`/api/data`, and `POST .../size` and `.../fetch`, which reach outside
and so need a session); `Data_fetcher` runs 1 fetch at a time on its own
thread and is the last member of the server's state so that it ends
first. `download_file` can be stopped (`Fetch_options::stop`). A contact
address goes in no JSON, only whether one would be sent. The outside
services' switches stay in the observatory file and are shown, not
changed, on the page. Tests fetch through `file://` and a loopback
stand-in only. The request leaves through an `Http` doorway the caller gives:
tests give a recording stand-in (`Recording_doorway` in `api_test.cpp`)
and must never give `Curl_http`, so no test or injected fault can post to
the MPC. A post to the MPC, test endpoint
included, needs David's word each time. The 3 tests that use the test database share the
`test_database` resource lock; give any new one the same.
`tests/store_test.cpp` runs its server tests only when `OBJ_TEST_DB`
names a database ending in `_test`, which it empties; never point it at a
database in use. On this machine use a throwaway MariaDB instance in a
scratch folder, not the server the other tools use. No test or
fault may make a command connect without an explicit socket or host: the
example observatory file's `database` section would reach the local
server.
Plan export for N.I.N.A. (David's decision of 2026-12-18 to build it
before milestone 5; design in
[docs/design-nina-sequences.md](docs/design-nina-sequences.md)):
`obj_plan` (`src/plan/`). `nina_sequence.cpp` reads the site's template
sequence, copies its 1 target block once a target (new `$id`s, `$ref`s
redirected within the copy, closure only in the last block; a time
source, which N.I.N.A. shares program-wide, held once in the file and
referred to after, or N.I.N.A. reads the step as Unknown), and checks
the result against the template field by field and in order, since
N.I.N.A. turns an entry it cannot read into an "Unknown" placeholder and
loads on; keep every object's fields in the template's order
(`ordered_json`). A southern declination's degrees carry the sign
beside `NegativeDec`, as N.I.N.A. writes them; unsigned, N.I.N.A. points
north of the target by twice its minutes and seconds. `night_windows.cpp` places the windows and converts to
the observatory computer's clock through the system's time zone data:
N.I.N.A.'s times are local clock times with no date. `objectica nina`
writes `objectica-<date>-application.json` (`--label` changes the last
word; `--not-before` plans a night begun late) and a `.txt` list into
`nina.sequence_folder` (an `objectica` folder inside N.I.N.A.'s sequence
folder) and replaces only a file of its own, asked. A target whose
field lacks GRAPPA3E zone files on disk is left out
(`grappa_missing_archives` in `grappa_catalog.cpp`; `--any-catalog`,
`--field`), checked whenever a GRAPPA3E folder is known and
`catalog.source` is not "gaia". It never sends to
N.I.N.A. or starts anything. Tests use the invented template in
`tests/nina_fixture.hpp`; the site's own only when
`OBJ_TEST_NINA_TEMPLATE` names it, and never copied into the repository.
`objectica --threads <n>` or `OBJECTICA_THREADS` holds a process to that
many threads (`thread_limit` in `src/core/parallel.cpp`). Measured
(design-extraction-solving.md, section 10.1): 1 solve kept only 20 of 80
cores busy because `parallel_ranges` gives each thread 1 fixed range.
`parallel_chunks` hands work out in small pieces as threads come free;
use it for loops whose items cost unequal work (the 2 source-fitting
loops do), and `parallel_ranges` where a caller counts on 1 range a
thread, as the flat mean in `calibrate.cpp` does. With it a solve of an
ordinary frame takes 4.6 s against 6.8. The solver stops at a solution
it confirms and refuses, which took a crowded frame from 62 s to 20.
Many solves at once with no limit is still the fastest way through many
frames. When building while a
long run is going, give `cmake --build --parallel` a number.
Data tests use invented files through `file://` addresses, and
`tests/download_test.cpp` starts a web server inside the test on the
loopback address; neither leaves the machine. The milestone's
design and build order are in
[docs/design-known-objects.md](docs/design-known-objects.md); keep its
"As built" records current. Orbit file tests use an invented file, and the
real one only when `OBJ_TEST_MPCORB` names it. David chose to write these here instead of linking
ERFA. Every formula cites USNO Circular 179 or the IERS Conventions
tables, saved under `evidence/m3/earth/`, where `scripts/check_sources.py`
checks each coefficient against the saved source; ERFA is the test
reference only (`tests/erfa_reference.hpp`, made by
`scripts/erfa_reference.py`), and measured accuracy is stated in the
headers. Keep that standard for numerical code: cited source, stated
units, validity and measured accuracy, an independent reference test. The design document, sections 4.3 to 4.5 and 5 to 8, holds
the measured behavior; keep it current. Measurement outputs cited there are saved under
`evidence/m2/` with a ledger. What milestone 1 built: `obj_frame` reads FITS through CFITSIO, resolves headers through
the dialect table in `config/dialects.json`, parses times and angles, and
extracts Bayer color planes. It also loads the observer's own observatory
file (sites, rigs, each rig's time rule), matches a frame to its rig, applies
the time rule, flags suspect timing, and checks the site. `objectica frame
<file>` shows all of it.

`obj_calib` applies masters to a light frame: dark subtraction and flat
division normalized per color. `obj_frame` reads XISF masters and writes
float FITS. `objectica calibrate` does one frame with masters named on the
command line.

Calibration frames are chosen by the observer, per sequence (requirement
R-109); Objectica never applies a master nobody chose. The WBPP log reader in
`obj_calib` is a test reference and an optional import (`--from-wbpp`), not
the way masters are normally found: many sequences never go through
PixInsight.

`objectica sequences <folder>` groups light frames into sequences (one field,
rig, night, filter and set of camera settings). A frame's rig name is taken
first from the archive path, as nightwatcher-ingest filed it, through the
`archive` layout in the observatory file; Objectica's own match rules are the
fallback.

`objectica master` builds a master dark, flat or bias from raw calibration
frames (`src/calib/master.cpp`): strip-wise reading under a memory budget, a
clipped mean per pixel, checks that the inputs belong together.

The calibration store (`src/calib/selection.cpp`) holds registered masters,
defaults per rig, and the selection for each sequence, in one JSON file:
`--store`, then `$OBJECTICA_CALIBRATION`, then
`~/.config/objectica/calibration.json`. It moves into the database at
milestone 4. Commands: `masters`, `select`, `defaults`, and `sequences
--suggest`. `calibrate` with no masters named uses what is stored for the
frame's sequence. A sequence with no selection and no rig default is held
for a person (David's decision) and `calibrate` refuses it.

`calibrate` also finds bad pixels from the masters it applies
(`src/calib/bad_pixels.cpp`: hot in the dark, abnormal response in the flat)
and repairs them from good neighbors of the same color; `--mask` writes the
map. Later stages must treat repaired pixels as estimates.

`tests/selection_workflow.cmake` drives the built program through the whole
path a user takes; extend it when a command's behavior changes.

The observatory file is searched for at `--observatory`, then
`$OBJECTICA_OBSERVATORY`, then `~/.config/objectica/observatory.json`, then
`/etc/objectica/observatory.json`. David's own copy is at the third of those,
outside the repository; `config/observatory.example.json` is the invented
example that ships. The build order is in the architecture,
section 12; the decisions already made are in section 13 and are not to be
reopened without David saying so.

## Build and test

```sh
git submodule update --init
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

CI adds `-DCMAKE_CXX_FLAGS=-Werror`. Keep the build free of warnings.

## Layout

```
src/core/     what every library needs: build information, parallel_ranges,
              the small symmetric solver, the error model, SHA-256
src/frame/    FITS and XISF input, FITS output, dialect table, observatory
              file, time and angle parsing, Bayer planes
src/calib/    sequence grouping, master building, the calibration store
              (selections, rig defaults, suggestions), calibration
              arithmetic, bad pixel map and repair, WBPP log reader
src/extract/  detection image, sky background and noise, source finding,
              star profile model, profile fit (stars and trails), the
              frame's star shape, measurement of every source and the
              source table (milestone 2, growing)
src/catalog/  reference stars: the catalog interface, proper motion to a
              date, the cache of fetched fields, the Gaia query client,
              the GRAPPA3E reader, and the libcurl doorway to the network
src/solve/    the tangent-plane projection with SIP distortion, triangle
              matching, the plate solution, and its FITS keywords
src/phot/     the brightness scale (zero point, color term, limiting
              magnitude), a solved frame's sources on the sky with
              checked uncertainties, and an object of known motion
              measured as a trail
src/orbit/    time scales, the Earth's orientation and a site's position
              in space; MPC designations and the orbit file reader;
              two-body motion, an approximate Earth and the screening of
              the orbit file against a field; the C doorway to ASSIST and
              REBOUND and the precise place of an object from a site;
              known objects matched to a night's sources, residuals and
              the night's summary (milestone 3, growing)
src/report/   the report to the Minor Planet Center: ADES as XML and PSV,
              the schema and rule checks, positions chosen and printed,
              the code application's rules, posting to the MPC's test
              endpoint and the record of what was posted
src/store/    the MariaDB database: the connection, the numbered steps
              that make its tables, and where the password comes from
              (milestone 4, growing)
src/api/      the review server: JSON answers about what is on record,
              to this machine only (milestone 4, growing)
src/data/     the outside data files: registry, state on disk, fetching
              with checks, the leap second table from fetched files
src/cli/      the objectica program; one row in k_commands per subcommand
web/          the review pages the server gives out: 1 document, 1 style
              sheet, 1 script, and the checklist for trying them by hand
config/       data files read at run time: the dialect table, the MPC's
              lists of valid ADES values, and an example observatory file
              with invented values
src/<name>/   one directory per library in the architecture's component table
include/      public headers and the generated version header template
tests/        one <name>_test.cpp per unit; test_util.hpp is the framework
third_party/  vendored single-header libraries, and ASSIST and REBOUND
              as git submodules; see its README
docs/         requirements and architecture
evidence/     local only, git-ignored: saved sources behind the documents
```

CMake targets are prefixed `obj_` (`obj_core`, `obj_warnings`); options are
prefixed `OBJ_`.

## Conventions

David's global `~/.claude/CLAUDE.md` applies in full. What is specific here:

- **Naming** follows Sun's cstyle: lower case with underscores for variables,
  functions and namespaces. Types take cstyle's user-program convention, a
  capitalized first letter and underscores between words: `Build_info`,
  `Frame_set`. Not `BuildInfo`. Members of an `enum class` are `PascalCase`,
  scoped `constexpr` constants take a `k_` prefix, private members a trailing
  underscore. The sibling projects (StarBase, NightWatcher2) predate this and
  use `PascalCase` types; do not copy that here.
- **Braces**: the opening brace of a function body is alone on its line, with
  the return type on the line above the name. Every other opening brace ends
  its line. Never put a braced block on one line.
- **Indentation** is 4 spaces, no tabs, with 80 columns as the target.
- **File header** on every source file: Author, File, Purpose, Created, Last
  Modified, Version, License.
- **Function comments**: every function has a `//` comment directly before
  it (above the return type), at its definition and at its declaration in
  a header, tests included. It says what the function does and, where the
  signature does not, the units, what comes back and what happens on bad
  input. The full description belongs at the declaration; the definition's
  can be 1 or 2 lines. `tests/check_function_comments.py` runs
  as the `function_comments` test and fails on a definition without one;
  it does not see members defined inside a class body or declarations.
- **Tests** use `tests/test_util.hpp` and nothing else. FITS files for tests
  are written by `tests/fits_fixture.hpp` with invented values; a test that
  needs real frames skips itself when they are absent, so CI stays
  self-contained. Never put the real site's coordinates in a test.
- **Nothing personal in the repository**: no site coordinates, observatory
  code, contact address or credential in source, tests or defaults
  (requirement R-813).
- **Databases**: MariaDB Connector/C (`libmariadb`) only.

## Evidence

Every external fact in `docs/` is tied to a saved source under `evidence/`,
with a sha256 ledger per folder. Before adding or changing such a fact, save
the source, add it to the ledger, and machine-check any quotation against the
saved copy. Mark conclusions as derived and unanswered questions as open.

When implementing anything that follows an MPC rule or file layout, check it
against the saved source at that moment. The quoted passages in the
requirements were machine-checked; the tables of field names, column
positions and API parameters were not.

## Related repositories

Under `/home/gilinsky/devel/astronomy/`, for patterns and for the optional
integrations in the architecture, sections 6 and 7. Objectica links none of
their code.

- **NightWatcher-v2**: the extension registry, the cpp-httplib server, PBKDF2
  login, CPack and debconf packaging.
- **StarBase**: frame index, rigs, sites; the CMake layout this project
  follows.
- **nightwatcher-ingest**: files frames into the archive and runs hooks.
