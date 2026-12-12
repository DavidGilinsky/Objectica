# ---------------------------------------------------------------------------
# Author:        David Gilinsky
# File:          tests/selection_workflow.cmake
# Purpose:       Runs the objectica program through the path a user takes:
#                build masters, register them, see the sequence held, be
#                refused calibration, choose, calibrate, then set rig
#                defaults. Every step's result is checked.
# Created:       2026-12-10
# Last Modified: 2026-12-12
# Version:       0.8.0
# License:       GPL-3.0-or-later
# ---------------------------------------------------------------------------
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})
set(STORE ${WORK}/calibration.json)
# No observatory file: the test must not depend on the user's own.
set(ENV{OBJECTICA_OBSERVATORY} ${WORK}/observatory.json)
file(WRITE ${WORK}/observatory.json "{}")
set(ENV{OBJECTICA_DIALECTS} ${DIALECTS})
set(ENV{OBJECTICA_CALIBRATION} ${STORE})

# run(<expected exit: 0 or fail> <text the output must contain> args...)
function(run expect needle)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(all "${out}${err}")
    if(expect STREQUAL "0" AND NOT code EQUAL 0)
        message(FATAL_ERROR "expected success: ${ARGN}\n${all}")
    endif()
    if(expect STREQUAL "fail" AND code EQUAL 0)
        message(FATAL_ERROR "expected failure: ${ARGN}\n${all}")
    endif()
    string(FIND "${all}" "${needle}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR
            "output lacks '${needle}': ${ARGN}\n${all}")
    endif()
endfunction()

run(0 "" ${MAKE_FRAMES} ${WORK})

# Masters. A flat needs its subtraction stated.
run(0 "12 dark frames" ${OBJECTICA} master -o ${WORK}/mdark.fits ${WORK}/dark)
run(fail "for flats give --subtract"
    ${OBJECTICA} master -o ${WORK}/mflat.fits ${WORK}/flat)
run(0 "12 flat frames"
    ${OBJECTICA} master -o ${WORK}/mflat.fits --no-subtract ${WORK}/flat)
run(fail "must all be" ${OBJECTICA} master -o ${WORK}/bad.fits
    ${WORK}/dark ${WORK}/flat)

# Registering. A light frame is not a master.
run(fail "not a master"
    ${OBJECTICA} masters add ${WORK}/light/light_00.fits)
run(0 "registered dark master" ${OBJECTICA} masters add ${WORK}/mdark.fits)
run(0 "registered flat master" ${OBJECTICA} masters add ${WORK}/mflat.fits)
run(0 "2 masters" ${OBJECTICA} masters list)

# Nothing chosen yet: the sequence is held and calibration is refused, even
# though masters that fit are registered.
run(0 "1 sequence held" ${OBJECTICA} sequences ${WORK}/light)
run(0 "exposure 60 matches" ${OBJECTICA} sequences --suggest ${WORK}/light)
run(fail "this sequence is held" ${OBJECTICA} calibrate
    -o ${WORK}/cal.fits ${WORK}/light/light_00.fits)
if(EXISTS ${WORK}/cal.fits)
    message(FATAL_ERROR "a held sequence must write nothing")
endif()

# Masters named on the command line are used without anything stored.
run(0 "named on the command line" ${OBJECTICA} calibrate
    --dark ${WORK}/mdark.fits -o ${WORK}/cal_named.fits
    ${WORK}/light/light_00.fits)

# Choosing: a master that does not exist is refused; accepting takes the
# suggestions; the sequence is then no longer held and calibrates.
run(fail "cannot read" ${OBJECTICA} select --dark ${WORK}/nope.fits
    ${WORK}/light)
run(0 "accepted suggestion" ${OBJECTICA} select --accept --note "test"
    ${WORK}/light)
run(0 "0 sequences held" ${OBJECTICA} sequences ${WORK}/light)
run(0 "selected" ${OBJECTICA} sequences ${WORK}/light)
run(0 "stored for the sequence" ${OBJECTICA} calibrate
    -o ${WORK}/cal.fits --mask ${WORK}/mask.fits ${WORK}/light/light_01.fits)
if(NOT EXISTS ${WORK}/mask.fits)
    message(FATAL_ERROR "calibrate did not write the bad pixel map")
endif()
run(0 "not looked for" ${OBJECTICA} calibrate --no-repair
    -o ${WORK}/cal_raw.fits ${WORK}/light/light_01.fits)
if(NOT EXISTS ${WORK}/cal.fits)
    message(FATAL_ERROR "calibrate did not write its output")
endif()
# The calibrated file keeps the light frame's header.
run(0 "Test Camera" ${OBJECTICA} frame ${WORK}/cal.fits)

# Finding sources. The calibrated frame above is 8 x 6 pixels, too small to
# hold a sky mesh, and is refused. The synthetic star frame has 20 stars far
# above the noise; all 20 are found and nothing else stands that high. It
# does not state a saturation level, and the program says so.
run(fail "smaller than one mesh cell" ${OBJECTICA} extract ${WORK}/cal.fits)
run(0 "noise or more (20)" ${OBJECTICA} extract --gain 0.25
    --list ${WORK}/stars.txt -o ${WORK}/stars.sources.fits
    ${WORK}/stars.fits)
if(NOT EXISTS ${WORK}/stars.sources.fits)
    message(FATAL_ERROR "extract did not write its table")
endif()
run(0 "nothing: give -o or --list" ${OBJECTICA} extract --gain 0.25
    ${WORK}/stars.fits)
run(0 "does not state a level" ${OBJECTICA} background ${WORK}/stars.fits)
run(0 "at or above 65535" ${OBJECTICA} background --saturation 65535
    ${WORK}/stars.fits)
if(NOT EXISTS ${WORK}/stars.txt)
    message(FATAL_ERROR "extract did not write its list")
endif()
run(fail "Usage" ${OBJECTICA} extract --threshold 1 ${WORK}/stars.fits)

# The star profile of that frame. Its header gives no electrons per camera
# unit, which the program reports; with it named, the 20 stars are fitted
# with a Moffat profile and none fails.
run(0 "name it with --gain" ${OBJECTICA} psf ${WORK}/stars.fits)
run(0 "20 tried, 20 fitted" ${OBJECTICA} psf --gain 0.25
    ${WORK}/stars.fits)
run(0 "Moffat against Gaussian" ${OBJECTICA} psf --gain 0.25
    --profile both ${WORK}/stars.fits)
run(fail "Usage" ${OBJECTICA} psf --profile lorentz ${WORK}/stars.fits)

# Reference stars. The observatory file here has no catalog section, so no
# service may be asked: a field the cache lacks is refused, and one it holds
# is served with no network. The 3 stars are invented; the third moves 1
# arcsecond a year north, from 2 arcseconds outside the field in 2016.
set(CACHE_DIR ${WORK}/catalog)
run(0 "fields held           0" ${OBJECTICA} catalog --held
    --cache ${CACHE_DIR})
run(fail "turned off" ${OBJECTICA} catalog --cache ${CACHE_DIR}
    --ra 120 --dec 30 --radius 0.5 --date 2026-01-01T00:00:00)
file(MAKE_DIRECTORY ${CACHE_DIR})
file(WRITE ${CACHE_DIR}/field.csv
"# objectica catalog field 1
# catalog=Gaia3
# ra=120.0
# dec=30.0
# radius=0.7
# faintest=19.0
# fetched=2026-12-10T00:00:00Z
# origin=written by the workflow test
source_id,ra,dec,ra_error,dec_error,pmra,pmdec,pmra_error,pmdec_error,ref_epoch,phot_g_mean_mag,phot_bp_mean_mag,phot_rp_mean_mag,ruwe,duplicated_source
7001,120.0,30.0,0.02,0.02,1.0,-1.0,0.02,0.02,2016.0,12.0,12.3,11.5,1.0,false
7002,120.0,30.3,0.2,0.2,,,,,2016.0,16.5,,,,false
7003,120.0,29.49944444,0.02,0.02,0.0,1000.0,0.02,0.02,2016.0,14.0,14.4,13.4,1.0,false
")
run(0 "fields held           1" ${OBJECTICA} catalog --held
    --cache ${CACHE_DIR})
run(0 "stars                 3 to G 17.00" ${OBJECTICA} catalog
    --cache ${CACHE_DIR} --ra 120 --dec 30 --radius 0.5
    --date 2026-01-01T00:00:00 --list ${WORK}/ref.txt)
if(NOT EXISTS ${WORK}/ref.txt)
    message(FATAL_ERROR "catalog did not write its list")
endif()
run(0 "no proper motion      1" ${OBJECTICA} catalog --cache ${CACHE_DIR}
    --ra 120 --dec 30 --radius 0.5 --date 2026-01-01T00:00:00)
run(0 "stars                 2 to G 17.00" ${OBJECTICA} catalog
    --cache ${CACHE_DIR} --ra 120 --dec 30 --radius 0.5
    --date 2016-01-01T12:00:00)
run(0 "stars                 2 to G 15.00" ${OBJECTICA} catalog
    --cache ${CACHE_DIR} --ra 120 --dec 30 --radius 0.5 --faintest 15
    --date 2026-01-01T00:00:00)
run(fail "turned off" ${OBJECTICA} catalog --cache ${CACHE_DIR}
    --ra 120 --dec 30 --radius 0.5 --faintest 19.5
    --date 2026-01-01T00:00:00)
run(fail "Usage" ${OBJECTICA} catalog --ra 120 --dec 30)
run(fail "name one with --date" ${OBJECTICA} catalog
    --cache ${CACHE_DIR} --ra 120 --dec 30 --radius 0.5)
# The frames made here carry no pointing, which the command says.
run(fail "name it with --ra" ${OBJECTICA} catalog --cache ${CACHE_DIR}
    ${WORK}/stars.fits)

# Choosing again replaces the choice: dark only, no flat.
run(0 "none, as given" ${OBJECTICA} select --dark ${WORK}/mdark.fits
    --flat none ${WORK}/light)
run(0 "master flat       none" ${OBJECTICA} calibrate --plan
    ${WORK}/light/light_01.fits)

# Rig defaults, for a sequence with no selection. With no observatory file
# the rig is "unknown".
file(REMOVE ${STORE})
run(0 "registered" ${OBJECTICA} masters add ${WORK}/mdark.fits
    ${WORK}/mflat.fits)
run(fail "Usage" ${OBJECTICA} defaults unknown --dark sometimes)
# Plate solving. make_test_frames drew a frame of an invented star field,
# turned 20 degrees at 1.54 arcseconds a pixel, and wrote that field into a
# catalog cache. The frame's header points 0.05 degree off and its focal
# length gives 1.551. The sources are extracted and solved with no network.
set(FIELD_CACHE ${WORK}/fieldcat)
run(0 "written" ${OBJECTICA} extract --gain 0.25
    -o ${WORK}/field.sources.fits ${WORK}/field.fits)
run(0 "solved                linear fit, no distortion" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 --residuals ${WORK}/field.res.txt
    ${WORK}/field.sources.fits)
if(NOT EXISTS ${WORK}/field.res.txt)
    message(FATAL_ERROR "solve did not write its residuals")
endif()
# Order 3 is asked for by default; the invented field has no distortion,
# so none is fitted and the command says why. Asked for none, it says
# nothing of the kind.
run(0 "order 3 was asked for: the stars show no distortion" ${OBJECTICA}
    solve --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "solution uncertain by" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.1 --order 1 ${WORK}/field.sources.fits)
# Nothing has been written anywhere so far.
run(0 "start" ${OBJECTICA} frame ${WORK}/field.fits)
file(STRINGS ${WORK}/field.fits unsolved REGEX "RA---TAN")
if(unsolved)
    message(FATAL_ERROR "the frame holds a solution nobody wrote")
endif()
# The solution recorded in the table and in the frame, as the keywords
# other software reads. 'frame' then shows it.
run(0 "written to" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    --write --frame ${WORK}/field.fits ${WORK}/field.sources.fits)
run(0 "plate solution    ra 80.0000" ${OBJECTICA} frame ${WORK}/field.fits)
run(0 " arcsec per pixel, turned " ${OBJECTICA} frame ${WORK}/field.fits)
run(0 " deg, no distortion" ${OBJECTICA} frame ${WORK}/field.fits)
run(0 " Gaia3 stars, scatter " ${OBJECTICA} frame ${WORK}/field.fits)
file(STRINGS ${WORK}/field.sources.fits in_table REGEX "RA---TAN")
if(NOT in_table)
    message(FATAL_ERROR "solve --write left no solution in the table")
endif()
# The brightness scale comes with the solution. The stars were drawn with
# flux 100000 at magnitude 12, a zero point of 24.5, and the invented
# catalog gives them all one color, so no color term can be fitted.
run(0 "zero point            Gaia G = 24.5" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "color term            not fitted: the stars span only" ${OBJECTICA}
    solve --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "limiting magnitude    G 1" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "at BP-RP 0.65" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.1 --color 0.65 ${WORK}/field.sources.fits)
run(0 "brightness scale  Gaia G = 24.5" ${OBJECTICA} frame
    ${WORK}/field.fits)
file(STRINGS ${WORK}/field.sources.fits scale_in_table REGEX "OBJZP")
if(NOT scale_in_table)
    message(FATAL_ERROR "solve --write left no brightness scale")
endif()
# The table still reads as a table, and solving it again replaces the
# solution it holds. With order 3 insisted on there are SIP keywords.
run(0 "written to" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    --write --frame ${WORK}/field.fits --fixed-order
    ${WORK}/field.sources.fits)
run(0 "distortion to order 3" ${OBJECTICA} frame ${WORK}/field.fits)
run(0 "written to" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    --frame ${WORK}/field.fits ${WORK}/field.sources.fits)
run(0 "no distortion" ${OBJECTICA} frame ${WORK}/field.fits)
file(STRINGS ${WORK}/field.fits leftover REGEX "A_ORDER")
if(leftover)
    message(FATAL_ERROR "a later solution left SIP keywords behind")
endif()
# A frame that is not the one the sources came from is not written to,
# and a refused solution is written nowhere.
run(fail "nothing written" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.1 --frame ${WORK}/stars.fits ${WORK}/field.sources.fits)
run(fail "not solved" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.1 --max-scatter 0.001 --write ${WORK}/field.sources.fits)
run(fail "Usage" ${OBJECTICA} solve --cache ${FIELD_CACHE} --order 6
    ${WORK}/field.sources.fits)
run(0 "scale                 1.5" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "mirrored              no" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
# A guess further off still, given on the command line.
run(0 "from the command line" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.05 --ra 79.95 --dec 24.96 ${WORK}/field.sources.fits)
# A pixel scale that is not the frame's, a field the cache does not hold
# (the default search radius reaches past it), a table with no pointing,
# and a file that is no source table.
run(fail "not solved" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.05 --scale 1.7 ${WORK}/field.sources.fits)
run(fail "turned off" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    ${WORK}/field.sources.fits)
run(fail "gives no pointing" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    ${WORK}/stars.sources.fits)
run(fail "" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    ${WORK}/observatory.json)
# The uncertainties claimed are checked against the reference stars.
run(0 "uncertainty check     positions: the stars are off by " ${OBJECTICA}
    solve --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
run(0 "brightness: the stars are off by " ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 ${WORK}/field.sources.fits)
# The table written by --write holds each source's place on the sky.
file(STRINGS ${WORK}/field.sources.fits sky_columns REGEX "SIGMA_RA")
if(NOT sky_columns)
    message(FATAL_ERROR "solve --write left no sky columns in the table")
endif()
file(STRINGS ${WORK}/field.sources.fits check_cards REGEX "OBJPFLOR")
if(NOT check_cards)
    message(FATAL_ERROR "solve --write left no uncertainty check")
endif()
# Given the frame itself, solve finds and measures its sources first. -o
# writes them with their sky positions, and --write records the solution
# in the frame.
run(0 "extracted" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    --gain 0.25 ${WORK}/field.fits)
run(0 "zero point            Gaia G = 24.5" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 --gain 0.25
    -o ${WORK}/field.sky.fits --write ${WORK}/field.fits)
file(STRINGS ${WORK}/field.sky.fits sky_table REGEX "STAR_DDEC")
if(NOT sky_table)
    message(FATAL_ERROR "solve -o wrote no sky columns")
endif()
run(0 "plate solution    ra 80.0000" ${OBJECTICA} frame ${WORK}/field.fits)
# The table solve wrote is itself a source table.
run(0 "solved" ${OBJECTICA} solve --cache ${FIELD_CACHE} --search 0.1
    ${WORK}/field.sky.fits)
# The same field from GRAPPA3E files on disk: no cache and no service. The
# catalog's MPC name is then Gaia3E. A field the folder does not hold is
# refused with the archive it would come in, and the 10 archives are
# listed with what is installed.
run(0 "catalog               Gaia3E" ${OBJECTICA} solve
    --grappa ${WORK}/grappa --search 0.1 ${WORK}/field.sources.fits)
run(0 "from                  disk, " ${OBJECTICA} solve
    --grappa ${WORK}/grappa --search 0.1 ${WORK}/field.sources.fits)
run(0 "zero point            Gaia G = 24.5" ${OBJECTICA} solve
    --grappa ${WORK}/grappa --search 0.1 ${WORK}/field.sources.fits)
run(0 "Gaia3E" ${OBJECTICA} catalog --grappa ${WORK}/grappa --ra 80
    --dec 25 --radius 0.3 --date 2026-03-02T04:00:00)
run(fail "GRAPPA3E_086-105.7z" ${OBJECTICA} catalog
    --grappa ${WORK}/grappa --ra 200 --dec 5 --radius 0.3
    --date 2026-03-02T04:00:00)
run(0 "GRAPPA3E_106-127.7z              2 of 22 parts: incomplete"
    ${OBJECTICA} catalog --grappa-bands --grappa ${WORK}/grappa)
run(0 "GRAPPA3E_034-044.7z              not installed" ${OBJECTICA}
    catalog --grappa-bands --grappa ${WORK}/grappa)
run(fail "name the folder" ${OBJECTICA} catalog --grappa-fetch 25)
# The observatory file can make GRAPPA3E the catalog every command uses.
set(GRAPPA_JSON "{\"catalog\": {\"source\": \"grappa3e\", ")
string(APPEND GRAPPA_JSON "\"grappa3e_dir\": \"${WORK}/grappa\"}}")
file(WRITE ${WORK}/observatory.json "${GRAPPA_JSON}")
run(0 "catalog               Gaia3E" ${OBJECTICA} solve --search 0.1
    ${WORK}/field.sources.fits)
file(WRITE ${WORK}/observatory.json "{\"catalog\": {\"source\": \"other\"}}")
run(fail "must be" ${OBJECTICA} solve --search 0.1
    ${WORK}/field.sources.fits)
file(WRITE ${WORK}/observatory.json "{}")
# Options that belong to the other kind of file.
run(fail "goes with a source table" ${OBJECTICA} solve
    --cache ${FIELD_CACHE} --search 0.1 --frame ${WORK}/stars.fits
    ${WORK}/field.fits)
run(fail "go with a frame" ${OBJECTICA} solve --cache ${FIELD_CACHE}
    --search 0.1 -o ${WORK}/other.fits ${WORK}/field.sources.fits)
run(fail "Usage" ${OBJECTICA} solve --cache ${FIELD_CACHE} --ra 80
    ${WORK}/field.sources.fits)
run(fail "Usage" ${OBJECTICA} solve)

run(0 "hold for a person" ${OBJECTICA} defaults unknown --dark match
    --flat match)
run(0 "rig default" ${OBJECTICA} sequences ${WORK}/light)
run(0 "best match by the rig's default" ${OBJECTICA} calibrate --plan
    ${WORK}/light/light_02.fits)
run(0 "process uncalibrated" ${OBJECTICA} defaults unknown --dark unset
    --flat unset --unselected uncalibrated)
run(0 "uncalibrated" ${OBJECTICA} sequences ${WORK}/light)
run(fail "nothing was written" ${OBJECTICA} calibrate
    -o ${WORK}/cal_u.fits ${WORK}/light/light_02.fits)


# The MPC's orbit file: an invented one in its layout, with a header, a
# numbered object and a near-Earth object in the extended designation form.
file(WRITE ${WORK}/orbits.dat
"An invented orbit file in the layout of MPCORB.DAT.
----------------------------------------------------------------------------------------------------------------------------------------------------------------
00007    5.51  0.15 K2669  12.34567  145.25000  259.50000    5.52000  0.2301234  0.26751234   2.3861234  0 E2026-AB1  7000  80 1990-2026 0.55 M-v 3Ek Objectica  0000 (7) Invented                20261101

_EH00c3 20.44  0.15 K2669  92.92895  260.17831   65.85953    6.91515  0.4536747  0.27675593   2.3320513  9 E2026-AB1    12   1 1990-2026 0.55 M-v 3Ek Objectica  2804 2014 HK714                  20140425
00123    9.00  0.15 K2669  48.30178    0.00000   95.60346    6.00000  0.0000000  0.34350357   2.0192118  0 E2026-AB1   900  20 1990-2026 0.55 M-v 3Ek Objectica  0000 (123) Invented              20261101
")
run(0 "orbits                3 (2 numbered)" ${OBJECTICA} orbits
    ${WORK}/orbits.dat)
run(0 "near-Earth            1 (0 numbered)" ${OBJECTICA} orbits
    --copy ${WORK}/orbits.objorb ${WORK}/orbits.dat)
run(0 "from the binary copy" ${OBJECTICA} orbits
    --copy ${WORK}/orbits.objorb --find 7 ${WORK}/orbits.dat)
run(0 "2014 HK714  [_EH00c3]  near-Earth" ${OBJECTICA} orbits
    --find "2014 HK714" ${WORK}/orbits.dat)
run(fail "not in this file" ${OBJECTICA} orbits --find 99
    ${WORK}/orbits.dat)
run(fail "cannot open" ${OBJECTICA} orbits ${WORK}/no_such_orbits.dat)

# Known objects by two-body screening (--screen). Object 123's invented orbit is a
# circle that crosses the solved star field on the field's date, so it is
# predicted on the frame; object 7 is elsewhere, where a field named on the
# command line finds it. With no site known the observer is the Earth's
# center, and the command says so.
unset(ENV{OBJECTICA_ORBITS})
# The data folder is the test's own, never the user's.
set(ENV{OBJECTICA_DATA} ${WORK}/data)
unset(ENV{OBJECTICA_JPL_CONTACT})
run(0 "1 on the frame" ${OBJECTICA} known --screen --orbits ${WORK}/orbits.dat
    ${WORK}/field.sources.fits)
run(0 "(123)" ${OBJECTICA} known --screen --orbits ${WORK}/orbits.dat
    ${WORK}/field.sources.fits)
run(0 "the frame's plate solution" ${OBJECTICA} known --screen
    --orbits ${WORK}/orbits.dat --copy ${WORK}/orbits.objorb
    ${WORK}/field.sources.fits)
run(0 "the frame's site is not known" ${OBJECTICA} known --screen
    --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
run(0 "candidates            0" ${OBJECTICA} known --screen
    --orbits ${WORK}/orbits.dat --faintest 5 ${WORK}/field.sources.fits)
run(0 "1 in the field" ${OBJECTICA} known --screen --orbits ${WORK}/orbits.dat
    --date 2026-11-03T06:00:00 --ra 148.1 --dec 9.1 --radius 1.0
    -o ${WORK}/known.tsv)
file(STRINGS ${WORK}/known.tsv known_rows REGEX "^00007")
if(NOT known_rows)
    message(FATAL_ERROR "known -o did not list object 7")
endif()
set(ENV{OBJECTICA_ORBITS} ${WORK}/orbits.dat)
run(0 "2 in the field" ${OBJECTICA} known --screen --all
    --date 2026-11-03T06:00:00 --ra 148.0 --dec 14.0 --radius 6.0)
unset(ENV{OBJECTICA_ORBITS})
run(fail "objectica data fetch orbits" ${OBJECTICA} known
    ${WORK}/field.sources.fits)
# Past the screening the orbits are integrated over JPL's files, which this
# test does not have: a build with ASSIST stops and says how to get them,
# and a build without it lists the screening and says so.
if(WITH_ASSIST)
    run(0 "REBOUND" ${OBJECTICA} info)
    run(fail "objectica data fetch jpl" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
    run(fail "de440.bsp" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
    # Measuring against orbits needs them as well, and says so.
    run(fail "objectica data fetch jpl" ${OBJECTICA} known --measure
        --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
else()
    run(0 "not in this build" ${OBJECTICA} info)
    run(0 "this build has no ASSIST" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
    # A screening place is never compared with a measurement.
    run(fail "never compared with a measurement" ${OBJECTICA} known
        --measure --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
endif()
run(fail "none of --screen" ${OBJECTICA} known --measure --screen
    --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)
run(fail "none of --screen" ${OBJECTICA} known --measure
    --date 2026-11-03T06:00:00 --orbits ${WORK}/orbits.dat
    ${WORK}/field.sources.fits)
run(fail "--search must be above 0" ${OBJECTICA} known --measure --search 0
    --orbits ${WORK}/orbits.dat ${WORK}/field.sources.fits)

# A night measured, which needs JPL's files and so runs only where
# OBJ_TEST_JPL names their folder. The solved table is copied 3 times with
# its time moved on by 20 minutes each; 'known' says where object 123 is
# at each time; a source is planted 0.30" east and 0.20" south of each
# place; and measuring must find the 3, with those residuals.
if(WITH_ASSIST AND DEFINED ENV{OBJ_TEST_JPL})
    file(MAKE_DIRECTORY ${WORK}/jpl_data)
    foreach(name de440.bsp sb441-n16.bsp)
        file(CREATE_LINK $ENV{OBJ_TEST_JPL}/${name} ${WORK}/jpl_data/${name}
            SYMBOLIC)
    endforeach()
    set(ENV{OBJECTICA_DATA} ${WORK}/jpl_data)
    set(night)
    set(night_wrong)
    foreach(i 0 1 2)
        math(EXPR shift "${i} * 1200")
        run(0 "" ${PLANT_KNOWN} retime ${WORK}/field.sources.fits
            ${WORK}/night_${i}.plain.fits ${shift})
        run(0 "on the frame" ${OBJECTICA} known --orbits ${WORK}/orbits.dat
            -o ${WORK}/night_${i}.tsv ${WORK}/night_${i}.plain.fits)
        file(STRINGS ${WORK}/night_${i}.tsv row REGEX "^00123")
        if(NOT row)
            message(FATAL_ERROR "known -o did not list object 123")
        endif()
        string(REPLACE "\t" ";" fields "${row}")
        list(GET fields 2 stage)
        list(GET fields 4 ra)
        list(GET fields 5 dec)
        list(GET fields 7 y_${i})
        set(ra_${i} ${ra})
        set(dec_${i} ${dec})
        if(NOT stage STREQUAL "precise")
            message(FATAL_ERROR "object 123 was not integrated: ${row}")
        endif()
        run(0 "" ${PLANT_KNOWN} plant ${WORK}/night_${i}.plain.fits
            ${WORK}/night_${i}.fits ${ra} ${dec} 0.30 -0.20)
        list(APPEND night ${WORK}/night_${i}.fits)
        # The same night with the middle frame's source 1.5" further east:
        # a candidate that disagrees with its track.
        if(i EQUAL 1)
            run(0 "" ${PLANT_KNOWN} plant ${WORK}/night_${i}.plain.fits
                ${WORK}/night_${i}.wrong.fits ${ra} ${dec} 1.80 -0.20)
            list(APPEND night_wrong ${WORK}/night_${i}.wrong.fits)
        else()
            list(APPEND night_wrong ${WORK}/night_${i}.fits)
        endif()
    endforeach()
    run(0 "1 object, 3 positions kept, 0 dropped" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${night})
    # On 3 frames, found on 3, none missing or set aside, none dropped.
    run(0 "   3    3    0    0    0  +0.300  -0.200" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${night})
    run(0 "dRA +0.300\"  dDec -0.200\"" ${OBJECTICA} known --measure
        --orbits ${WORK}/orbits.dat -o ${WORK}/known.fits ${night})
    run(0 "frames                3, 2026" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${night})
    file(STRINGS ${WORK}/known.fits known_table REGEX "RES_ALONG")
    if(NOT known_table)
        message(FATAL_ERROR "known --measure -o wrote no KNOWN table")
    endif()
    # The table holds what was planted, each number in its own column.
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits RES_RA 0 0.300 0.0005)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits RES_DEC 2 -0.200 0.0005)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits SIGMA_RA 1 0.05 1e-9)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits MAG 1 15.0 1e-9)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits KEPT 2 1 0)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits JUDGED 0 1 0)
    run(fail "not 0.310" ${PLANT_KNOWN} expect ${WORK}/known.fits RES_RA 0
        0.310 0.0005)
    # The order the tables are named in does not matter: the same night
    # named backwards gives the same answer, first frame first.
    execute_process(COMMAND ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${night} OUTPUT_VARIABLE forward)
    list(REVERSE night)
    execute_process(COMMAND ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${night} OUTPUT_VARIABLE backward)
    list(REVERSE night)
    if(NOT forward STREQUAL backward)
        message(FATAL_ERROR "known --measure depends on the order of its "
            "tables:\n${forward}\n${backward}")
    endif()
    # A source with a reference star on it, and one whose light is mixed
    # with a neighbor's, are set aside and not measured; 2 positions then
    # cannot be judged, and the night has nothing to sum.
    run(0 "" ${PLANT_KNOWN} plant ${WORK}/night_0.plain.fits
        ${WORK}/night_0.star.fits ${ra_0} ${dec_0} 0.30 -0.20 star)
    run(0 "on a star  +0.300  -0.200" ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.star.fits
        ${WORK}/night_1.fits ${WORK}/night_2.fits)
    run(0 "   3    2    0    1    -  +0.300  -0.200" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.star.fits
        ${WORK}/night_1.fits ${WORK}/night_2.fits)
    run(0 "0 objects, 0 positions kept" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.star.fits
        ${WORK}/night_1.fits ${WORK}/night_2.fits)
    run(0 "1 more object with fewer than 3 positions" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.star.fits
        ${WORK}/night_1.fits ${WORK}/night_2.fits)
    run(0 "" ${PLANT_KNOWN} plant ${WORK}/night_0.plain.fits
        ${WORK}/night_0.blended.fits ${ra_0} ${dec_0} 0.30 -0.20 blended)
    run(0 "spoiled    +0.300  -0.200" ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.blended.fits
        ${WORK}/night_1.fits ${WORK}/night_2.fits)
    # A frame cut off 5 pixels above the object's place does not hold it:
    # the object is then predicted on 2 frames, not 3.
    string(REGEX REPLACE "\\..*" "" y_whole "${y_1}")
    math(EXPR cut "${y_whole} - 5")
    run(0 "" ${PLANT_KNOWN} crop ${WORK}/night_1.fits
        ${WORK}/night_1.cut.fits 100000 ${cut})
    run(0 "   2    2    0    0    -  +0.300  -0.200" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${WORK}/night_0.fits
        ${WORK}/night_1.cut.fits ${WORK}/night_2.fits)
    run(0 "found      +0.300  -0.200" ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${night})
    run(0 "1 object, 2 positions kept, 1 dropped" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${night_wrong})
    run(0 "dropped    +1.800  -0.200" ${OBJECTICA} known --list
        --orbits ${WORK}/orbits.dat ${night_wrong})
    # With the circle drawn tighter than the offset nothing answers.
    run(0 "0 objects, 0 positions kept" ${OBJECTICA} known --measure
        --search 0.2 --orbit-sigma 0 --orbits ${WORK}/orbits.dat ${night})
    # A table whose frame was never solved is refused.
    run(0 "" ${OBJECTICA} extract -o ${WORK}/unsolved.sources.fits
        ${WORK}/field.fits)
    run(fail "was not solved" ${OBJECTICA} known --measure
        --orbits ${WORK}/orbits.dat ${WORK}/unsolved.sources.fits)
    set(ENV{OBJECTICA_DATA} ${WORK}/data)
endif()
run(fail "go together" ${OBJECTICA} known --orbits ${WORK}/orbits.dat
    --ra 148.1 --date 2026-11-03T06:00:00)
run(fail "not a date" ${OBJECTICA} known --orbits ${WORK}/orbits.dat
    --date yesterday --ra 148.1 --dec 9.1 --radius 1.0)
run(fail "Usage" ${OBJECTICA} known --orbits ${WORK}/orbits.dat)
run(fail "cannot open" ${OBJECTICA} known
    --orbits ${WORK}/no_such_orbits.dat ${WORK}/field.sources.fits)

# Outside data files. Invented files in a folder stand for the servers, and
# an observatory file names them as the sources, so nothing leaves this
# machine. A fetch installs a file only after reading it as what it should
# be; known then finds the orbit file in the data folder with no option.
file(MAKE_DIRECTORY ${WORK}/server)
file(COPY ${WORK}/orbits.dat DESTINATION ${WORK}/server)
file(RENAME ${WORK}/server/orbits.dat ${WORK}/server/MPCORB.DAT.gz)
file(WRITE ${WORK}/server/de440.bsp "DAF/SPK invented bytes standing for a planetary file\n")
file(WRITE ${WORK}/server/sb441-n16.bsp "DAF/SPK invented bytes standing for an asteroid file\n")
file(WRITE ${WORK}/server/finals2000A.daily
"261201 61375.00 I  0.100000 0.000030  0.300000 0.000040  I-0.1000000 0.0000100
261202 61376.00 I  0.100000 0.000030  0.300000 0.000040  I-0.1010000 0.0000100
261203 61377.00 P  0.100000 0.000030  0.300000 0.000040  P-0.1020000 0.0000100
")
file(WRITE ${WORK}/server/tai-utc.dat
" 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.0       S + (MJD - 41317.) X 0.0      S
 2017 JAN  1 =JD 2457754.5  TAI-UTC=  37.0       S + (MJD - 41317.) X 0.0      S
")
file(WRITE ${WORK}/server/bulletinC.txt
" NO leap second will be introduced at the end of December 2026.
")
file(WRITE ${WORK}/obs_data.json "{\"data\": {\"sources\": {
  \"MPCORB.DAT.gz\": \"file://${WORK}/server/MPCORB.DAT.gz\",
  \"de440.bsp\": \"file://${WORK}/server/de440.bsp\",
  \"sb441-n16.bsp\": \"file://${WORK}/server/sb441-n16.bsp\",
  \"finals2000A.daily\": \"file://${WORK}/server/finals2000A.daily\",
  \"tai-utc.dat\": \"file://${WORK}/server/tai-utc.dat\",
  \"bulletinC.txt\": \"file://${WORK}/server/bulletinC.txt\"}}}")
set(DATA ${OBJECTICA} data --observatory ${WORK}/obs_data.json)
run(0 "MPCORB.DAT.gz        missing" ${DATA})
run(0 "objectica data fetch jpl" ${DATA})
run(0 "installed: 3 orbits, 0 lines not understood" ${DATA} fetch orbits)
run(0 "MPCORB.DAT.gz        installed" ${DATA})
run(0 "1 on the frame" ${OBJECTICA} known --screen
    ${WORK}/field.sources.fits)
if(NOT EXISTS ${WORK}/data/MPCORB.objorb)
    message(FATAL_ERROR "known left no binary copy in the data folder")
endif()
run(0 "(binary copy)" ${OBJECTICA} known --screen
    ${WORK}/field.sources.fits)
run(0 "leap seconds known until 2027-07-01" ${DATA} fetch leap earth)
run(0 "3 days, MJD 61375 to 61377, measured through MJD 61376" ${DATA}
    fetch earth)
run(0 "the same as the copy it replaced" ${DATA} fetch earth)
run(0 "installed: a JPL ephemeris file" ${DATA} fetch jpl)
run(0 "already installed and complete" ${DATA} fetch jpl)
run(0 "ok      sb441-n16.bsp" ${DATA} check)
run(0 "ok      bulletinC.txt" ${DATA} check leap)
# A file changed on disk fails the check: by its digest when the size is
# kept, and a fetch then puts it right.
file(WRITE ${WORK}/data/de440.bsp "DAF/SPK invented bytes standing for a planetary FILE\n")
run(fail "SHA-256" ${DATA} check jpl)
run(0 "de440.bsp            installed" ${DATA})
file(WRITE ${WORK}/data/de440.bsp "DAF/SPK cut short\n")
run(0 "de440.bsp            CHANGED" ${DATA})
run(0 "installed: a JPL ephemeris file" ${DATA} fetch jpl)
run(0 "ok      de440.bsp" ${DATA} check jpl)
# What the server holds is no longer the file: refused, the good copy kept.
file(WRITE ${WORK}/server/finals2000A.daily "<html>Sorry: Page not Found</html>\n")
run(fail "what was installed is left as it was" ${DATA} fetch earth)
run(0 "ok      finals2000A.daily    3 days" ${DATA} check earth)
file(REMOVE ${WORK}/server/tai-utc.dat)
run(fail "FAILED" ${DATA} fetch leap)
run(fail "no data set 'weather'" ${DATA} fetch weather)
run(fail "name a set" ${DATA} fetch)
run(fail "Usage" ${DATA} remove orbits)
run(fail "not installed" ${OBJECTICA} data --dir ${WORK}/nothing check jpl)

file(REMOVE_RECURSE ${WORK})
