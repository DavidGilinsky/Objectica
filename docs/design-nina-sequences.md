<!--
  Author:        David Gilinsky
  File:          docs/design-nina-sequences.md
  Purpose:       Design for review: how Objectica turns a night's plan into
                 a sequence that N.I.N.A. loads and runs, first for the
                 observatory code application and later for general
                 searches, with what N.I.N.A. offers, the decisions made
                 and still to make, and the order of building.
  Created:       2026-12-18
  Last Modified: 2026-12-19
  Version:       0.7 (draft; decisions made, steps 1 to 3 built, first night run)
  License:       GPL-3.0-or-later
-->

# Design: nightly sequences for N.I.N.A.

Draft for review, as of 2026-12-18. It covers requirement R-809 (write the
plan in a form a capture program can load) for the capture program the
site uses, N.I.N.A., and through it R-506 (support the observatory code
application). Section 8 lists the decisions, section 9 the order of
building, and section 11 what is built.

Sources, all saved under `evidence/m5/nina/` with a SHA-256 ledger in
each folder:

- `observatory/`: the 9 sequences saved on the observatory computer before
  2026-12-18, the template saved for this design on 2026-12-18 (twice:
  before and after its "Loop until time" was added), N.I.N.A.'s settings
  file for version 3.2.0.9001, and the installed Advanced API plugin's
  program file. All were copied from the share that holds N.I.N.A.'s
  folder.
- `source/`: 14 files of N.I.N.A.'s own source, from the `release/3.2.x`
  branch of `github.com/isbeorn/nina`, commit named in the ledger (MPL-2.0).
- The folder itself: the Advanced API plugin's README, its REST and
  WebSocket specifications at a fixed commit, its release list, and 3
  pages of the Target Scheduler plugin's documentation.

A statement marked **observed** was read from one of those files; one
marked **derived** is a conclusion and says from what. This document has
not had an independent review.

## 1. What it is for

`objectica targets --date` already lists the numbered near-Earth asteroids
of V 16 to 18 the site can observe on a night, with when each stands
highest, how long it stays above the altitude limit in the dark, its
motion, and the longest exposure that trails it 1 star width. `report
--application` says where each object stands toward a code application
and names those needing a second night. What is missing is the step
between: turning that list into something the telescope runs. Today a
person would build each night's N.I.N.A. sequence by hand, 1 target at a
time, and an asteroid's coordinates are right only near the time they
were computed for.

The code application needs, from the MPC's page on observatory codes as
`src/report/report.hpp` quotes it: at least 10 numbered near-Earth
asteroids, each fainter than magnitude 16, each on 2 nights, "Three to
five observations of each object from each night". That is at least 20
object-nights, so the plan has to be repeatable night after night, and a
sequence written by a program fits that better than one built by hand.

## 2. What N.I.N.A. offers

### 2.1 On the observatory computer (observed)

- N.I.N.A. 3.2.0.9001: the newest version folder of its settings, and the
  version in the names of the November logs.
- The Advanced API plugin, version 2.2.15.1 (its program file). That is
  the version of the specification in hand (2.2.15).
  - Its settings name a local address, a LAN address and an address by
    the computer's name, all on port 1888 under `/v2/api`.
  - Its program file contains the text `http://*:`; **derived** from that
    alone: it listens on every interface. Not confirmed.
  - Neither the specification nor the program file has any
    authentication setting. The specification declares no security
    scheme.
- On 2026-12-18 a request for its version from this machine got no
  answer within 5 seconds (recorded in the `observatory/` ledger). N.I.N.A. may
  not have been running, or a firewall may block the port. Not
  established.

### 2.2 The Advanced API (observed, from its specification)

For sequences it can list the sequences in N.I.N.A.'s folders, load 1 by
name or from JSON sent in the request body, start it (optionally without
validation), stop, skip and reset it, read its state, change 1 value by
its path in the tree, and set "the target of any one of the active target
containers in the sequence" by "The index of the target container to
update". Loading is refused with 400 when "Sequence is already running".

### 2.3 Target Scheduler (observed, from its documentation)

Bulk import is a CSV loaded by hand in its screens. Its own API is "a
preliminary release of a read-only API", off by default and "not
protected in any way". Its database may be written directly, best while
N.I.N.A. is not running. No saved page of it mentions moving objects. It
chooses the order of targets itself from fixed coordinates.

**Derived**: Target Scheduler does not fit asteroids. It would point at
coordinates computed for one time at whatever time it chose, and the
choice of when is the part an asteroid plan most needs to control. The
architecture's plan export (section 10, "a CSV that N.I.N.A.'s Target
Scheduler plugin imports") is replaced by the sequence file of this
design, once David accepts it.

## 3. N.I.N.A.'s sequence format

No specification of the format exists. What it holds follows from the
source (observed unless marked):

- **How it is written.** `SequenceJsonConverter.Serialize` calls
  Newtonsoft.Json with `TypeNameHandling.All` and
  `PreserveReferencesHandling.All`. Every object carries `$type` (its C#
  class and assembly) and `$id`; a second mention of an object is
  `{"$ref": "<id>"}`. Collections are objects with `$type`, `$id` and
  `$values`. 102 classes of the sequencer (a count over the source at that
  commit, recorded in the ledger) choose their fields with
  `[JsonObject(MemberSerialization.OptIn)]` and `[JsonProperty]`, so a
  class's source lists the fields that go into the file.
- **How it is read.** For each entry N.I.N.A. resolves a `$ref` against
  the objects already read, or else creates the class named by `$type`
  and fills in the fields present. A field the file lacks keeps the
  class's default. An entry that cannot be read does not stop the load:
  it becomes an `UnknownSequenceItem`, `UnknownSequenceCondition` or
  `UnknownSequenceTrigger`, and a line in N.I.N.A.'s log.
  **Derived**: a faulty file can load and look whole with a step missing,
  so Objectica must check what it writes (section 5.5), and a person must
  load the first one and look.
- **Order of fields.** The containers and items are read through
  converters that load the whole object first. The smaller objects inside
  them (coordinates, binning, filter) are read by Newtonsoft's default
  reader. **Derived** from Newtonsoft's documented behavior, not tested
  here: that reader expects `$id` and `$type` first in an object, so
  Objectica must keep each object's fields in the template's order.
  nlohmann's `json` sorts keys; its `ordered_json` keeps them.
- **Time sources are shared.** N.I.N.A. does not make a time source when
  it reads one: `SequenceDateTimeProviderCreationConverter.Create` returns
  the first of the factory's own list with that class, 1 object for the
  whole program. So a file may hold each class of time source once, with
  its `$id`, and every later mention must be a `$ref` to it, as N.I.N.A.
  itself writes them. Seen on 2026-12-18 in N.I.N.A. 3.2.0: a file
  holding 1 time source a block loaded the first block and showed
  "Unknown Instruction ... WaitForTime" in the other 18 (screenshot and
  the file under `evidence/m5/nina/trial/`). **Derived**, not read from
  Newtonsoft's source: the reference resolver refuses a second `$id` for
  an object it already holds.
- **Coordinates.** A target's `InputCoordinates` are whole hours, minutes
  and seconds of RA and a sign, degrees, minutes and seconds of Dec,
  epoch J2000 (`InputCoordinates.cs`). On load, `Center` and the other
  instructions marked `Inherited` take their coordinates from the nearest
  target block above them (`AfterParentChanged`, `ItemUtility.
  RetrieveContextCoordinates`), overwriting the copies stored in the
  file. **Derived**: Objectica's astrometric places are in the ICRF,
  which agrees with J2000 to well under an arcsecond, so they go in
  without conversion.
- **Times.** "Wait for time" (`WaitForTime`) and "Loop until time"
  (`TimeCondition`) store hours, minutes, seconds and an offset in
  minutes, and nothing else: no date and no time zone. They are compared
  with `DateTime.Now`, the observatory computer's local clock. A clock
  time before the night's rollover counts as the next morning; for the
  plain time provider the rollover is sunrise
  (`TimeProvider.GetRolloverTime`), so 01:30 after a block ending at
  23:50 means 01:30 the next morning. "Loop until time" also stops before
  an item whose estimated duration would run past the cutoff.
- **Tracking.** The code has a hook for a moving target's tracking rate
  (`SiderealShiftTrackingRate`), but in 3.2 the only kind of target,
  `DeepSkyObject`, returns `Disabled`. N.I.N.A. tracks at the sidereal
  rate, so an asteroid trails through each exposure, which is what
  `exposure_for_trail` plans for.
- **A target block's exposure list.** `ExposureInfoList` on a target
  block is a tally of exposures taken, by filter, shown as a summary. The
  template's holds 203 of 600 s and 308 of 300 s. **Derived**: that is
  the history of IC 342, the target the template was made from, and must
  be emptied in every copy.

The source branch is at 3.2.1.3002 and the observatory runs 3.2.0.9001.
The 2 have not been compared; the classes above are not expected to
differ, and the trial of section 9 is where that is checked.

## 4. The template

David's own sequence, saved in N.I.N.A. as `objectica-template-20261218`,
is the template. Objectica changes only the fields listed in section 5.3
and copies everything else, so the start and end of the night, the
safety limits, focusing, guiding and dithering stay as David set them.
Writing N.I.N.A.'s whole format from nothing is not attempted.

Its shape (observed):

| Part | Holds |
|---|---|
| Start | Cool the camera, unpark |
| Targets | 1 target block (IC 342) |
| ... preparation | Wait for the Sun at -12°, wait for altitude 20°, **wait for time 22:00:00**, filter, autofocus, center, filter, autofocus, start guiding |
| ... imaging | While above 20° and the Sun below -12° and **until 23:00:00**: 300 s exposures, focuser by temperature; triggers to refocus on temperature and on star size, restore guiding, re-center after a 2' drift, dither every exposure |
| ... closure | Filter, stop guiding, park |
| End | An empty parallel set |
| Over the whole | Meridian flip |

1 detail matters for copying (observed): the "Loop until time" holds no
time source of its own; its `SelectedProvider` is a `$ref` to the one
inside the "Wait for time".

Objectica recognizes the parts by what they hold, not by their names:
the target block is the `DeepSkyObjectContainer` in the target area, and
its imaging part is the container holding the `TimeCondition`. The parts
before that are preparation, and the first of them must hold the
`WaitForTime`. The parts after it are closure. A template that has none
or more than 1 target block, no `WaitForTime` before the imaging part, or
no `TimeCondition` in it, is refused with a message naming what is
missing.

The template is per installation. Its path is a setting in the
observatory file (section 7), never in the repository; the tests write
an invented template of the same shape.

## 5. A night's sequence

### 5.1 One file, one block a target

1 file a night. Its target area holds 1 copy of the template's target
block for each target, in time order. N.I.N.A. runs the target area's
items top to bottom (the target area is a plain sequential container
with no limit on its items, observed). Each block:

1. waits for its own start time;
2. images until its end time, or until the altitude or Sun limit ends it
   first;
3. hands over to the next.

A block that ends early leaves the telescope waiting for the next start;
a block that runs late is cut off at its end time, so it cannot eat into
the next window.

**The closure steps go only in the last block** (David's decision,
2026-12-18). Every other block has its closure part removed, so the
telescope is parked once, at the end of the night, and not after each
asteroid.

### 5.2 Choosing the windows (the code application)

The candidates come from `plan_targets` (`src/orbit/planner.cpp`), as
`objectica targets` gives them. The choice, all of it **proposed**:

- **Order of preference.** First the objects with 1 good night in hand
  that need a second (`Application_object::needs_a_night`, from the
  nights recorded in the database), then new objects by how long they
  stay up in the dark.
- **Length of a window.** Enough for the preparation steps (slew, center,
  autofocus, guiding) and 5 exposures of the length `exposure_for_trail`
  gives, with the "Three to five" rule met by any 3 of them. The
  preparation time is a setting, since only the site knows how long its
  autofocus takes; the first trial measures it.
- **Placing them.** Greedily through the dark hours: each object at the
  free stretch nearest its best time where it stays above the altitude
  limit and outside the Moon limit for the whole window. Objects that do
  not fit are listed as left out, with the reason.
- **Count.** As many as fit. With windows of about 30 minutes, 1 an
  object, and 6 or more hours of dark, that is 10 or more objects a night
  (**derived** from those 2 figures; the window length is not yet
  measured).

### 5.3 What changes in each copy

| Field | Set to |
|---|---|
| Block's `Name`, `Target.TargetName` | The object's designation as the MPC writes it |
| `Target.InputCoordinates` | The astrometric place at the window's middle, from the precise stage (ASSIST) when JPL's files are present, else the screening stage with a warning in the plain list |
| Coordinates stored in inherited instructions | The same, for consistency (N.I.N.A. overwrites them on load) |
| `WaitForTime` | The window's start, in the observatory computer's local time |
| `TimeCondition` | The window's end, likewise |
| `TakeExposure.ExposureTime` | The exposure from `exposure_for_trail`, rounded down to a whole second and never longer than the template's |
| `TakeExposure.ExposureCount` | Enough to fill the window; the time condition ends it |
| `ExposureInfoList` | Emptied |
| Root container's `Name` | `objectica-<date>-application` |

Every other field is copied unchanged. The screening stage's largest
error at spans under 100 days is its approximate Earth, 28 arcseconds
seen from 1 au, and on (1241) Dysona 212 days from its orbit's epoch it
was 11 arcseconds off (both from the milestone 3 design, sections on
stage 1 and stage 2). **Derived**: an object closer than 1 au is
displaced more, by the inverse of its distance, and a place off by even a
few arcminutes is still well inside a field of view of a degree or more;
centering by plate solve does the rest.

### 5.4 Copying a block

A copy is the template block with every `$id` inside it given a new
number, unique in the file, and every `$ref` inside it changed to the
copy's own number. A `$ref` from inside the block to an object outside
it is allowed only for the block's link to its parent container, which
is pointed at the target area, and for a time source; any other is
refused, since it would tie 2 copies together. Time sources are the
exception because N.I.N.A. shares them (section 3): after the copies are
made, the first time source of each class in the file stays and every
later one becomes a `$ref` to it. The first draft of this section gave
each copy its own, and N.I.N.A. refused all but the first.

### 5.5 Checks before a file is written

N.I.N.A. accepts a faulty file without complaint (section 3), so
Objectica checks its own:

- every `$id` is unique and every `$ref` names an `$id` that comes
  before it in the file;
- each block, compared field by field with the template's, differs only
  in the fields of section 5.3, and only the last keeps its closure part;
- every object's fields are in the template's order;
- each window's start is before its end, windows do not overlap, and all
  lie in the dark hours;
- the file is read back and gives the same plan.

A file that fails a check is not written.

### 5.6 The plain list

Beside the sequence goes a plain list (R-809): for each block, the
object, its window in UTC and in the observatory's local time, the
coordinates, the exposure and count, its predicted V and motion, and the
reason it was chosen; then the objects left out and why. It is what a
person reads before loading the sequence, and what is entered by hand
if the sequence cannot be used.

## 6. Handing it to N.I.N.A.

**First: a file.** Objectica writes the sequence where N.I.N.A. finds it.
The share already holds N.I.N.A.'s folder (observed: the template saved
on the observatory computer at 11:01 appeared on the share with that
time), so writing into the `objectica` folder inside its `sequences`
folder (decision 5) is enough. Objectica
writes only files whose names begin `objectica-` and never replaces a
file it did not write. A person opens the file in N.I.N.A., looks at it,
and starts it.

**Later, as an option: the Advanced API.** `POST /sequence/load` with the
file as the body would put it in N.I.N.A. directly. The port answers
from this machine, and reaching it without authentication is accepted
(decision 7). What remains to learn is N.I.N.A.'s behavior on a load
while a sequence is running, which the specification answers with 400.

**What Objectica never does here.** It does not start, stop, skip or edit
a running sequence; starting the night stays with a person. It adds no
instruction the template lacks, so it cannot remove or weaken a safety
step. Steering a running night (moving to a fast object's new place
between blocks, re-planning after cloud) would make Objectica the
telescope's controller; it is not in this design.

## 7. Settings

In the observatory file, a new `nina` section:

| Key | What it is |
|---|---|
| `template` | Path to the template sequence |
| `sequence_folder` | Where to write sequences |
| `time_zone` | The observatory computer's time zone, as an IANA name, converted with the system's time zone data |
| `preparation_minutes` | Time allowed before the first exposure of a window |
| `api` | Later: the Advanced API's address, off when absent |

Each night's windows also depend on the observatory computer's clock,
which N.I.N.A. reads for every time step. The windows are tens of minutes
long, so a clock wrong by seconds does not matter here; the timing of the
frames themselves is the existing clock question (the GPS).

## 8. Decisions

Made, 2026-12-18:

1. The sequence is built from a template David saves in N.I.N.A., not
   written from nothing.
2. 1 file a night, with 1 copy of the target block for each target, in
   time order, each with its own time window.
3. The closure steps go only in the last block.

4. **Built now**, before milestone 5. The general search sequences
   (section 10) stay where the architecture puts them.
5. **Sequences go in a folder of their own**, `objectica` under
   N.I.N.A.'s sequence folder, kept apart from the deep sky sequences.
   Its place is the setting `nina.sequence_folder`. The folder was made
   at David's request on 2026-12-18.
6. **Autofocus before each asteroid's run.** Every block keeps the
   template's preparation part, focusing included.
7. **The Advanced API may be reached from this machine without
   authentication.** On 2026-12-18, with N.I.N.A. running, it answered a
   request for its version with `2.2.15.1` (saved in the `observatory/`
   ledger). Loading through it stays the later step of section 9.

Made later, 2026-12-18:

8. **20 minutes before each target's first frame.** Moving the mount and
   the dome, centering and focusing can take as long as 10 minutes
   (David), so each window allows 20 before its first exposure: 20
   minutes between one object's imaging and the next's. It is the
   default of `nina.preparation_minutes`.

## 9. Order of building

1. Reading and writing N.I.N.A.'s JSON with references and field order
   kept, on nlohmann's `ordered_json`. Recognizing the template's parts,
   and refusing a template of the wrong shape. Tested on an invented template.
2. Copying a block and setting its fields (sections 5.3 and 5.4), and
   the checks of section 5.5, each check with a test that a fault makes
   it fail.
3. The windows of section 5.2 and an `objectica nina --date <night>`
   command that writes the sequence and the plain list.
4. **Trial**: David loads the first file in N.I.N.A., checks every block
   against the plain list, and runs it, or a part of it, on a clear
   night. What it shows (the time preparation takes, whether N.I.N.A.
   reads every step) goes into an "As built" section here.
5. Later: loading through the Advanced API.

## 10. The general search sequences

Fields chosen for finding objects not yet known: along the ecliptic,
near opposition, away from the ecliptic, and where neither the site nor
the surveys have looked. The sequence is written the same way (a block a
field, a window a block); only how the fields are chosen differs, and a
field does not move, so its coordinates are fixed.

They are not proposed for now, for 3 reasons:

- Unimaged regions need the site's own coverage map (R-805, milestone 6)
  and the surveys' (R-806, milestone 10).
- Choosing fields by expected yield is R-807, which decision 7 keeps
  last. Whether a choice by geometry alone (distance from the ecliptic,
  from opposition) counts as that scoring is David's to say.
- A search sequence is worth running only when Objectica can find
  objects it was not told about: tracklets in milestone 5, stacking along
  trial motions in milestone 6.

## 11. As built (steps 1 to 3, 2026-12-18)

Built: the `obj_plan` library (`src/plan/nina_sequence.cpp`, the template,
the copies and the checks; `src/plan/night_windows.cpp`, the windows and
the local clock), the observatory file's `nina` section, and the command
`objectica nina`. It is named `nina` rather than `sequence`, since
`objectica sequences` already groups frames.

Where it differs from sections 5 to 7:

- **The objects placed first are named with `--first`**, as `report
  --application` lists those needing a second night. Reading that list
  from the nights recorded in the database is not built.
- **Within each group the object observable for the fewest hours goes
  first**, since it has the fewest places to go. Section 5.2 left the
  direction unstated.
- **A window** is the preparation time (`nina.preparation_minutes`, else
  20 minutes) and 5 frames (`--frames`) of the object's exposure plus 30
  seconds each (`--overhead`), rounded up to a whole minute. A block asks
  for as many frames as the whole window would hold; its end time stops
  it. The 20 minutes are David's figure (decision 8); the 30 seconds are
  a guess until the trial.
- **The exposure** comes from the motion at the object's best time, as
  `objectica targets` gives it. The place written, and the motion shown in
  the plain list, are for the window's middle, from the precise stage
  when JPL's files are present.
- **Whether an object is observable** is checked every 5 minutes through
  a window on two-body places: its altitude, and the Moon when JPL's files
  are present. The Sun's limit is the dark hours themselves.
- **A night begun late** (added 2026-12-18, section 13):
  `--not-before <UTC instant>` lets no window open earlier, and the 5
  minute grid of section 5.2 is then counted from that instant.
  `--label <word>` takes the place of `application` in the file's name
  and the sequence's, so a night can hold a second file.
- **Stars for the field** (added 2026-12-19, section 13): when a
  GRAPPA3E folder is known, from `--grappa` or the observatory file's
  `catalog.grappa3e_dir`, and `catalog.source` is not "gaia", each
  target's screening place at its best time is tested with
  `grappa_missing_archives`: every 1-degree zone file within `--field`
  degrees (1, a little more than the half diagonal of the widest rig in
  use) must be on disk. A target that fails is left out before windows
  are placed, with its declination, the archive not installed and the
  command that fetches it; `--any-catalog` plans it regardless. The plan
  states which folder was tested and how many targets it cost, or that
  nothing was tested and why. Only the files' presence is tested, never
  their contents.
- **A file already there** is replaced only with `--replace`, and only
  when its root's name, in its first 400 bytes, begins `objectica-`.
  Files go through a `.part` file and a rename, so N.I.N.A. never reads
  half of one.

Checked:

- `tests/nina_sequence_test.cpp`: the invented template
  (`tests/nina_fixture.hpp`) read, 12 kinds of template refused, places
  in N.I.N.A.'s fields with their carries, 3 blocks written and read back
  (from the template as it is, and from one whose time instructions carry
  offsets), and 15 kinds of fault in a written file caught by the checks. With
  `OBJ_TEST_NINA_TEMPLATE` naming the site's template it writes 3 blocks
  from it (106227 bytes) that pass the same checks.
- `tests/night_windows_test.cpp`: placing, preferring, avoiding, leaving
  out, refusing bad arguments, and clock times in fixed and seasonal zones
  with `TZ` put back.
- The workflow test runs the command on the invented orbit file and
  template: a window for object 7, the plain list, `--dry-run`, refusing
  to write over a file unasked or over one it did not write.

- Fault injection (`evidence/m5/nina/build/`), each fault alone from a
  passing baseline: 32 of 33 caught. The first pass caught 25; 6 did not
  compile and were rewritten, and 1 miss (a template's offset in minutes
  kept in the copies) now has a test. The 1 left is the check that only
  the last block keeps its closure, which the field-by-field comparison
  already enforces, so no test can see it switched off; it stays as a
  second line.

Measured on the site's own template, orbit file and JPL's files for the
night of 2026-12-18 (`--dry-run`, saved as
`evidence/m5/nina/build/dry_run_2026-12-18.txt`): 25 of 31 targets given
a window across 12.0 dark hours, 4 left out as not observable for a whole
window and 2 for want of room, a sequence of 796386 bytes, in 0.8 second
(observed).

Not done: loading through the Advanced API; the progress of a code
application read from the database; the horizon's obstructions. The
first file has not been loaded in N.I.N.A. (step 4).

## 12. The first trial and the names (2026-12-18)

**The first file, loaded in N.I.N.A. 3.2.0 (David).** The first block
loaded; every other showed its "Wait for time" as an Unknown Instruction.
The cause and the mend are in sections 3 and 5.4. The checks now refuse
a file with 2 time sources of a class, or a reference to one that is not
to the file's first; 7 faults injected into that code are caught
(`evidence/m5/nina/build/fault_injection_time_sources*.txt`). The
checks compare a file with the template and with what the source says of
loading; they do not load it. N.I.N.A. 3.2.0 loaded the mended file
with all 19 targets, each with its Wait for Time and Loop Until Time
and no Unknown step (observed through the Advanced API's
`/sequence/json`, `evidence/m5/nina/trial/nina_loaded_2026-12-18.json`).

**Names** (David's decision, 2026-12-18: use the MPC's convention, and
keep the frames apart in the archive). The ADES description says of
designations that they follow "the formal designation very closely, with
the exception of removing parentheses around numbered minor planets and
eschewing subscripting in provisional designations of minor planets"
(observed, `evidence/mpc/ades_adesmaster.xml`). So:

- A block's name in N.I.N.A., which N.I.N.A. writes into each frame as
  `OBJECT`, is the formal designation: `(433) Eros`, `(9202)`,
  `2024 AB1`. That is what `objectica nina` already wrote.
- nightwatcher-ingest (0.4.0) recognizes those forms and files such a
  frame under `lights/MPC/<identifier>/<rig>/<night>/<filter>`, the
  identifier being the MPC's: `433`, or `2024_AB1`. Before, `(9202)` was
  filed as `lights/9202`, beside the deep sky targets.
- Objectica reads an archive path against the longest root it lies under
  (`read_archive_path`), so with `lights/MPC` listed as a root beside
  `lights`, the rig is still read from the right level.

## 13. The first night (2026-12-18)

David ran the sequence of 19 targets, started late, after the windows of
the first 2 had closed. N.I.N.A. finished those 2 blocks without a frame
and began the third at its own start time, as designed. What follows is
from the first 3 targets that took frames; the header facts and the
solutions are saved under `evidence/m5/nina/night1/`.

| Target | Exposure | Frames | First frame after its window opened | Between frames, beyond the exposure (derived) |
|---|---|---|---|---|
| (154555) | 25 s | 20 | 5 min 48 s (autofocus disabled by hand) | median 29 s, 28 to 61 |
| (111253) | 90 s | 11 | 6 min 1 s | median 32 s, 27 to 52 |
| (7341) | 206 s | 4 | 9 min 52 s | median 118 s, 106 to 165 |

- **Preparation** took 6 to 10 minutes of the 20 allowed (decision 8).
  3 blocks are too few to change the figure.
- **The 30 seconds a frame** held for the first 2 targets. (7341), low in
  the west over the city's lights, took 2 minutes a frame beyond its
  exposure, and of its first 2 frames 1 had no usable star shapes and 1
  had doubled stars; `solve` refused both. Guiding was failing there
  (David's observation).
- **Depth.** The Moon was 69% lit and up (computed), and the frames'
  `SQM` cards read 17.0 to 18.0 against 19.1 to 19.4 on the dark nights
  of November and December (higher is darker). Raw 25 second frames
  reached G 15.6 to 15.7 and raw 90 second frames G 17.1 to 17.2 (the
  faintest star at 5 times its noise; observed, 5 and 3 frames). The
  targets were V 17.5 and 17.9, and neither was found. The 1 star width
  of trailing that sets the exposure is too strict for this rig under a
  bright sky; how much of that is the Moon is open until frames taken
  after moonset are measured.
- **nightwatcher-ingest** sent the 25 second frames to `review/short`,
  its rule for focus frames. Version 0.4.1 gives minor planets their own
  floor of 1 second.

**Southern targets were pointed wrong** (found and mended that night).
`nina_coordinates` wrote a southern declination's degrees without their
sign, beside `NegativeDec`. N.I.N.A. writes them signed, and on reading
works out degrees less minutes less seconds when the flag is set
(`InputCoordinates.cs`, saved under `evidence/m5/nina/source/`), so it
read (66251)'s -04 36 25 as -03 23 35: the first frame's `OBJCTDEC` says
so, and the object lay outside the frame
(`evidence/m5/nina/night1/k1_*.txt`). Every target south of the equator
in the first file was off by twice its minutes and seconds, 0.6 to 1.8
degrees; the 3 northern targets imaged before it were right. The checks
of section 5.5 could not see it, since they compare a file with the same
reading of the format that wrote it. The degrees are now signed, and
`nina_sequence_test` reads the 4 fields back by N.I.N.A.'s own steps,
copied from its source. That frame, at 300 seconds and 50 degrees up,
reached G 17.7 and held 2 main belt objects, (2408) at V 17.3 and
(18846) at V 17.9, each found within 0.3 arcsecond of its predicted
place. (7341), V 16.5, was found in the 1 of its 5 frames that solved,
0.45 arcsecond from its predicted place.

Changed that night, at David's word:

- A second file for the hours after moonset
  (`objectica-2026-12-18-moonset`), which is what `--not-before` and
  `--label` were added for, with `--trail 2 --seeing 3.8`.
- For detection sequences the template's block needs no second filter
  change, no second autofocus (the first is what makes the centering's
  plate solution succeed) and no dither. The moonset file was made from
  a copy of the template with those 3 removed; the copy has not been
  loaded in N.I.N.A.

The night's last target, (1036) at declination -19.9, was planned and
imaged though the GRAPPA3E archives installed began at -18, so its
frames could not be solved until the archive for -27 to -18 was fetched
the next morning; (274138) at -22.6 was planned under the same gap. The
check of section 11 ("Stars for the field") is the answer. Planned again
for that night against the catalog as it then was, it leaves out (1036),
(274138) and (24445) and names `GRAPPA3E_063-071.7z` (derived: a run of
2026-12-19 with a folder of links to the bands then installed).

Open after the first night:

- The planner takes every direction above its altitude floor as equally
  good. A horizon profile by azimuth in the observatory file would keep
  targets out of the sky over the city; weighing each target's
  brightness against the sky it would be imaged in (Moon, altitude,
  direction) is the fuller answer.
- Windows are placed nearest each object's best time and not packed, so
  a short night is left with gaps: the moonset plan's first window opens
  25 minutes after moonset.
