<!--
  Author:        David Gilinsky
  File:          docs/design-review-submission.md
  Purpose:       Design for review: how milestone 4 stores what the pipeline
                 produces, shows it to a person in a browser, records that
                 person's approval, and sends an approved report to the
                 Minor Planet Center, with the decisions still to make and
                 the order of building.
  Created:       2026-12-14
  Last Modified: 2026-12-18
  Version:       0.15 (draft; decisions made, steps 1 to 8 of 9 built, step 9 rehearsed against a stand-in, the pages reachable from the LAN)
  License:       GPL-3.0-or-later
-->

# Design: storage, review and submission

Draft for review, as of 2026-12-14. It covers milestone 4 of the
[architecture](architecture.md): the `store` and `api` libraries, the review
interface, the settings and data pages, and submission to the Minor Planet
Center (MPC) behind a person's approval. Section 11 lists the decisions
made, and section 12 the order of building. Nothing here is built except where section 2 says so.

Sources. What the sibling projects do was read from their local
repositories on 2026-12-14 and saved as
`evidence/m4/design/siblings_2026-12-14.txt`. What the MPC says about
submission was saved on 2026-12-10 under `evidence/mpc/`, and the 1 post
made so far and the status query after it are under `evidence/m4/submit/`.
A statement marked **observed** was read from one of those files; one
marked **derived** is a conclusion and says from what. This document has
not had an independent review.

## 1. What the milestone is for

Today a night goes from frames to a checked report through 5 commands, and
every result is a file: a source table per frame, a `KNOWN` table per night,
a report as XML and PSV. That is enough to produce a report and not enough
to send one, for 3 reasons the requirements give:

- **R-401**: no measurement leaves the machine without an explicit approval
  by a person. Nothing yet records an approval, so nothing may go to a live
  endpoint.
- **R-402 and R-403**: the person approving has to see the evidence:
  the object in each frame, blinked, with its fit, its residuals and what
  else is nearby. Tables of numbers on a terminal do not show whether a
  measured "object" is a hot pixel or the wing of a star.
- **R-404 and R-508**: who approved what, when and with which software
  version must be on record, and sending to the live endpoint must be off
  until enabled and then need an approval for each report.

The milestone ends when the observatory code application can be reviewed in
a browser, approved, sent to the MPC's test endpoint and then to the live
one, with every step on record.

## 2. What exists already

| Piece | Where | State |
|---|---|---|
| Report, checked twice | `obj_report`, `objectica report` | Built (milestone 3, step 7) |
| Application rules and progress per object | `check_application`, `report --application` | Built |
| Residuals, clock offset, scatter against claims | `known --measure` | Built |
| Post to the MPC's test endpoint, with a record | `obj_report/submit.cpp`, `objectica submit` | Built; the record is a JSON file under the data folder |
| Outside data files | `obj_data`, `objectica data` | Built for the command line |
| Calibration choices | `src/calib/selection.cpp` | Built; 1 JSON file, to move into the database |
| HTTP server library | `third_party/httplib/httplib.h` | Vendored; used by tests only |
| The live MPC endpoints | | Not in the program |

The architecture's "progress ledger" and "residual check before sending"
(its section 8) therefore exist as command output. Milestone 4 gives them a
place to be kept and a page to be read on.

## 3. Shape

```
  command line                          browser
  ────────────                          ───────
  objectica night <folder>              review pages (static HTML and
    solve, known --measure,             JavaScript, no build step)
    records the results     ─┐                    │
                             ▼                    ▼
                        ┌─────────┐   JSON   ┌─────────┐
   files on disk ◄──────│  store  │◄────────►│   api   │  objectica serve
   (tables, frames)     │ MariaDB │          │ httplib │  (loopback, login)
                        └─────────┘          └─────────┘
                             ▲                    │ cutouts as PNG,
                             │                    │ made on request
                        approvals, reports,       ▼
                        submissions          report ──► test endpoint
                                                  └───► live endpoint
                                                        (2 locks)
```

3 new parts:

- **`obj_store`**: the database layer. It records what each stage produced
  and where the files are, and holds the records that have no file:
  approvals, the audit trail, submissions, settings.
- **`obj_api`**: a JSON interface over the store, and the server that
  carries it. It also cuts pictures out of frames on request.
- **The review interface**: static pages the server hands out, which call
  the JSON interface.

The architecture has the daemon (`objecticad`) serve the interface, and
places the daemon at milestone 7. Milestone 4 needs a server sooner, so the
command-line program gains `objectica serve`, which runs the same server in
the foreground until stopped. The daemon later wraps that server with a
job queue and a file watcher; nothing here is thrown away.

## 4. Storage

### 4.1 What goes in the database and what stays a file

Pixels and long tables stay files, where the existing commands read and
write them. The database holds an index of them and every record a person
or a later stage asks questions of.

| Kept as files (path and checksum in the database) | Kept in the database |
|---|---|
| Frames, never moved or rewritten | Frame sets and their frames: rig, night, field, filter, times, timing flags |
| Calibrated frames and bad pixel maps | Per-frame solution summary: center, scale, scatter, stars matched, zero point, limiting magnitude, refusal reason |
| Source tables (`SOURCES` with sky columns) | Known-object positions: one row per object per frame, as the `KNOWN` table holds them |
| `KNOWN` tables | Tracks: one row per object per night, with its judgment and summary |
| Reports as written (XML, PSV) | Reports: content checksum, check results, state |
| | Review decisions per position and per track |
| | Approvals and the audit trail |
| | Submissions and their status |
| | Calibration masters, rig defaults and selections (from the JSON store) |
| | Users, sessions, settings |

A row that points at a file carries the file's SHA-256, so a file changed
behind the database's back is noticed and not silently trusted.

The observatory file stays the place where sites, rigs, time rules and the
`report` section are described. The database refers to rigs and sites by
name. Moving that file's content into the database is not part of this
milestone.

### 4.2 Provenance

Every measurement row records what produced it: frame, software version,
catalog and its version, time rule, the plate solution's fit, and the orbit
source. Most of these are already columns of the `KNOWN` table (step 7 of
milestone 3 added them for the report). The store adds a hash of the
settings that were in force.

### 4.3 The database itself

- MariaDB through MariaDB Connector/C, as the architecture decided. Its own
  database, named `objectica` unless configured otherwise, sharing no table
  with the other tools.
- **Observed** in the sibling projects: the database layer is a build
  option that is on by default (`SB_WITH_DB`, `NW_WITH_DB`), found through
  `pkg_check_modules(... libmariadb)`, and StarBase keeps a
  `schema_version` and applies `.sql` files. Objectica follows that:
  `OBJ_WITH_DB`, on by default. With it off, every command that exists
  today works as it does now, and `serve` and `night` say the build has no
  database.
- The schema is created and upgraded by the program (`objectica db init`,
  and on `serve` start), by numbered migration steps recorded in a
  `schema_version` table. A step is never edited after release.
- Connection settings (host, port, database, user) come from the
  observatory file's new `database` section. The password comes from an
  environment variable or a file readable only by the user, never from the
  repository and never printed (requirement R-813).
- `objectica db import-calibration` reads the existing JSON calibration
  store into the database once. Afterward the calibration commands read and
  write the database when the build has one, and the JSON file otherwise.

### 4.4 Tables (first cut)

Names are lower case with underscores. Each table has an integer key, and
times are UTC.

| Table | One row per | Main content |
|---|---|---|
| `schema_version` | migration step | number, applied at |
| `frame_set` | sequence (field, rig, night, filter, settings) | key fields, counts, state |
| `frame` | light frame | path, checksum, mid-exposure time, time rule, timing suspect |
| `solution` | solved frame | summary of the plate solution and brightness scale, source table path, refusal reason |
| `known_position` | object in a frame | the `KNOWN` table's columns |
| `track` | object on a night | positions kept, residual summary, judgment |
| `review` | decision on a position or track | accepted or rejected, by whom, when, note |
| `report` | report built | kind (ordinary or application), file paths, checksum, check results, state |
| `report_position` | position in a report | which `known_position` went in |
| `approval` | approval given | report checksum, purpose (test or live), who, when, software version |
| `submission` | post made | endpoint, when, checksum sent, HTTP status, submission ID, later status |
| `master`, `rig_default`, `selection` | as the JSON store holds them | |
| `user`, `session` | login | salted PBKDF2 hash, session token |
| `setting` | setting | name, value, changed by, changed at |
| `audit` | action | who, when, what, on which record |

## 5. The JSON interface

Read-only unless marked. Paths are under `/api`.

| Path | Gives or does |
|---|---|
| `GET /nights` | frame sets, newest first, with counts and state |
| `GET /nights/{id}` | frames with their solution summaries; tracks with their judgments |
| `GET /tracks/{id}` | an object's positions that night, residuals, claimed uncertainties |
| `GET /frames/{id}/cutout?ra=&dec=&size=&stretch=` | a PNG cut from the frame (section 7) |
| `GET /frames/{id}/overlay?...` | what is in that cutout: known objects, reference stars, sources, each with pixel position and label |
| `POST /review` (changes) | accept or reject a position or a track, with a note |
| `GET /reports`, `GET /reports/{id}` | reports with their check results and the text of both forms |
| `POST /reports` (changes) | build a report from accepted tracks |
| `POST /reports/{id}/approve` (changes) | record an approval for the test or the live endpoint |
| `POST /reports/{id}/submit` (changes) | post it, if approved |
| `GET /submissions` | what was sent and what came back |
| `GET /application` | the code application's ledger: each object and where it stands toward the 10 needed |
| `GET /data`, `POST /data/{set}/fetch` | the outside data sets and their state; start a fetch |
| `GET /settings`, `PUT /settings/{name}` | settings, each outside service separately |
| `POST /login`, `POST /logout` | a session |

Every path that changes something needs a session, writes an `audit` row,
and refuses when the record it acts on has changed since the page was
loaded.

## 6. The review interface

Static HTML and JavaScript with no build step, as in the sibling projects.
5 pages:

1. **Nights.** Each sequence with what was found in it and what awaits a
   decision.
2. **A night.** Its frames (solved or refused, and why) and its objects:
   predicted, found, residual summary, the ratio of scatter to claimed
   uncertainty, the clock offset the night implies.
3. **An object on a night** (the review page). Cutouts of every frame
   centered on a fixed point of the sky, so that stars stay still and the
   object moves when the frames are blinked. Beside them: the predicted
   place and the measured one marked in each frame, the fit and its trail,
   the residual of each position along and across the motion, and anything
   catalogued nearby. Each position can be rejected with a reason, and the
   track accepted or rejected as a whole. Controls for blink rate, zoom,
   contrast and inversion (R-403).
4. **A report.** The positions chosen, the result of both layers of
   checking, the text as it will be sent, the application's ledger when it
   is one, and the buttons section 8 describes.
5. **Settings and data.** Each outside service with its switch, off by
   default; the outside data sets with their state and a fetch button
   (R-608, R-813).

Annotation (R-405 to R-408) is drawn by the browser over the picture from
the overlay list, as the architecture has it, so labels can be switched by
kind without fetching the picture again. Exporting an annotated view as an
image file is left to step 8 and may slip to a later milestone.

## 7. Pictures for the browser

A frame is 61 megapixels of 16-bit data from a color mosaic; a browser
needs small 8-bit pictures.

- **Cutouts are made on request** from the frame (the calibrated one when
  there is one) and cached on disk under the work tree. A review page of 20
  frames at 256 pixels square is 20 small files.
- **What is shown** is the detection image's kind of picture: the 2 green
  pixels of each mosaic cell averaged, at half the frame's resolution. It
  is for looking, never for measuring.
- **Stretch**: sky level and noise come from the frame's background mesh,
  and the picture runs from a little below sky to a chosen number of noise
  units above it, so faint objects show and every frame of a blink has the
  same look.
- **Registration for blinking**: each frame's cutout is centered on the
  same sky position through that frame's plate solution, shifted by whole
  pixels. Rotation between frames of 1 night is ignored (**derived:** the
  archive's sequences are taken with the same camera angle; to be checked
  on real frames in step 5).
- **Format**: PNG, 8-bit gray. See decision 3.

## 8. Approval and sending

### 8.1 States of a report

```
  built ──► checked ──► approved for test ──► sent to test
                                                   │
                        approved for live ◄────────┘
                               │
                               ▼
                         sent to live ──► status known
```

- A report that fails either layer of checking cannot be approved.
- An approval names the report by the SHA-256 of what will be sent. If the
  report is rebuilt, its checksum changes and the approval no longer
  applies.
- Approval for the test endpoint and approval for the live one are separate
  records.

### 8.2 The 2 locks on the live endpoint

1. **A setting**, off when installed, that enables live submission at all.
   Turning it on is itself an audited action.
2. **An approval for each report**, as above, given by a logged-in person on
   the report page after the report has been to the test endpoint.

The live endpoints' addresses enter the program in this milestone, in the
1 function that posts, which refuses unless both locks are open for the
checksum it is asked to send. The test endpoint keeps working without
either lock, as `objectica submit` does today, but still only with
`--send` or an approval for test.

### 8.3 What else is refused

- A position that was already sent to the live endpoint is not sent again.
  The `submission` and `report_position` tables say which were.
- A report whose positions include one a reviewer rejected.
- An application report that does not meet the application's rules, unless
  it is marked as not an application.

### 8.4 After sending

- The answer (HTTP status and submission ID) is recorded as it came.
- **Observed** (`evidence/m4/submit/status/`): the MPC's submission status
  interface answered "not found" for the ID the test endpoint gave, 8
  minutes after the post. Status is therefore asked only for live
  submissions.
- For those, status is asked at intervals within what the MPC's page
  allows, and each answer is recorded. The page's limits are to be read
  from the saved copy (`evidence/mpc/docs__mpc-ops-docs_apis_submission-status.html`)
  when step 7 is built, not stated here from memory.
- The contact address the MPC's form requires stays where it is now: an
  environment variable or the observatory file, never printed or recorded.

## 9. Who can reach it

- `objectica serve` listens on the loopback address unless told otherwise,
  so by default only programs on the same machine can reach it.
- Changing anything needs a login. Passwords are stored as salted
  PBKDF2-HMAC-SHA256 hashes and sessions as random tokens (**observed** in
  StarBase's `src/auth/password.hpp`). The first user is created on the
  command line (`objectica user add`).
- Reading may be allowed without login on the loopback address; see
  decision 5.
- Serving beyond the machine (TLS, as the siblings do with a self-signed
  certificate) was left to the daemon's milestone, and brought forward on
  2026-12-18 (decision 8).

## 10. Testing

- **The store** is tested against a real MariaDB server. **Observed**: the
  siblings' CI starts a `mariadb:11` service container. Objectica's CI
  did the same until Docker Hub refused the image on 2026-12-15 and
  2026-12-16; it now installs MariaDB from Ubuntu's packages in the job.
  The store's tests run when `OBJ_TEST_DB` names a
  database the test may create tables in and drop. Without it they skip,
  so the tests still pass on a machine with no server.
- **Migrations**: each step is tested from an empty database and from the
  step before it.
- **The interface**: a server started inside the test on the loopback
  address, as `download_test` does, with requests made through the existing
  `Http` doorway.
- **The locks**: the tests that matter most. Each way of sending to the
  live endpoint without both locks is tried and must fail, against a
  stand-in endpoint on the loopback address. No test contacts the MPC. The
  function that posts takes its addresses from a table the tests replace,
  as `submit_test_root` does today.
- **Pictures**: a PNG the code writes is read back by an independent reader
  in the test and compared pixel for pixel.
- **The pages**: `node --check` on each script (**observed** in StarBase's
  CI). Behavior in a browser is tested by hand against a checklist kept
  with the pages.
- Fault injection as before: each fault alone, from a passing baseline.

## 11. Decisions

Already made, in the architecture's section 13: MariaDB with Connector/C;
cpp-httplib and nlohmann/json; every report to the test endpoint first;
live submission off until enabled and then approved per report; each
outside service a separate setting, off by default.

Decided by David on 2026-12-14, each as recommended:

1. **A server before the daemon.** Add `objectica serve` now and let the
   daemon wrap it at milestone 7. The alternative, bringing the daemon
   forward, would also bring the job queue, the file watcher and
   packaging.
2. **How results reach the database.** A command, `objectica night
   <folder>`, runs solve and `known --measure` over a night and records
   everything. Starting and watching jobs from the browser is the
   daemon's work.
3. **Writing PNG.** Write a small 8-bit gray PNG writer here on zlib, which
   is already linked (about 100 lines, with a reference test), in keeping
   with the choices made for linear algebra, SHA-256 and the Earth's
   orientation. libpng is not linked.
4. **The database optional at build.** `OBJ_WITH_DB`, on by default, as the
   siblings do.
5. **Reading without login.** On the loopback address, pages can be read
   without a login and any change needs one.
6. **Where derived pictures go.** A work tree under the data folder
   (`<data dir>/work/`), cleared safely at any time.
7. **What an approval means for the application.** One approval covers the
   whole application report, not each object, since the MPC receives it
   as 1 submission.

Decided by David on 2026-12-18, each as recommended:

8. **Reaching the pages from the LAN.** Over HTTPS with a self-signed
   certificate made on first use, as NightWatcher2 does, rather than plain
   HTTP (which would carry the password and session token in the clear)
   or an SSH tunnel (no code change, but no use from a phone or tablet).
   OpenSSL is linked for it.
9. **Reading from the LAN.** From any address but this machine's own,
   every page needs a signed-in user; decision 5 still holds for this
   machine.

## 12. Order of building

Each step ends with something that runs and is tested.

| Step | Delivers |
|---|---|
| 1 | `obj_store`: connection, migrations, `objectica db init` and `db status`; CI with a database service |
| 2 | Frame sets, frames, solutions, known positions and tracks in the store; `objectica night <folder>` records a night; the calibration store imported |
| 3 | `obj_api` and `objectica serve`: the read-only paths, on the loopback address |
| 4 | The PNG writer and cutouts, with the overlay list |
| 5 | The nights, night and object pages, with blinking; tried on the archive's nights |
| 6 | Login, review decisions, the audit trail; reports built from accepted tracks; the report page |
| 7 | Approval, the 2 locks, the live endpoints, status polling, refusal of resends |
| 8 | The settings and data pages; annotation controls |
| 9 | The whole path rehearsed on archive nights against the test endpoint |

The live endpoint is first used only when qualifying nights exist and David
says so.

### As built (step 1, 2026-12-14)

`obj_store` (`src/store/`), `objectica db status` and `db init`, the
`database` section of the observatory file, and a MariaDB service in CI.

- **The connection** (`database.cpp`) is the only code that includes the
  client library's headers. A statement is written with a `?` for each
  value; values are escaped by the client library for utf8mb4, which is
  asked for before connecting, and quoted, or written as NULL. Rows come
  back as text.
- **The tables** are made by numbered steps (`migrations.cpp`). Step 1
  makes `setting` and `audit`. A step's statements can be run again
  without harm, because the server ends a transaction at every statement
  that makes or alters a table, so an interrupted step is run again and
  not undone. Steps are applied under a lock the server keeps by name, so
  2 programs starting together cannot both apply one.
- **Refused and left untouched**: a database whose newest step the program
  does not know (made by a newer Objectica), and one whose record has a
  step missing.
- **The password** (`db_settings.cpp`) is never in the observatory file.
  It comes from `OBJECTICA_DB_PASSWORD`, or from a file the section names,
  which is refused when group or others have any permission on it.
- **`OBJ_WITH_DB`** is on by default. With it off the program builds
  without the client library and `db` says the build has no database
  layer.

Tests. `tests/store_test.cpp` runs its server tests only when
`OBJ_TEST_DB` names a database, and refuses one whose name does not end
in `_test`, since it empties it. CI gave it a `mariadb:11` service
container at first, and now a MariaDB server installed in the job from
Ubuntu's packages, reached through its socket. On this machine it ran against a MariaDB 10.11 instance
started for the purpose in a scratch folder, with its own data folder and
socket and no network port. 75 of 75 tests pass with a database and
without one named, and 74 of 74 in a build with neither the database
layer nor ASSIST.

Fault injection, 28 faults, each alone from a passing baseline
(`evidence/m4/store/`): the first pass caught 25, missed 2 and 1 did not
compile. The 2 misses were gaps in the tests, now closed: a connection
that did not ask for utf8mb4 still returned what it stored (the test now
counts characters in the table), and a gap in the program's own step
numbers was hidden behind another refusal. The second pass caught 27 of
28. The 1 it missed is the request for utf8mb4 removed, which changes
nothing here: with Connector/C 3.3.17 the connection is utf8mb4 without
being asked (**derived:** the test of the connection's character set
passes with the request removed). The request stays, for a client library
whose default is narrower.

Not built in this step: every table but `setting` and `audit`.

### As built (step 2, 2026-12-14)

Migration step 2, `src/store/night_store.cpp`, `objectica night`, and
`src/core/run_program.cpp`.

- **5 tables**: `frame_set`, `frame`, `solution`, `known_position` and
  `track`. `known_position` holds the `KNOWN` table's 43 columns under
  their own names in lower case. Everything hangs on its `frame_set` row
  and goes with it when that is removed.
- **What is recorded is read from files the pipeline already writes.** A
  solved table's primary header is the frame's own header with the plate
  solution and brightness scale added, so 1 file gives the frame's rig,
  night, field, filter and time and the solution's summary. The `KNOWN`
  table gives the rows, and its header the night's summary.
- **`track`** is summed from the rows: how often an object was predicted,
  found and kept, and the mean and scatter (about that mean) of its kept
  residuals along and across the motion.
- **Recording again replaces**, in 1 transaction. A failure leaves the
  earlier record whole.
- **`objectica night <tables>`** records tables as they are, with
  `--known` for the night's `KNOWN` table and `--frames` for where the
  frames are. All must belong to 1 sequence.
- **`objectica night --run <folder>`** solves every frame of a folder and
  measures the known objects first. Each solve is a run of the program
  itself (8 at once unless `--jobs` says otherwise, each held to its share
  of the cores), with what it printed kept beside its table. A frame that
  is refused is recorded with the reason solve gave. Tables and logs go
  under the data folder's `work/<label>/`.
- **`objectica night --list`** shows what is on record.
- **`objectica night --check`** compares every recorded file with the
  file on disk, a table or `KNOWN` table by SHA-256 and a frame by its
  size, and names each that is gone, changed, or recorded with no
  checksum. This is what the recorded checksums are for (section 4.1).
- **`objectica night --forget <label>`** removes a night's record and
  everything that hangs on it. The files are not touched.

Measured on real frames (derived from 2 runs on 2026-12-14, against the
throwaway database): recording a night of 16 solved tables and a `KNOWN`
table of 144 rows took 0.34 s. `night --run` on 4 frames of 61 megapixels
solved 3, recorded the fourth as refused for doubled stars, measured 3
known objects and recorded all of it in 11.0 s.

Differences from sections 4 and 12:

- **A frame is named by path, size and time of last change, not by
  SHA-256.** A night's frames are about 9 GB on a network share, and they
  are never rewritten. Tables and the `KNOWN` file, which are small and are
  rewritten, carry their SHA-256.
- **The calibration store is not imported yet.** It stays in its JSON
  file; the import is a step of its own (2a) and nothing in steps 3 to 5
  needs it.
- **`night --run` solves the frames as they are.** It does not calibrate
  them first. Whether a frame had masters applied by Objectica is
  recorded.
- The settings hash of section 4.2 is not recorded yet.

Tests: `tests/night_store_test.cpp` (reading, always; recording, with
`OBJ_TEST_DB`), `tests/run_program_test.cpp`, and the workflow test, which
with `OBJ_TEST_DB` records its solved table and runs `night --run` on a
folder holding its frame. The 3 tests that use the database hold a lock so
they never run together.

Fault injection (`evidence/m4/night/`): the first pass, of 28 faults,
caught 21, missed 6 and 1 did not compile. 5 of the 6 misses were checks
that lived in the command where no test reached them. They moved into the
library with tests of their own (`require_current`, `one_sequence`), the
recorded checksums gained a reader (`night --check`), recording now says
how many frames it found on disk, and a test holds recorded numbers to
every digit. The sixth, a failed solve whose table is still taken, cannot
be told apart: the table is removed before each solve, and a solve that
fails writes none. The second pass, of 33 faults, caught 29; 2 of the
rest were the command no longer calling those library checks, and 1 did
not compile. The workflow test now meets tables not yet made and tables
of 2 nights, and a rerun of those 3 caught all 3
(`fault_injection_rerun.txt`). Of 33 faults 32 are caught.

### As built (step 3, 2026-12-14)

`obj_api` (`src/api/`) and `objectica serve`. Read-only: every path is a
GET and nothing changes the database, so there is no login yet.

- **Paths**: `/api/health`, `/api/nights`, `/api/nights/<id>` (the
  night's frames with their solutions, and its objects) and
  `/api/tracks/<id>` (an object's row in every frame). The rest of
  section 5's paths come with the steps that need them.
- **JSON**: a column the database holds as a number is a number, a NULL
  is null, everything else a string. A packed designation made of digits
  stays a string.
- **Who can reach it**: the server binds only a loopback address and
  refuses any other. A request whose `Host` header is not this machine's
  loopback name with the server's port is refused with 403, which stops a
  page in a local browser from being steered at the server through a name
  that points at 127.0.0.1. No header that would let another site read an
  answer is sent, and answers are marked not to be kept.
- **A second server on the same port fails to start.** The vendored
  library's default would have let 2 programs listen on 1 port; a test
  found it.
- **The default port is 8765** (`--port`). 8642, first thought of, is in
  use on the author's machine.
- **A connection for each request**: a MariaDB connection is not shared
  between the server's threads.

Tried on a real night (16 frames, 9 objects, 144 rows) through `curl`:
each path answered, an unknown id and an unknown path gave 404, and a
request under another host name gave 403.

Tests: `tests/api_test.cpp` starts the server inside the test on a port
the system picks. Without a database it tests who may ask, the 503 of a
database that cannot be opened, the 404s and the headers; with
`OBJ_TEST_DB` the JSON made from recorded nights, directly and through
the server.

Fault injection (`evidence/m4/serve/`): of 21 faults, 20 are caught (18
in the first pass, and 2 that had not compiled once rewritten). The 1 not
caught, an id of any length accepted, changes nothing: an id too long to
hold becomes the largest whole number, which is on no record, and the
answer is 404 either way.

### As built (step 4, 2026-12-14)

The PNG writer (`src/frame/png_file.cpp`), the cutout
(`src/api/cutout.cpp`), and 2 paths of the server
(`src/api/frame_pictures.cpp`):

- `/api/frames/<id>/cutout?ra=&dec=&size=&stretch=` gives a picture of
  the frame around a place on the sky, as PNG.
- `/api/frames/<id>/overlay?ra=&dec=&size=` gives what is in that
  picture, each with its position in picture pixels: a known object's
  predicted place and its measured one, the sources on a reference star
  with their G, and the frame's other sources.

A request names a frame by its id and never a file; the frame's file and
its solved table are found through the database.

- **A picture pixel** is 1 cell of a color mosaic, shown as the mean of
  its 2 green pixels, or 1 pixel of a frame with no mosaic.
- **Every picture is turned north up and east left**, by whichever of the
  8 quarter turns and mirrors comes nearest, chosen from the plate
  solution. Nothing is resampled. This is a change from section 7, which
  cut frames as stored and listed rotation as an open question. The first
  real night tried answered it: the mount changed sides partway through,
  the later frames are stored half a turn from the earlier ones, and cut
  as stored the stars would not have lined up. Turned, the same 3 stars
  fall on the same picture pixels, within 1, in the first, middle and
  last frame of that night, and the asteroid crosses the picture between
  them (**observed**, `evidence/m4/pictures/flip_2026-12-14.txt`). A
  camera mounted at an odd angle still shows up to 45 degrees off, and a
  small rotation between frames is not taken out.
- **Brightness** comes from the picture itself, not from the frame's
  background mesh as section 7 had it: the sky is the picture's median
  and the noise 1.4826 times the median distance from it. Black is 2
  noise units below the sky and white `stretch` units above (12 unless
  asked). It needs only the rows the picture covers.
- **Only the rows needed are read**, so a picture of a 61-megapixel frame
  on a network share took 0.04 s to make. Made once, it is kept as a file
  under the data folder's `work/cutouts/` and given again from there in
  0.001 s (**observed**, same file). The kept file's name holds the
  frame's id, the start of its table's checksum, the place, the size and
  the stretch, so a picture cut by an older solution is never given for a
  newer one.
- **PNG**: 8-bit gray, 1 IDAT chunk, filter type 0, written here on zlib.
  The specification is saved as `evidence/m4/png/png-3.html`.

Tests: `tests/png_file_test.cpp` reads the bytes back with a reader
written apart from the writer, with its own CRC; a written file was also
read by Python's image library with every pixel as given.
`tests/cutout_test.cpp` holds the turn, the geometry and the stretch to
frames in memory whose pixels follow a rule. `tests/api_test.cpp` asks
the 2 paths of a small invented frame and table on disk.

Fault injection (`evidence/m4/pictures/`): of 31 faults the first pass
caught 26. The 5 it missed were all in the 2 server paths, where the
tests asked too little: a place just off the frame's edge, another
frame's object that would fall inside the picture, a color mosaic's
scale, and the wording of 2 refusals. With tests for those, a rerun
caught all 5, so all 31 are caught.

### As built (step 5, 2026-12-14)

The review pages (`web/`: `index.html`, `app.css`, `app.js`), given out by
the server from 1 folder: the installed copy, or the source tree's, or
`serve --pages <folder>`.

- **3 views in 1 document**, chosen by the address after `#`: the nights
  on record; a night, with its figures, its objects brightest predicted
  first, and its frames with why any was not solved; and an object on a
  night.
- **The object's page** blinks its frames. With "Stars stay still" every
  picture is cut around the middle of the object's predicted path, wide
  enough for the whole path; with "Object stays still" each is cut around
  that frame's predicted place. The predicted place is marked with a
  circle and the measured one with a cross; reference stars (squares) and
  other sources (diamonds) can be switched on. Each kind has its own
  shape as well as its own color. Beside the viewer: the residuals along
  and across the motion plotted by frame, and the table of positions. The
  slider, the plot's line and the table's highlighted row follow the
  frame shown.
- **Controls**: play and pause, step, frames a second, zoom (whole
  multiples, pixels kept sharp), brightness, contrast and inversion (done
  in the browser, so the pictures are not fetched again). The space bar
  and the arrow keys work when no control has the focus.
- **No build step and nothing from elsewhere**: no framework, no font, no
  script or style from another site.
- **What a page may do is limited by a header**, `Content-Security-Policy`:
  scripts, styles and pictures from this server only, no script written
  into a page, no framing. The script puts everything on the page as
  text, never as markup, since names of objects and files come from files
  on disk.
- **Nothing on the pages changes anything** yet. Accepting and rejecting
  positions comes with the login in step 6; annotation beyond the 4 kinds
  of mark, and the settings and data pages, in step 8.

Tried on the M104 night of 2026-04-07 in headless Chrome: each view's
finished document was read back and its picture looked at, and the
browser reported no error and no refusal under the policy. David then
tried the pages on several objects of those nights (2026-12-14): the zoom
suits, and nothing was awkward or missing. A detected object is very hard
to tell from the background by eye in these frames, which he expects is
how it is for deep-sky exposures of faint objects; sequences taken for
the purpose will show more. `web/CHECKLIST.md` lists what to try after a
change.

Tests: `tests/api_test.cpp` holds the server to giving out the folder's
files with their kinds and the policy header, nothing outside the folder
by any of 5 ways of asking, and to refusing a folder with no index; and
holds the repository's own pages to naming their script and style sheet
and writing nothing into the page that the policy forbids. CI also checks
that the script parses, where Node is installed. No fault injection was
run for this step: the pages have no automatic test of their behavior to
inject against, and the server's part is 1 call into the vendored
library.

### As built (step 6a, 2026-12-15)

Step 6 is built in 2 parts. This is the first: the login and the review
decisions. Reports built from what was accepted, and the report page, are
6b.

- **Password hashing written here**, in keeping with decision 3 of
  section 11's spirit: HMAC-SHA-256 and PBKDF2 on the project's own
  SHA-256 (`src/core/pbkdf2.cpp`), held to the test vectors of RFC 4231
  and RFC 7914. The vectors in the test were copied from the saved RFCs
  by a script, and `evidence/m4/auth/scripts/check_vectors.py` checks
  each against the saved text and against Python's hashlib (6 HMAC cases
  and 2 PBKDF2 vectors, 0 faults).
- **A password is stored as a derived key**: PBKDF2-HMAC-SHA-256, a
  random 16-byte salt, and 600000 iterations, the count OWASP's guidance
  gives for this function (saved under `evidence/m4/auth/`). Deriving it
  takes 0.54 s on the machine this was written on (**observed**,
  `evidence/m4/auth/timing_600000.txt`), and the same key as Python's
  hashlib comes out. Checking takes as long for a name that is unknown
  as for one that is known.
- **Sessions**: a login gives a token of 32 random bytes; the database
  holds only its SHA-256. A session ends when closed, unused for 12
  hours, or 7 days old.
- **`objectica user add | password | remove | list`**. At a terminal the
  password is asked for twice, unseen; otherwise 1 line is read from
  standard input.
- **Migration step 3**: `user`, `session` and `review`.
- **Decisions**: about a track or about 1 position, "accept", "reject"
  or "clear". Each is a new row with who and when; the latest stands and
  the earlier ones are its history. Each writes a row of the audit trail,
  as do logins, refused logins and logouts.
- **A decision belongs to the measurement it was made about.** Recording
  a night again makes new measurements, so `objectica night` refuses a
  night with decisions on record unless given `--discard-reviews`.
- **Server paths**: `POST /api/login`, `/api/logout`, `/api/review`, and
  `GET /api/session`. Tracks and positions in the JSON now carry the
  decision in force, who made it and their note.
- **What guards a change** (decision 5: reading needs no login on the
  loopback address, changing does). A POST must carry the header
  `X-Objectica-Request`, which a page of another site cannot add without
  this server's leave; its `Origin`, if it has one, must be this server's
  own address; its body must be JSON of at most 64 kB. The session cookie
  is `HttpOnly` and `SameSite=Strict`. It is not `Secure`, since the
  server speaks plain HTTP on the loopback address only.
- **The pages**: a sign-in form in the header; on an object's page a
  panel to accept or reject its night with a note, and buttons on each
  position's row. Signed in, `a` accepts and `x` rejects the position
  shown. A decision is sent at once and the row updated in place, so the
  pictures are not fetched again.

Tried by David in a browser on 2026-12-15: he signed in and reached the
accept and reject controls. 2 faults showed, both mended. A decision
appearing in a row's cell widened it and slid the found or not found
column out of sight, in the narrow column the table then sat in; the
table now has the page's full width and the decision is its last column,
of a set width. And the panel's buttons said only "Accept" and "Reject",
which did not say whether a frame or the night was meant; they now say
"the night", with a line on what the rows' buttons do.

**What a decision will mean (David, 2026-12-15).** A report draws only
from nights that were accepted. Within an accepted night, a position that
was rejected is left out; a position with no decision of its own goes in,
subject to the report's existing rules. Accepting the night does not mark
each position, and need not: the 2 are separate records. This is what
step 6b builds.

Not done in 6a: the stale check of section 5 ("refuses when the record it
acts on has changed since the page was loaded"). A decision names its
track or position by id, and recording the night again gives new ids, so
a decision made on a stale page is answered 404 and cannot land on a new
measurement; nothing finer is built.

Tests: `tests/pbkdf2_test.cpp`, `tests/accounts_test.cpp` (passwords
always; users, sessions, decisions and the audit trail with
`OBJ_TEST_DB`), and `tests/api_test.cpp` for the server paths with each
refusal. The workflow test adds, lists and removes a user.

Fault injection (`evidence/m4/review/`): all 35 faults are caught. The
first pass caught 33; the other 2 (an unknown user logging in, and a
change accepted from another origin) had not compiled, and were caught
once rewritten.

### As built (step 6b, 2026-12-15)

Reports built from what was accepted, and the pages for them.

- **`make_report`** (`src/report/report_builder.cpp`) does in 1 call
  what `objectica report` does in steps: choose the positions, build the
  ADES file, write it as XML and PSV, read the PSV back and require the
  same report, check the schema, check the MPC's other rules and, for a
  code application, the application's. A report is valid only when the
  schema was checked and no error was found; with no schema at hand it is
  "not checked", never valid. The command still has its own copy of
  these steps; folding it onto this function is left for later.
- **What goes in** (`src/api/report_store.cpp`), by the decision recorded
  under step 6a: only objects whose night is accepted, less any position
  that was rejected, then the report's own rules. The positions are read
  again from each night's `KNOWN` table and not from the database's copy
  of its rows, so the result is what `objectica report` would make of
  that table. The file's SHA-256 is compared with the recorded one first;
  a table that changed, or is gone, is refused.
- **Migration step 4**: `report` and `report_position`. A report is
  written to `<data dir>/work/reports/report_<start of the PSV's
  SHA-256>.xml` and `.psv` whether or not it is valid, and recorded with
  its state, what the checks found, both files' checksums, who built it
  and when. An approval (step 7) will name a report by those checksums.
- **A report outlives its night.** Each of its positions keeps the
  object, frame and time as words; the link to the measured row goes
  empty when the night is recorded again. `objectica night` refuses that
  while a report leads back to the night's rows, as it does for
  decisions, unless given `--discard-reviews`.
- **Server paths**: `POST /api/reports` (signed in; `application` and
  `nights` optional), `GET /api/reports`, `GET /api/reports/<id>`. What
  cannot be met as things stand (nothing accepted, a changed table, an
  observatory file that does not describe the rig) is answered 409 with
  the reason.
- **Pages**: a Reports list with a button to build one, and a report's
  page: its state, each layer of checking, what was left out, where a
  code application stands object by object, its positions and whether
  each still leads back to a row, and the text as PSV with its SHA-256.
  The text shown is the file's only while the file is still the one
  recorded.

Tried on the M104 night of 2026-04-07 (**observed**,
`evidence/m4/reports/trial_2026-12-15.txt`): with 4 objects' nights
accepted and 1 position rejected, the report came out valid, 20 positions
of 4 objects with the rejected one left out, and the IAU's own validator
passed the written XML. The same as a code application was not valid, as
it should not be for main-belt objects on 1 night.

Not done: choosing which nights go into a report from the page (the page
builds from every night; the path takes a list), and removing a report.

Tests: `tests/report_builder_test.cpp` (no database needed) and
`tests/api_test.cpp`, which builds reports from an invented `KNOWN` table
on disk through the server.

Fault injection (`evidence/m4/reports/`): all 24 faults are caught. The
first pass caught 20, missed 3 and 1 did not compile. The misses were
gaps in the tests: nothing counted a schema refusal or told a warning
from an error on its own, no track had 2 decisions so that the latest
could be told from the first, and the list was never read with 2 reports
in it.

### As built (step 7a, 2026-12-15)

Step 7 is built in 2 parts. This is the first: approving a report and
sending it to the MPC's test endpoint from the pages. The live endpoints
and their 2 locks, status polling and the refusal of resends are 7b.

- **An approval** (migration step 5, `src/api/submission_store.cpp`) is a
  record made by a signed-in person for 1 report and 1 endpoint, naming
  the report by the SHA-256 of the text that will be sent, the PSV file.
  Approving sends nothing.
- **Sending** needs an approval whose checksum is that of the file as it
  is on disk at that moment. The file is read once: the bytes checked
  against the approval are the bytes sent.
- **Checked again at each step**, since things change between building,
  approving and sending. A report may be approved or sent only while it
  is valid, its file is the file recorded, every position still leads
  back to a measured row, none has been rejected since, and the night of
  each is still accepted. A night whose acceptance was taken back does
  not count as accepted.
- **Recorded whatever comes back**: where it went, the checksum sent, the
  HTTP status, the answer as it came, the MPC's submission ID when the
  answer holds one, and who sent it. An answer that is not 200, or none
  at all, is recorded as not received. Each approval and each sending is
  in the audit trail.
- **The contact address** the MPC's form requires comes from
  `OBJECTICA_MPC_CONTACT` or the observatory file, is sent, and is
  written to no table. With none set, nothing is sent.
- **Only the test endpoint.** Asking for "live", to approve or to send,
  is refused. The live addresses are still not in the program.
- **Server paths**: `POST /api/reports/<id>/approve` and
  `POST /api/reports/<id>/submit`; a report's JSON carries its approvals,
  its submissions and the reason, if any, it may not be sent now. What
  may not be done as things stand is answered 409 with the reason.
- **The report's page** shows what stands in the way, or the next step
  (approve, then send), and tables of approvals and submissions.

How the tests are kept from the MPC. The request leaves through an
`Http` doorway the caller supplies. `serve` gives the real one; the tests
give one that writes the form down and reaches no network. A fault
injected into the code under test therefore cannot make a test post to
the MPC, whatever address the faulty code asks for.

Not posted anywhere real: no request of this step went to the MPC. A
stand-in receiver on the loopback address answered the trials.

Tests: `tests/api_test.cpp` approves and sends through the stand-in
doorway and tries each refusal, checking after each that nothing left.

Fault injection (`evidence/m4/sending/`): all 23 faults are caught. The
first pass caught 21 and missed 1, and 1 was not applied because the text
it was to change had been mistyped. The miss was an approval of other
bytes counting: the test only ever changed the file, which an earlier
check catches first, so a case was added in which the record agrees with
the changed file and the approval still does not. The fault that was not
applied, a night with no decision on record counting as accepted, was
then missed too, and has a test now.

### As built (step 7b, 2026-12-15)

The second part of step 7: the MPC's live endpoint, behind the 2 locks of
section 8.2. David's instruction for this step (2026-12-15) was that the
live address is never used in a test or a trial, and it was not: no
request of this step went to the MPC, live or test.

- **The live addresses** (`submit_xml`, `submit_psv`; saved page
  `evidence/mpc/docs__mpc-ops-docs_observations_command-line-submissions.html`) are in 1
  function, `submit_live` in `src/report/submit.cpp`. It is handed a
  permit (whether live submission is enabled, and the SHA-256 that was
  approved), computes the SHA-256 of the text it is asked to send itself,
  and sends nothing unless the permit is enabled and the 2 checksums
  agree. A caller cannot open either lock by saying it is open.
- **Lock 1** is the setting `mpc.live_enabled` in the `setting` table
  (`src/store/settings.cpp`), absent and so off when installed. A
  signed-in person changes it on the Reports page; each change is in the
  audit trail with who made it. It is read from the database at the
  moment of approving and again at the moment of sending.
- **Lock 2** is an approval for "live", separate from an approval for
  "test". It is given only when lock 1 is open, the MPC's test endpoint
  has received this same text (by its SHA-256), and the report has not
  already been received by the live endpoint. An approval for the test
  endpoint does not serve for live.
- **Resends refused.** A report is not approved or sent live while any of
  its positions (the same object at the same UTC) is in a report the live
  endpoint received, whether that is the same report or another. A live
  sending that was not received (no answer, or an answer that is not a
  success) does not block another try.
- **Status** (migration step 6, `submission_status`). `POST
  /api/submissions/<id>/status` asks the MPC's submission status
  interface about 1 live submission that was received and has an MPC
  submission ID, by GET with a JSON body as the saved page describes, and
  records the answer (HTTP status, `accepted`, the pipeline entry time,
  fault events, the text as it came) and who asked. The saved page states
  no limit on how often it may be asked; Objectica's own limit is once in
  60 seconds a submission. Status is asked when a person asks, from the
  report's page; nothing polls on a timer until the daemon of milestone 7.
- **Rehearsing without the MPC.** `mpc.submit_live_root` and
  `mpc.submission_status_url` in the observatory file name stand-ins, as
  `mpc.submit_test_root` does for the test endpoint. An installation
  whose test address is a stand-in while the live or status address is
  not is refused at sending and at asking: a half-made rehearsal would
  otherwise reach the MPC. `serve` says at start when stand-ins are set.
- **Server paths**: `GET /api/settings`, `POST /api/settings`,
  `POST /api/submissions/<id>/status`; approve and submit accept "live".
  All 3 POSTs go through `post_allowed` and need a session.
- **The pages**: the Reports page shows whether live submission is on,
  with the switch for a signed-in person. A report's page offers the live
  approval only after the test endpoint has the report, and the live
  send button works only after ticking a box that names the report. Each
  live submission has an "Ask the MPC" button and the answers on record.

How the tests are kept from the MPC, beyond step 7a's doorway: the tests
of `submit_live` (`tests/submit_test.cpp`) and of the server
(`tests/api_test.cpp`) give a doorway that writes requests down and
reaches no network, and the workflow test never asks for "live".

Fault injection (`evidence/m4/live/`): all 23 faults are caught, each
alone and through the recording doorway. The first pass caught 21. The 2
it missed were a live sending that was not received standing in the way
of another try, and the page being told the test endpoint has a report
when it has not; each has a test now, and the second pass caught both.

Where it differs from sections 8.2 to 8.4:

- Section 8.3's refusal of a position already sent is of the whole
  report holding it; the page does not offer to send the rest.
- Section 8.4 says status is asked at intervals. It is asked on demand.
- An application report that fails the application's rules is not valid,
  so it is refused as any invalid report is; there is no "not an
  application" override on the page.

### As built (step 8, 2026-12-15)

The settings and data page, and the annotation controls.

- **The data page** (`src/api/data_page.cpp`, requirement R-608).
  `GET /api/data` lists every outside data set with each file's state,
  size and date, read from the data folder alone, and how the last fetch
  stands. `POST /api/data/<set>/size` asks the servers what a fetch would
  bring, and `POST /api/data/<set>/fetch` starts it. Both need a session,
  since both reach outside; the page asks for the size first and fetches
  only when that is confirmed. The registry, the checks before a file is
  replaced and the record of each fetch are `obj_data`'s, unchanged.
- **1 fetch at a time**, on a thread beside the server (`Data_fetcher`).
  A second is answered 409 while one runs. The page asks again each
  second and shows the file, the percentage and the bytes. The start and
  the end of a fetch are in the audit trail with who asked.
- **A download can be stopped.** `download_file` takes a function it asks
  now and then whether to give up (`Fetch_options::stop`). A server that
  stops ends a running fetch instead of waiting for it (the test allows
  20 seconds and it takes about 1); what arrived stays, and
  fetching again continues it. Before this a server could not have
  stopped during a download of JPL's files.
- **A contact address** is in no answer. The size answer says only
  whether one would be sent to that server.
- **Settings.** `GET /api/settings` now also lists the outside services:
  the Gaia query service, the MPC's orbits API, whether each contact
  address is set, and whether reports go to the MPC or a stand-in. The
  page shows them with the lock on live submission.
- **Annotation** (R-405, R-406, R-408 in part), on the object page:
  labels can be switched off, or extended with the predicted V and the
  motion; other known objects fainter than a chosen V are left unmarked;
  the label of another object of the night opens its page; and "Save
  this view" writes the picture as shown, with its marks, to a PNG file.
  The marks were already switchable by kind (step 5).

Where it differs from sections 5 and 6:

- **The services' switches are shown, not changed, on the page.**
  Section 6 has each outside service "with its switch". `catalog.online`
  and `mpc.online` stay in the observatory file, because the command
  line programs read them there and a second place to set them would let
  the 2 disagree. The page says where each is changed. Only the lock on
  live submission, which the server alone reads, is a switch.
- `PUT /settings/{name}` is `POST /api/settings` with the name in the
  body, as built in step 7b.
- The star catalog is not a data set on the page. GRAPPA3E is fetched
  and unpacked by `objectica catalog --grappa-fetch`, 30 GB in 10
  archives, and is not in the registry.
- R-405's uncertainty of the prediction is not in a label: the orbit
  file gives none and the API's is not used yet. R-407's offer to
  measure an object from its label is not built; the label opens the
  object's page. R-408's annotated image from the command line is not
  built; the export is from the browser only.

Tests: `tests/api_test.cpp` (`test_data_page`) lists, asks sizes and
fetches through `file://` addresses of invented files, with a stand-in
for a slow server on the loopback address for the fetch that is running;
`tests/download_test.cpp` stops a download and continues it. Nothing
leaves the machine.

Fault injection (`evidence/m4/datapage/`): all 15 faults are caught. The
first pass caught 14. The miss was the page not being told that a
contact address would be sent, which no test could show without asking
JPL's server; the entry is now made by a function that asks nothing and
is tested with an invented address.

Not tried by me: anything on these pages that needs a signed-in person
in a browser (the fetch buttons, the progress line, saving a view). The
paths behind the buttons are tested; the buttons are on the checklist.

### Step 9, rehearsed against a stand-in (2026-12-15)

The whole path was run on 2 archive nights with nothing able to reach
the MPC. Step 9 as section 12 has it ends with a post to the MPC's test
endpoint; that part was left out on David's word and is still owed.

How it was kept from the MPC. Everything ran in a network namespace
holding only the loopback interface, where an outside name does not
resolve (**observed**: `curl` to the MPC's address from inside answered
"Could not resolve host"). All 3 MPC addresses in the observatory file
named a stand-in on port 8798 that wrote down what it received. The
contact address was an invented one.

**Observed** (`evidence/m4/rehearsal/`):

| Stage | Outcome |
|---|---|
| `night --run`, M104, 2026-04-07 | 56 of 56 frames solved, 9 objects, 114 seconds |
| `night --run`, M104, 2026-04-08 | 55 of 55 frames solved, 6 objects, 82 seconds |
| Review | 12 object-nights of 3 or more kept positions accepted, 1 position rejected, 3 object-nights left undecided |
| Pictures | a PNG and its marks for each of the 12 |
| Report | valid: 7 objects, 60 positions, 0 errors, 0 warnings; 5 positions for each object each night; the rejected position not in it |
| IAU validator on the XML written | "submit is OK" |
| Sending before approval, and live with lock 1 off | refused |
| Test approval and sending | received by the stand-in |
| Live with only the test approval | refused |
| Lock 1 on, live approval, live sending | received by the stand-in |
| The same report live again, and a second report of the same positions | refused |
| Status of the live submission; asked again at once; asked of the test submission | answered; refused; refused |
| The same nights as a code application | not valid, 11 errors; approval refused |
| `night --check` afterward | 111 tables, 2 KNOWN tables and 111 frames as recorded |

The stand-in received 3 posts and 1 status request, and the `source`
field of each post has the SHA-256 the approvals name
(`935ce70a...`). The invented contact address is in the form sent and
nowhere in the database (0 matches in a dump). The audit trail holds
each action once, 28 rows in all.

The decisions were made by a rule, not by a person looking: every
object-night with 3 or more kept positions was accepted, and of the
first the kept position farthest from prediction along the motion was
rejected. It rehearses the path, not the judgment.

**Found by the rehearsal, and mended.** What a rehearsal against a
stand-in left on record counted afterward as if it had been the MPC's.
In the database of real work, with the stand-in settings then taken
away, that would have done 3 wrong things:

1. Positions sent "live" to a stand-in would have been refused as
   already sent to the MPC.
2. A test sending to a stand-in would have met lock 2's condition that
   the MPC's test endpoint has the text.
3. An approval for "live" given during the rehearsal would have served
   for a live sending to the MPC, with no new approval. The rehearsal
   itself showed the first 2; the third was found by the test written
   for the mending, which sent to the MPC's live address (through the
   recording doorway) on the strength of the rehearsal's approval.

The mending: a record counts only for the address it was made for.

- An approval now names the address it was given for (migration step 7,
  `approval.url`), and serves only for a sending to that address. One
  given before step 7 names none and must be given again.
- Whether the test endpoint has the text, and whether a position was
  already received live, are asked only of sendings that went where a
  sending would go now (`Send_roots`).
- At the moment of a live sending the test endpoint's receipt is asked
  for again, not only when the approval was given.
- The report's page marks an approval or a sending made against a
  stand-in as such, and says which approvals count now.

A rehearsal and real work can therefore share a database without either
opening or closing anything for the other. The 2 nights of this
rehearsal were still kept in a database of their own.

Tests: `tests/api_test.cpp` first takes a report all the way to "live"
against stand-ins and then, on the same records with the stand-ins taken
away, requires every step again. Fault injection
(`evidence/m4/rehearsal/`): all 9 faults in the mending are caught.

What it does not show: what the MPC makes of a report built by the
pages. The stand-in takes anything.

### As built (reaching the pages from the LAN, 2026-12-18)

- **`objectica serve --bind <address>`** takes any address. Beyond a
  loopback one it speaks HTTPS, and a build without TLS
  (`-DOBJ_WITH_TLS=OFF`) refuses it. `--tls` asks for HTTPS on the
  loopback too, and `--tls-cert` with `--tls-key` names a pair of one's
  own.
- **The certificate** (`src/api/tls.cpp`): an EC P-256 key and a
  self-signed X.509 v3 certificate for a TLS server only, valid 825 days,
  made under the data folder's `tls/` the first time and kept after. The
  key file is made with mode 0600 and never replaced. Its names are this
  machine's host name, the same with `.local`, every interface's address
  (for `0.0.0.0` or `::`), any `--name`, and the loopback names. When a
  kept certificate lacks a name now in use, `serve` says which. It prints
  the certificate's SHA-256 fingerprint to compare with the browser's.
- **Who may read.** From an address that is not this machine's loopback,
  only the page itself, its style sheet and script, the icon, who is
  signed in, and signing in are answered without a session; everything
  else is 401. The page then says to sign in, and shows the view once
  signed in.
- **Names.** The Host header may be a loopback name or 1 of the names
  above; any other is 403, as before. A POST's Origin must use the
  scheme the server speaks. The session cookie is marked Secure over
  HTTPS.
- **The server** makes its listening object at `bind()`, plain or HTTPS,
  so the routes are set there and no longer in the constructor.

Tests: `tests/api_test.cpp` checks the rules as functions, makes a
certificate and checks its fingerprint against Objectica's own SHA-256 of
its bytes, and that a client trusting it accepts it for 127.0.0.1. It
then binds this machine's own LAN address for a moment and asks it from
this machine, so that the server sees a client that is not the loopback:
the page and signing in answer, every other path is 401 until signed in
and again after signing out, a wrong Host is 403 and the cookie is
Secure. On a machine with no address but the loopback that part says it
is skipped. Tried by hand: `serve --bind 0.0.0.0` on the viewing
database answered `/` and `/api/session` with 200 and `/api/nights` with
401 from both LAN addresses, 200 from the loopback, 403 under another
Host, nothing over plain HTTP, and OpenSSL's own tool read the same
fingerprint `serve` printed. Headless Chrome on a LAN address showed
"Sign in to continue" and no console errors.

Fault injection (`evidence/m4/lan/`): all 18 faults are caught, 1 of
them after it was rewritten to compile.

Not done: logins are not slowed after repeated failures beyond the half
second each PBKDF2 check takes (600000 iterations); each is in the audit
trail.

## 13. Open questions

- A corrected position must be sent again, which the refusal of resends
  now prevents. How the MPC wants a correction sent has not been read
  from a saved source, and nothing for it is built.

- Whether the MPC's test endpoint checks a report's content at all. It has
  returned a receipt and nothing more (**observed**, 2026-12-14).
- What the status interface allows by way of polling; to be read from the
  saved page at step 7.
- Whether whole-pixel registration is good enough for blinking on real
  nights. A mount's change of sides is handled (step 4); a small rotation
  between frames is not, and has not been measured.
- How much of a 61-megapixel frame a full-frame view should show and at
  what scale; cutouts come first.
- Which header time is the true middle of an exposure. It does not block
  this milestone and has to be settled before a live submission.
