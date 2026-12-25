# ---------------------------------------------------------------------------
# Author:        David Gilinsky
# File:          tests/selection_workflow.cmake
# Purpose:       Runs the objectica program through the path a user takes:
#                build masters, register them, see the sequence held, be
#                refused calibration, choose, calibrate, then set rig
#                defaults. Every step's result is checked.
# Created:       2026-12-10
# Last Modified: 2026-12-19
# Version:       0.9.0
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
        list(GET fields 6 x_${i})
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
    # Measured from the frames. The object is drawn into a copy of the
    # frame's pixels at its predicted place, while the table still holds
    # the source planted 0.30" and 0.20" off: with the frames named, the
    # position comes from the pixels, as the trail of the object's motion,
    # and the residual is near 0. Without them, or where no frame is to be
    # had, the table's own position stands and the report says so.
    file(MAKE_DIRECTORY ${WORK}/night_frames)
    foreach(i 0 1 2)
        run(0 "" ${PLANT_KNOWN} draw ${WORK}/field.fits
            ${WORK}/night_frames/night_${i}.fits ${x_${i}} ${y_${i}} 1.0e6)
    endforeach()
    run(0 "no frames given (--frames)" ${OBJECTICA} known
        --orbits ${WORK}/orbits.dat ${night})
    run(0 "3 positions on 3 frames measured as the trail of the object's motion"
        ${OBJECTICA} known --frames ${WORK}/night_frames
        --orbits ${WORK}/orbits.dat -o ${WORK}/known_trail.fits ${night})
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known_trail.fits TRAILED 0 1 0)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known_trail.fits TRAILED 2 1 0)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known_trail.fits RES_RA 0 0.0 0.05)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known_trail.fits RES_DEC 1 0.0 0.05)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known_trail.fits KEPT 2 1 0)
    run(0 "" ${PLANT_KNOWN} expect ${WORK}/known.fits TRAILED 0 0 0)
    # Frames that do not hold the object (the field as it was): the fit
    # finds no such source there, and the table's measurement stands.
    file(MAKE_DIRECTORY ${WORK}/empty_frames)
    foreach(i 0 1 2)
        file(COPY_FILE ${WORK}/field.fits ${WORK}/empty_frames/night_${i}.fits)
    endforeach()
    run(0 "0 positions on 3 frames measured as the trail" ${OBJECTICA} known
        --frames ${WORK}/empty_frames --orbits ${WORK}/orbits.dat ${night})
    run(0 "dRA +0.300\"  dDec -0.200\"" ${OBJECTICA} known
        --frames ${WORK}/empty_frames --orbits ${WORK}/orbits.dat ${night})
    # The folder the tables are in holds no frames of theirs: a table is
    # not taken for its own frame.
    run(0 "no frame named night_" ${OBJECTICA} known
        --frames ${WORK} --orbits ${WORK}/orbits.dat ${night})
    run(0 "(3 frames)" ${OBJECTICA} known --frames ${WORK}/dark
        --orbits ${WORK}/orbits.dat ${night})
    run(0 "dRA +0.300\"  dDec -0.200\"" ${OBJECTICA} known
        --frames ${WORK}/dark --orbits ${WORK}/orbits.dat ${night})
    # The planner with JPL's files: places from integrated orbits, and the
    # Moon. Object 7 is 58 degrees up before dawn on that night, and the
    # Moon, a waning crescent 24% lit, is up within 30 degrees of it: it
    # is left out, and listed when no angle is asked.
    file(WRITE ${WORK}/obs_plan.json "{\"sites\": [{\"name\": \"Example Ridge\",
      \"latitude_deg\": 31.5, \"longitude_deg\": -111.25,
      \"elevation_m\": 700.0}]}")
    set(PLAN ${OBJECTICA} targets --observatory ${WORK}/obs_plan.json
        --orbits ${WORK}/orbits.dat --date 2026-11-03 --all-orbits
        --brightest 5 --faintest 12)
    run(0 "1 of 1 places from integrated orbits" ${PLAN})
    run(0 "Moon                  24% lit, above the horizon for 3.5 of the 11.4 dark hours"
        ${PLAN})
    run(0 "1 of the 1 left out: within 30 degrees of the Moon while it is up"
        ${PLAN})
    execute_process(COMMAND ${PLAN} OUTPUT_VARIABLE plan_out)
    string(FIND "${plan_out}" "(7) " plan_at)
    if(NOT plan_at EQUAL -1)
        message(FATAL_ERROR "an object by the Moon was listed:\n${plan_out}")
    endif()
    run(0 "(7)         10.1  2026-11-04T12:49:23   58" ${PLAN} --moon 0)
    run(0 "117   195    19 " ${PLAN} --moon 0)
    run(fail "the Moon's angle from 0 to under 180" ${PLAN} --moon 200)
    # With the horizon as the limit object 123 is listed too, 38 degrees
    # from the Moon: it stays, and object 7 at 19 degrees does not.
    execute_process(COMMAND ${PLAN} --faintest 14 --altitude 0 --hours 0
        OUTPUT_VARIABLE plan_out)
    string(FIND "${plan_out}" "(7) " plan_seven)
    string(FIND "${plan_out}" "(123)       13.5" plan_other)
    string(FIND "${plan_out}" "1 of the 2 left out" plan_count)
    if(NOT plan_seven EQUAL -1 OR plan_other EQUAL -1 OR plan_count EQUAL -1)
        message(FATAL_ERROR "of 2 objects the 1 by the Moon alone should "
            "be left out:\n${plan_out}")
    endif()
    # 2 weeks on, the Moon has set before object 7 stands highest: however
    # wide the angle asked, a Moon that is down keeps nothing out.
    set(PLAN_LATER ${OBJECTICA} targets --observatory ${WORK}/obs_plan.json
        --orbits ${WORK}/orbits.dat --date 2026-11-17 --all-orbits
        --brightest 5 --faintest 12 --moon 179)
    run(0 "232  down" ${PLAN_LATER})
    run(0 "Moon                  57% lit" ${PLAN_LATER})
    # Orbits from the MPC's API. It is not turned on here, so nothing is
    # asked; with no answer kept, the orbit file's orbit serves and the
    # command says why. An answer kept from before is used: here 1 written
    # by hand with the orbit file's own elements for object 123, so the
    # residuals stay what was planted.
    run(0 "0 of 1 from the MPC's API (0 asked for now" ${OBJECTICA} known
        --mpc-orbits --orbits ${WORK}/orbits.dat ${night})
    run(0 "the MPC's API is not turned on" ${OBJECTICA} known
        --mpc-orbits --orbits ${WORK}/orbits.dat ${night})
    file(MAKE_DIRECTORY ${WORK}/jpl_data/mpc_orb)
    file(WRITE ${WORK}/jpl_data/mpc_orb/00123.json "[{\"mpc_orb\": [{
      \"KEP\": {\"coefficient_names\": [\"a\", \"e\", \"i\", \"node\",
        \"argperi\", \"mean_anomaly\"], \"coefficient_values\":
        [2.0192118, 0.0, 6.0, 95.60346, 0.0, 48.30178]},
      \"designation_data\": {\"packed_permid\": \"00123\"},
      \"epoch_data\": {\"epoch\": 61200.0, \"timeform\": \"MJD\",
        \"timesystem\": \"TDT\"},
      \"system_data\": {\"refsys\": \"Ecliptic\"}}]}, 200]")
    run(0 "1 of 1 from the MPC's API (0 asked for now" ${OBJECTICA} known
        --mpc-orbits --orbits ${WORK}/orbits.dat ${night})
    run(0 "dRA +0.300\"  dDec -0.200\"" ${OBJECTICA} known
        --mpc-orbits --orbits ${WORK}/orbits.dat ${night})
    # A kept answer with another orbit moves the prediction: the object is
    # then not where the table has it.
    file(WRITE ${WORK}/jpl_data/mpc_orb/00123.json "[{\"mpc_orb\": [{
      \"KEP\": {\"coefficient_names\": [\"a\", \"e\", \"i\", \"node\",
        \"argperi\", \"mean_anomaly\"], \"coefficient_values\":
        [2.0192118, 0.0, 6.0, 95.60346, 0.0, 48.40178]},
      \"designation_data\": {\"packed_permid\": \"00123\"},
      \"epoch_data\": {\"epoch\": 61200.0, \"timeform\": \"MJD\",
        \"timesystem\": \"TDT\"},
      \"system_data\": {\"refsys\": \"Ecliptic\"}}]}, 200]")
    run(0 "0 objects, 0 positions kept" ${OBJECTICA} known
        --mpc-orbits --orbits ${WORK}/orbits.dat ${night})
    file(REMOVE_RECURSE ${WORK}/jpl_data/mpc_orb)
    # The night as a report for the Minor Planet Center. The table above
    # was measured with no rig known. Its times are suspect for that, so
    # nothing of it is reported; and when they are let in, the report is
    # refused for want of a telescope. Measured again under an observatory
    # file that names the rig, the people and the telescope (all
    # invented), it becomes a report.
    run(fail "3 positions left out because their frames' times are marked suspect"
        ${OBJECTICA} report --no-schema -o ${WORK}/report ${WORK}/known.fits)
    run(fail "names no submitter" ${OBJECTICA} report --no-schema
        --suspect-times -o ${WORK}/report ${WORK}/known.fits)
    file(WRITE ${WORK}/obs_report.json "{
      \"report\": {\"submitter\": \"E. X. Ample\",
        \"measurers\": [\"E. X. Ample\"], \"position_source\": \"GPS\"},
      \"sites\": [{\"name\": \"Example Ridge\", \"latitude_deg\": 31.5,
        \"longitude_deg\": -111.25, \"elevation_m\": 700.0}],
      \"rigs\": [{\"name\": \"Test-Rig\", \"site\": \"Example Ridge\",
        \"match\": {\"width\": 1024, \"height\": 768},
        \"telescope\": {\"design\": \"Refractor\", \"aperture_m\": 0.15,
          \"detector\": \"CMOS\", \"mode\": \"CMO\"}}]}")
    set(ENV{OBJECTICA_OBSERVATORY} ${WORK}/obs_report.json)
    run(fail "matched no rig" ${OBJECTICA} report --no-schema
        --suspect-times -o ${WORK}/report ${WORK}/known.fits)
    run(0 "1 object, 3 positions kept, 0 dropped" ${OBJECTICA} known
        --measure --geocenter --orbits ${WORK}/orbits.dat
        -o ${WORK}/known_rig.fits ${night})
    # What measuring recorded reaches the report: 3 positions with their
    # magnitudes, catalog, exposure and the solution's fit, and the orbit
    # file's flags for the object.
    run(0 "positions reported    3 of 1 object, as observatory code XXX"
        ${OBJECTICA} report --no-schema -o ${WORK}/report
        ${WORK}/known_rig.fits)
    file(STRINGS ${WORK}/report.draft.psv report_lines REGEX "^123 ")
    list(LENGTH report_lines report_count)
    if(NOT report_count EQUAL 3)
        message(FATAL_ERROR "the report holds ${report_count} lines of "
            "object 123, not 3")
    endif()
    file(STRINGS ${WORK}/report.draft.psv report_head
        REGEX "^permID\\|mode\\|stn\\|obsTime.*\\|astCat\\|mag *\\|rmsMag\\|band\\|photCat\\|seeing\\|exp *\\|rmsFit\\|nStars")
    if(NOT report_head)
        message(FATAL_ERROR "the report's column names are not as expected")
    endif()
    file(STRINGS ${WORK}/report.draft.psv report_catalog
        REGEX "\\|Gaia3 *\\|15\\.0+ *\\|[0-9.]+ *\\|G +\\|Gaia3 ")
    list(LENGTH report_catalog report_count)
    if(NOT report_count EQUAL 3)
        message(FATAL_ERROR "the report's lines lack the catalog, the "
            "planted magnitude or the band")
    endif()
    run(fail "123 is not a near-Earth asteroid in the orbit file"
        ${OBJECTICA} report --no-schema --application
        -o ${WORK}/application ${WORK}/known_rig.fits)
    # With the MPC's own schema, where a test machine has it.
    if(DEFINED ENV{OBJ_TEST_ADES_XSD})
        run(0 "result                valid" ${OBJECTICA} report
            --schema $ENV{OBJ_TEST_ADES_XSD} -o ${WORK}/report
            ${WORK}/known_rig.fits)
        run(0 "the MPC's schema      passed" ${OBJECTICA} report
            --schema $ENV{OBJ_TEST_ADES_XSD} --check ${WORK}/report.psv)
        file(READ ${WORK}/report.xml report_xml)
        string(REPLACE "<stn>XXX</stn>" "<stn>XXX</stn><prog>01</prog>"
            report_bad "${report_xml}")
        file(WRITE ${WORK}/report_bad.xml "${report_bad}")
        run(fail "the MPC's schema      REFUSED" ${OBJECTICA} report
            --schema $ENV{OBJ_TEST_ADES_XSD} --check ${WORK}/report_bad.xml)
    endif()
    set(ENV{OBJECTICA_OBSERVATORY} ${WORK}/observatory.json)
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
# The schema for reports, fetched the same way. A stand-in that knows the
# root element and the version stands for the MPC's; a report file written
# by hand is then checked through the data folder with no option.
file(WRITE ${WORK}/server/submit.xsd "<xsd:schema xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\">
<xsd:simpleType name=\"VersionType\"><xsd:restriction base=\"xsd:string\">
<xsd:enumeration value=\"2022\"/></xsd:restriction></xsd:simpleType>
<xsd:complexType name=\"ADESType\"><xsd:sequence>
<xsd:any processContents=\"skip\" minOccurs=\"1\" maxOccurs=\"unbounded\"/>
</xsd:sequence><xsd:attribute name=\"version\" type=\"VersionType\" use=\"required\"/>
</xsd:complexType><xsd:element name=\"ades\" type=\"ADESType\"/></xsd:schema>
")
file(WRITE ${WORK}/obs_ades.json "{\"data\": {\"sources\": {
  \"submit.xsd\": \"file://${WORK}/server/submit.xsd\"}}}")
set(HAND "# observatory
! mpcCode XXX
# submitter
! name E. X. Ample
# measurers
! name E. X. Ample
# telescope
! design Refractor
! aperture 0.15
! detector CMOS
permID|mode|stn|obsTime|ra|dec|rmsRA|rmsDec|astCat
433|CMO|XXX|2026-01-02T03:04:05.67Z|10.123456|-5.123456|0.15|0.12|Gaia3
433|CMO|XXX|2026-01-02T03:14:05.67Z|10.124456|-5.123456|0.15|0.12|Gaia3
433|CMO|XXX|2026-01-02T03:24:05.67Z|10.125456|-5.123456|0.15|0.12|Gaia3
")
file(WRITE ${WORK}/hand.psv "# version=2022\n${HAND}")
file(WRITE ${WORK}/hand_2017.psv "# version=2017\n${HAND}")
string(REPLACE "433|CMO|XXX|2026-01-02T03:24:05.67Z|10.125456|-5.123456|0.15|0.12|Gaia3\n"
    "" HAND_SHORT "${HAND}")
string(REPLACE "|0.15|0.12|Gaia3" "|0.153|0.12|Gaia9" HAND_ODD "${HAND}")
file(WRITE ${WORK}/hand_short.psv "# version=2022\n${HAND_SHORT}")
file(WRITE ${WORK}/hand_odd.psv "# version=2022\n${HAND_ODD}")
set(REPORT ${OBJECTICA} report --observatory ${WORK}/obs_ades.json)
run(fail "objectica data fetch ades" ${REPORT} --check ${WORK}/hand.psv)
run(0 "the rules hold; the schema was not checked" ${REPORT} --no-schema
    --check ${WORK}/hand.psv)
run(0 "installed: the ADES submission schema, version 2022" ${OBJECTICA}
    data --observatory ${WORK}/obs_ades.json fetch ades)
run(0 "result                valid" ${REPORT} --check ${WORK}/hand.psv)
run(fail "the MPC's schema      REFUSED" ${REPORT}
    --check ${WORK}/hand_2017.psv)
run(fail "takes 2022 only" ${REPORT} --check ${WORK}/hand_2017.psv)
run(0 "433 has 2 positions on a night" ${REPORT}
    --check ${WORK}/hand_short.psv)
run(fail "rmsRA '0.153' shows more than 2 significant figures" ${REPORT}
    --check ${WORK}/hand_odd.psv)
run(fail "astCat 'Gaia9' is not in the MPC's list" ${REPORT}
    --check ${WORK}/hand_odd.psv)
# A file that only the schema objects to (an attribute the root may not
# have) is not valid, though every rule holds.
file(WRITE ${WORK}/hand_attr.xml "<?xml version='1.0' encoding='UTF-8'?>
<ades version=\"2022\" extra=\"1\"><obsBlock><obsContext>
<observatory><mpcCode>XXX</mpcCode></observatory>
<submitter><name>E. X. Ample</name></submitter>
<measurers><name>E. X. Ample</name></measurers>
<telescope><design>Refractor</design><aperture>0.15</aperture>
<detector>CMOS</detector></telescope></obsContext><obsData>
<optical><permID>433</permID><mode>CMO</mode><stn>XXX</stn>
<obsTime>2026-01-02T03:04:05.67Z</obsTime><ra>10.123456</ra>
<dec>-5.123456</dec><astCat>Gaia3</astCat></optical>
<optical><permID>433</permID><mode>CMO</mode><stn>XXX</stn>
<obsTime>2026-01-02T03:14:05.67Z</obsTime><ra>10.124456</ra>
<dec>-5.123456</dec><astCat>Gaia3</astCat></optical>
<optical><permID>433</permID><mode>CMO</mode><stn>XXX</stn>
<obsTime>2026-01-02T03:24:05.67Z</obsTime><ra>10.125456</ra>
<dec>-5.123456</dec><astCat>Gaia3</astCat></optical>
</obsData></obsBlock></ades>
")
run(fail "the MPC's other rules passed" ${REPORT}
    --check ${WORK}/hand_attr.xml)
run(0 "the rules hold; the schema was not checked" ${REPORT} --no-schema
    --check ${WORK}/hand_attr.xml)
file(WRITE ${WORK}/server/submit.xsd "<html>Sorry: Page not Found</html>\n")
run(fail "what was installed is left as it was" ${OBJECTICA}
    data --observatory ${WORK}/obs_ades.json fetch ades)
run(0 "result                valid" ${REPORT} --check ${WORK}/hand.psv)
# A report from a KNOWN table. The table is invented outright, so this
# runs where JPL's files are not; the schema is the stand-in installed
# above. The people, the place and the telescope are invented too.
file(WRITE ${WORK}/obs_made.json "{
  \"report\": {\"submitter\": \"E. X. Ample\",
    \"measurers\": [\"E. X. Ample\"], \"position_source\": \"GPS\"},
  \"sites\": [{\"name\": \"Example Ridge\", \"latitude_deg\": 31.5,
    \"longitude_deg\": -111.25, \"elevation_m\": 700.0}],
  \"rigs\": [{\"name\": \"Test-Rig\", \"site\": \"Example Ridge\",
    \"telescope\": {\"design\": \"Refractor\", \"aperture_m\": 0.15,
      \"detector\": \"CMOS\", \"mode\": \"CMO\"}}]}")
set(MADE ${OBJECTICA} report --observatory ${WORK}/obs_made.json)
run(0 "" ${PLANT_KNOWN} known ${WORK}/made1.fits 1 1 4 0)
run(0 "" ${PLANT_KNOWN} known ${WORK}/made12.fits 1 1 12 0)
run(0 "" ${PLANT_KNOWN} known ${WORK}/made9.fits 9 2 3 1)
run(0 "" ${PLANT_KNOWN} known ${WORK}/made10.fits 10 2 3 1)
run(0 "positions reported    4 of 1 object, as observatory code XXX"
    ${MADE} -o ${WORK}/made ${WORK}/made1.fits)
run(0 "result                valid" ${MADE} -o ${WORK}/made
    ${WORK}/made1.fits)
run(0 "sent                  nothing" ${MADE} -o ${WORK}/made
    ${WORK}/made1.fits)
if(NOT EXISTS ${WORK}/made.xml OR NOT EXISTS ${WORK}/made.psv)
    message(FATAL_ERROR "a valid report was not written")
endif()
file(STRINGS ${WORK}/made.psv made_lines
    REGEX "^1000 *\\|CMO *\\|XXX\\|2026-01-02T03:[0-9][0-9]:05\\.67Z\\|10\\.00[0-3]000 *\\|20\\.00[0-9]+ *\\|0\\.14 *\\|0\\.21 *\\|Gaia3E\\|17\\.457\\|0\\.083 *\\|G +\\|Gaia3E *\\|3\\.3 *\\|300\\|0\\.04 *\\|2345 *\\|t")
list(LENGTH made_lines made_count)
if(NOT made_count EQUAL 4)
    message(FATAL_ERROR "the report's 4 lines are not as expected")
endif()
# What was written reads back and passes the same checks, in both forms.
run(0 "observations          4 in 1 block" ${MADE} --check ${WORK}/made.psv)
run(0 "result                valid" ${MADE} --check ${WORK}/made.xml)
# With the schema waived the files are drafts, and named so.
run(0 "made_ns.draft.xml and ${WORK}/made_ns.draft.psv (drafts; the schema was not checked)"
    ${MADE} --no-schema -o ${WORK}/made_ns ${WORK}/made1.fits)
if(EXISTS ${WORK}/made_ns.xml OR NOT EXISTS ${WORK}/made_ns.draft.xml)
    message(FATAL_ERROR "a report with no schema check was not kept a draft")
endif()
# The same positions fitted as stars, though the object trailed: left out,
# with the way to measure them properly, unless asked for.
run(0 "" ${PLANT_KNOWN} known ${WORK}/made_stars.fits 1 1 4 0 1000 stars)
run(fail "4 positions left out: the object trailed during the exposure and was fitted as a star"
    ${MADE} -o ${WORK}/made_stars ${WORK}/made_stars.fits)
run(fail "known --measure --frames" ${MADE} -o ${WORK}/made_stars
    ${WORK}/made_stars.fits)
run(0 "4 positions of trailed images fitted as stars are reported as asked"
    ${MADE} --star-fits -o ${WORK}/made_stars ${WORK}/made_stars.fits)
# At most 5 an object a night unless told otherwise.
run(0 "1000: 5 of 12 positions on night 1 reported" ${MADE}
    -o ${WORK}/made_five ${WORK}/made12.fits)
run(0 "positions reported    12 of 1 object" ${MADE} --per-night 0
    -o ${WORK}/made_all ${WORK}/made12.fits)
run(fail "would leave every object with too few" ${MADE} --per-night 2
    -o ${WORK}/made_two ${WORK}/made12.fits)
# 2 tables together: the positions of both.
run(0 "" ${PLANT_KNOWN} known ${WORK}/made_other.fits 2 1 3 0 2000)
run(0 "positions reported    10 of 3 objects" ${MADE}
    -o ${WORK}/made_both ${WORK}/made1.fits ${WORK}/made_other.fits)
# The code application. 1 object on 1 night is none, and the report says
# why and writes nothing; asked for as a draft it is written, marked, and
# still a failure.
run(fail "0 objects meet the rules of a code application; at least 10"
    ${MADE} --application -o ${WORK}/application ${WORK}/made1.fits)
run(fail "1000 is not a near-Earth asteroid in the orbit file" ${MADE}
    --application -o ${WORK}/application ${WORK}/made1.fits)
run(fail "1000 is here on 1 night" ${MADE} --application
    -o ${WORK}/application ${WORK}/made1.fits)
run(fail "written               nothing" ${MADE} --application
    -o ${WORK}/application ${WORK}/made1.fits)
if(EXISTS ${WORK}/application.xml OR EXISTS ${WORK}/application.draft.xml)
    message(FATAL_ERROR "a refused report was written")
endif()
run(fail "(drafts; NOT VALID)" ${MADE} --application --draft
    -o ${WORK}/application_draft ${WORK}/made1.fits)
run(0 "! line Long. 248 45 00.0 E, Lat. 31 30 00.0 N, Alt. 700m, GPS"
    ${CMAKE_COMMAND} -E cat ${WORK}/application_draft.draft.psv)
run(fail "9 objects meet the rules of a code application; at least 10"
    ${MADE} --application -o ${WORK}/application9 ${WORK}/made9.fits)
# 10 near-Earth asteroids on 2 nights, 3 positions each: an application.
run(0 "positions reported    60 of 10 objects, as observatory code XXX"
    ${MADE} --application -o ${WORK}/application10 ${WORK}/made10.fits)
run(0 "checked as an observatory code application" ${MADE} --application
    -o ${WORK}/application10 ${WORK}/made10.fits)
run(0 "application           10 of the 10 objects needed qualify; 0 more have 1 good night"
    ${MADE} --application -o ${WORK}/application10 ${WORK}/made10.fits)
run(0 "1000          yes   17.2  3+3        qualifies" ${MADE} --application
    -o ${WORK}/application10 ${WORK}/made10.fits)
run(0 "application rules     passed" ${MADE} --application
    -o ${WORK}/application10 ${WORK}/made10.fits)
# After 1 night of 10 near-Earth asteroids: none qualifies yet, and all 10
# are named as needing their second night.
run(0 "" ${PLANT_KNOWN} known ${WORK}/made_night1.fits 10 1 3 1)
run(fail "0 of the 10 objects needed qualify; 10 more have 1 good night and need a second"
    ${MADE} --application -o ${WORK}/night1 ${WORK}/made_night1.fits)
run(fail "1009          yes   17.2  3          needs a second night" ${MADE}
    --application -o ${WORK}/night1 ${WORK}/made_night1.fits)
run(fail "application rules     BROKEN" ${MADE} --application
    -o ${WORK}/night1 ${WORK}/made_night1.fits)
run(fail "for their second night: objectica targets --date <night> --only 1000,1001,1002,1003,1004,1005,1006,1007,1008,1009"
    ${MADE} --application -o ${WORK}/night1 ${WORK}/made_night1.fits)
run(fail "the MPC's other rules passed" ${MADE} --application
    -o ${WORK}/night1 ${WORK}/made_night1.fits)
run(0 "result                valid" ${MADE} --application
    -o ${WORK}/application10 ${WORK}/made10.fits)
file(STRINGS ${WORK}/application10.psv app_line
    REGEX "^! line Long\\. 248 45 00\\.0 E, Lat\\. 31 30 00\\.0 N, Alt\\. 700m, GPS$")
file(STRINGS ${WORK}/application10.psv app_tracks REGEX "\\|trk00[0-9][0-9]\\|")
list(LENGTH app_tracks app_count)
if(NOT app_line OR NOT app_count EQUAL 60)
    message(FATAL_ERROR "the application lacks its comment line or its "
        "60 named tracklet lines (${app_count})")
endif()
# The same 10 as an ordinary report carry no position of the site.
run(0 "result                valid" ${MADE} -o ${WORK}/ordinary10
    ${WORK}/made10.fits)
file(STRINGS ${WORK}/ordinary10.psv ordinary_line REGEX "Long\\.")
if(ordinary_line)
    message(FATAL_ERROR "an ordinary report states the site's position")
endif()
# Under an assigned code the report carries it, and is no application.
file(READ ${WORK}/obs_made.json obs_made)
string(REPLACE "\"submitter\"" "\"mpc_code\": \"Z99\", \"submitter\""
    obs_coded "${obs_made}")
file(WRITE ${WORK}/obs_coded.json "${obs_coded}")
run(0 "as observatory code Z99" ${OBJECTICA} report
    --observatory ${WORK}/obs_coded.json -o ${WORK}/coded ${WORK}/made1.fits)
run(fail "carries the code XXX, not 'Z99'" ${OBJECTICA} report
    --observatory ${WORK}/obs_coded.json --application
    -o ${WORK}/coded_app ${WORK}/made10.fits)
# A table from before the report's columns existed is refused.
run(fail "no table named 'KNOWN'" ${MADE} -o ${WORK}/from_sources ${WORK}/field.sources.fits)
# Posting a report. Without --send it is a rehearsal and nothing leaves.
# With it, the report goes to the test endpoint's name under a root the
# observatory file sets, here a port nothing listens on: the failure is
# said and recorded, and the contact address is in neither.
file(WRITE ${WORK}/obs_submit.json "{\"mpc\": {
  \"submit_test_root\": \"http://127.0.0.1:1\"},
  \"data\": {\"sources\": {
  \"submit.xsd\": \"file://${WORK}/server/submit.xsd\"}}}")
set(SUBMIT ${OBJECTICA} submit --observatory ${WORK}/obs_submit.json)
unset(ENV{OBJECTICA_MPC_CONTACT})
run(0 "sent                  nothing: a rehearsal. --send posts it"
    ${SUBMIT} ${WORK}/hand.psv)
run(0 "to                    http://127.0.0.1:1/submit_psv_test" ${SUBMIT}
    ${WORK}/hand.psv)
run(0 "acknowledged to       no address is set" ${SUBMIT} ${WORK}/hand.psv)
run(0 "3 observations" ${SUBMIT} ${WORK}/hand.psv)
run(fail "requires an address to acknowledge to" ${SUBMIT} --send
    ${WORK}/hand.psv)
run(fail "sent                  nothing: the report is not valid" ${SUBMIT}
    --send ${WORK}/hand_2017.psv)
run(fail "'planet' is not an object type" ${SUBMIT} --object-type planet
    ${WORK}/hand.psv)
run(fail "name a report" ${SUBMIT})
run(fail "1 report at a time" ${SUBMIT} ${WORK}/hand.psv ${WORK}/hand.psv)
run(0 "nothing has been posted" ${SUBMIT} --list)
set(ENV{OBJECTICA_MPC_CONTACT} "someone@example.org")
run(0 "the address set; it goes to the MPC with the report and is not shown"
    ${SUBMIT} ${WORK}/hand.psv)
run(0 "nothing has been posted" ${SUBMIT} --list)
execute_process(COMMAND ${SUBMIT} --send --message "a workflow test"
    ${WORK}/hand.psv RESULT_VARIABLE submit_code
    OUTPUT_VARIABLE submit_out ERROR_VARIABLE submit_err)
string(FIND "${submit_out}${submit_err}" "nothing arrived: the MPC did not answer"
    submit_said)
string(FIND "${submit_out}${submit_err}" "example.org" submit_leak)
if(submit_code EQUAL 0 OR submit_said EQUAL -1 OR NOT submit_leak EQUAL -1)
    message(FATAL_ERROR "a post to a port nothing listens on should fail, "
        "say so, and not show the address:\n${submit_out}${submit_err}")
endif()
run(0 "the MPC did not answer" ${SUBMIT} --list)
run(0 "hand.psv, " ${SUBMIT} --list)
file(GLOB_RECURSE submit_files ${WORK}/data/submissions/*)
list(LENGTH submit_files submit_count)
if(NOT submit_count EQUAL 2)
    message(FATAL_ERROR "the record should hold 2 files, the list and the "
        "text sent, and holds ${submit_count}")
endif()
foreach(f ${submit_files})
    file(READ ${f} submit_text)
    string(FIND "${submit_text}" "example.org" submit_leak)
    if(NOT submit_leak EQUAL -1)
        message(FATAL_ERROR "the contact address is in the record: ${f}")
    endif()
endforeach()
unset(ENV{OBJECTICA_MPC_CONTACT})
# The MPC's lists, fetched the same way from invented files, take the place
# of the shipped ones: under a list of catalogs without Gaia3, the file
# that was valid is not, and a code the list of observatories lacks is
# refused. The lists are then taken away again.
set(CODES "")
foreach(k RANGE 10 99)
    string(APPEND CODES "\"Z${k}\": {\"obscode\": \"Z${k}\"}, ")
endforeach()
foreach(k RANGE 10 49)
    string(APPEND CODES "\"Y${k}\": {\"obscode\": \"Y${k}\"}, ")
endforeach()
file(WRITE ${WORK}/server/obscodes.json "{${CODES}\"000\": {\"obscode\": \"000\"}}")
file(WRITE ${WORK}/server/mag-band.json "{\"response\": [
  {\"allowed\": true, \"band\": \"G\", \"deprecated\": false}]}")
file(WRITE ${WORK}/server/catalog-codes.json "{\"response\": [
  {\"ades_code\": \"Gaia9\", \"deprecated\": false}]}")
file(WRITE ${WORK}/obs_lists.json "{\"data\": {\"sources\": {
  \"mag-band.json\": \"file://${WORK}/server/mag-band.json\",
  \"catalog-codes.json\": \"file://${WORK}/server/catalog-codes.json\",
  \"obscodes.json\": \"file://${WORK}/server/obscodes.json\"}}}")
run(0 "installed: 131 observatory codes" ${OBJECTICA} data
    --observatory ${WORK}/obs_lists.json fetch lists)
run(0 "ok      catalog-codes.json   1 catalogs" ${OBJECTICA} data
    --observatory ${WORK}/obs_lists.json check lists)
run(fail "astCat 'Gaia3' is not in the MPC's list" ${REPORT}
    --check ${WORK}/hand.psv)
run(fail "(fetched from its API)" ${REPORT} --check ${WORK}/hand.psv)
string(REPLACE "XXX" "Q00" HAND_CODED "${HAND}")
file(WRITE ${WORK}/hand_coded.psv "# version=2022\n${HAND_CODED}")
run(fail "the header's code 'Q00' is not an observatory code the MPC lists"
    ${REPORT} --check ${WORK}/hand_coded.psv)
file(REMOVE ${WORK}/data/mag-band.json ${WORK}/data/catalog-codes.json
    ${WORK}/data/obscodes.json)
run(0 "result                valid" ${REPORT} --check ${WORK}/hand.psv)
# What a site can observe on a night, from the invented orbit file and the
# invented site (latitude +31.5, longitude -111.25). Object 7 is in the
# morning sky of that night at V 10, 58 degrees up; it is no near-Earth
# asteroid, so it is listed only when other orbits are asked for.
set(TARGETS ${OBJECTICA} targets --observatory ${WORK}/obs_made.json
    --orbits ${WORK}/orbits.dat --screen)
run(0 "night of              2026-11-03, at site Example Ridge" ${TARGETS}
    --date 2026-11-03)
run(0 "dark hours            2026-11-04T01:" ${TARGETS} --date 2026-11-03)
run(0 "0 numbered near-Earth asteroids in the orbit file; 0 of V 16.0 to 18.0"
    ${TARGETS} --date 2026-11-03)
run(0 "2 numbered minor planets in the orbit file" ${TARGETS}
    --date 2026-11-03 --all-orbits --brightest 5 --faintest 12)
run(0 "(7)         10.1  2026-11-04T12:49:23   58" ${TARGETS}
    --date 2026-11-03 --all-orbits --brightest 5
    --faintest 12 -o ${WORK}/targets.tsv)
run(0 "screening places (two-body motion)" ${TARGETS} --date 2026-11-03
    --all-orbits --brightest 5 --faintest 12)
# With no integration there is no Moon, and the list says so. The longest
# exposure that trails object 7 by 1 star width of 3 arcseconds at its
# 0.918 arcsecond a minute is 196 seconds; with stars 6 wide, twice that.
run(0 "Moon                  not considered: its place comes from JPL's files"
    ${TARGETS} --date 2026-11-03 --all-orbits --brightest 5 --faintest 12)
run(0 "0.92  117   196 " ${TARGETS} --date 2026-11-03 --all-orbits
    --brightest 5 --faintest 12)
run(0 "0.92  117   392 " ${TARGETS} --date 2026-11-03 --all-orbits
    --brightest 5 --faintest 12 --seeing 6)
run(0 "0.92  117    98 " ${TARGETS} --date 2026-11-03 --all-orbits
    --brightest 5 --faintest 12 --trail 0.5)
run(fail "the seeing and the trail above 0" ${TARGETS} --date 2026-11-03
    --seeing 0)
file(STRINGS ${WORK}/targets.tsv target_rows REGEX "^00007\t\\(7\\)\t10\\.")
if(NOT target_rows)
    message(FATAL_ERROR "targets -o did not list object 7")
endif()
# Nothing reaches 89 degrees, and at latitude 80 in June there is no night.
run(0 "0 of V 5.0 to 12.0 stand 89 degrees up" ${TARGETS} --date 2026-11-03
    --all-orbits --brightest 5 --faintest 12 --altitude 89)
file(READ ${WORK}/obs_made.json obs_north)
string(REPLACE "\"latitude_deg\": 31.5" "\"latitude_deg\": 80.0"
    obs_north "${obs_north}")
file(WRITE ${WORK}/obs_north.json "${obs_north}")
run(0 "none: the Sun does not get 12 degrees below the horizon"
    ${OBJECTICA} targets --observatory ${WORK}/obs_north.json
    --orbits ${WORK}/orbits.dat --screen --date 2026-06-21)
# Only the objects named: object 7 when it is named, nothing when another
# is, and a name that is no designation is refused.
run(0 "(7)         10.1  2026-11-04T12:49:23   58" ${TARGETS}
    --date 2026-11-03 --all-orbits --brightest 5 --faintest 12 --only 123,7)
run(0 "considered            2 named with --only" ${TARGETS}
    --date 2026-11-03 --all-orbits --brightest 5 --faintest 12 --only 123,7)
run(0 "0 of V 5.0 to 12.0 stand 30 degrees up" ${TARGETS}
    --date 2026-11-03 --all-orbits --brightest 5 --faintest 12 --only 123)
run(fail "'seven' is not a designation of a minor planet" ${TARGETS}
    --date 2026-11-03 --only seven)
run(fail "give the night as --date" ${TARGETS})
run(fail "give the night as --date" ${TARGETS} --date tonight)
run(fail "the observatory file has 0 sites" ${OBJECTICA} targets
    --orbits ${WORK}/orbits.dat --date 2026-11-03)
run(fail "no site 'Elsewhere'" ${TARGETS} --date 2026-11-03 --site Elsewhere)
run(fail "the faintest magnitude must be above the brightest" ${TARGETS}
    --date 2026-11-03 --faintest 10)
run(fail "unknown argument" ${TARGETS} --date 2026-11-03 --moon)
# A night's sequence for N.I.N.A. from the invented template: object 7 is
# given 1 window; its exposure is the 196 seconds above, under the
# template's 300; its window is 20 minutes of preparation and 5 frames of
# 196 + 30 seconds, 39 minutes, and asks for 12 frames.
set(NINA ${OBJECTICA} nina --observatory ${WORK}/obs_made.json
    --orbits ${WORK}/orbits.dat --screen --all-orbits --brightest 5
    --faintest 12 --template ${WORK}/nina_template.json --time-zone UTC)
file(REMOVE_RECURSE ${WORK}/nina)
file(MAKE_DIRECTORY ${WORK}/nina)
run(0 "Usage: objectica nina" ${OBJECTICA} nina --help)
run(fail "give the night as --date" ${NINA})
run(fail "name the template sequence" ${OBJECTICA} nina
    --observatory ${WORK}/obs_made.json --date 2026-11-03)
run(fail "is not a time zone" ${NINA} --date 2026-11-03
    --time-zone Nowhere/Atlantis --dry-run)
run(fail "the frames from 1 to 100" ${NINA} --date 2026-11-03 --frames 0)
run(fail "name where to write" ${NINA} --date 2026-11-03)
run(fail "is not a designation" ${NINA} --date 2026-11-03 --first seven)
run(0 "1 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run)
run(0 "  196    12" ${NINA} --date 2026-11-03 --dry-run)
run(0 "written               nothing (--dry-run)" ${NINA} --date 2026-11-03
    --dry-run --folder ${WORK}/nina)
if(EXISTS ${WORK}/nina/objectica-2026-11-03-application.json)
    message(FATAL_ERROR "nina --dry-run wrote a sequence")
endif()
run(0 "written               ${WORK}/nina/objectica-2026-11-03-application.json"
    ${NINA} --date 2026-11-03 --folder ${WORK}/nina)
if(NOT EXISTS ${WORK}/nina/objectica-2026-11-03-application.txt)
    message(FATAL_ERROR "nina wrote no plain list")
endif()
file(READ ${WORK}/nina/objectica-2026-11-03-application.json nina_text)
string(FIND "${nina_text}" "\"TargetName\": \"(7)\"" nina_at)
if(nina_at EQUAL -1)
    message(FATAL_ERROR "the sequence has no block for object 7")
endif()
run(fail "is there already; --replace replaces it" ${NINA} --date 2026-11-03
    --folder ${WORK}/nina)
run(0 "written" ${NINA} --date 2026-11-03 --folder ${WORK}/nina --replace)
# A night begun late, as a second file of the night under its own name.
# The whole night puts object 7 at 12:09 to 12:48 UTC, in dark hours that
# end at 12:49: a start of 08:00 leaves it there (on the grid counted from
# 08:00, so 12:10), one of 12:20 leaves no room for its 39 minutes.
run(0 "not before            2026-11-04T08:00:00 UTC"
    ${NINA} --date 2026-11-03 --folder ${WORK}/nina
    --not-before 2026-11-04T08:00 --label late)
if(NOT EXISTS ${WORK}/nina/objectica-2026-11-03-late.json)
    message(FATAL_ERROR "nina --label did not name the file")
endif()
file(READ ${WORK}/nina/objectica-2026-11-03-late.json nina_text)
string(FIND "${nina_text}" "\"Name\": \"objectica-2026-11-03-late\"" nina_at)
if(nina_at EQUAL -1)
    message(FATAL_ERROR "nina --label did not name the sequence")
endif()
run(0 "12:10-12:49" ${NINA} --date 2026-11-03 --dry-run
    --not-before 2026-11-04T08:00)
run(0 "0 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --not-before 2026-11-04T12:20)
run(0 "is after the dark hours end" ${NINA} --date 2026-11-03 --dry-run
    --not-before 2026-11-04T13:00)
run(fail "give --not-before as a UTC" ${NINA} --date 2026-11-03
    --dry-run --not-before tonight)
run(fail "--label takes letters" ${NINA} --date 2026-11-03
    --dry-run --label "a/b")
# The star catalog. With no GRAPPA3E folder named the plan says it did not
# look. With a folder that holds nothing, the target is left out and the
# archive that would bring its stars is named; --any-catalog plans it all
# the same. With a file for every square degree around its declination
# (which the refusal states), it is planned.
run(0 "star catalog          not checked (no GRAPPA3E folder is named)"
    ${NINA} --date 2026-11-03 --dry-run)
file(REMOVE_RECURSE ${WORK}/nina_stars)
file(MAKE_DIRECTORY ${WORK}/nina_stars)
run(0 "0 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars)
run(0 "1 target left out for want of stars within 1.0 degrees"
    ${NINA} --date 2026-11-03 --dry-run --grappa ${WORK}/nina_stars)
run(0 "the star catalog on disk has no stars for its field (not installed: GRAPPA3E_"
    ${NINA} --date 2026-11-03 --dry-run --grappa ${WORK}/nina_stars)
run(0 "1 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars --any-catalog)
run(0 "star catalog          not checked (--any-catalog)"
    ${NINA} --date 2026-11-03 --dry-run --grappa ${WORK}/nina_stars
    --any-catalog)
execute_process(COMMAND ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars OUTPUT_VARIABLE stars_out)
string(REGEX MATCH "at declination ([+-][0-9]+)" stars_at "${stars_out}")
if(NOT stars_at)
    message(FATAL_ERROR "nina did not state the declination:\n${stars_out}")
endif()
math(EXPR stars_middle "${CMAKE_MATCH_1} + 90")
foreach(stars_step RANGE -3 3)
    math(EXPR stars_dir "${stars_middle} + ${stars_step}")
    foreach(stars_cell RANGE 0 359)
        file(WRITE
            ${WORK}/nina_stars/${stars_dir}/${stars_cell}-${stars_dir} "")
    endforeach()
endforeach()
run(0 "1 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars)
run(0 "0 targets left out for want of stars within 1.0 degrees"
    ${NINA} --date 2026-11-03 --dry-run --grappa ${WORK}/nina_stars)
# --field is how far the stars must reach: with the band 3 degrees north
# gone, a field of 1 degree is still covered and one of 3.6 is not.
math(EXPR stars_far "${stars_middle} + 3")
file(REMOVE_RECURSE ${WORK}/nina_stars/${stars_far})
run(0 "1 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars)
run(0 "1 target left out for want of stars within 3.6 degrees"
    ${NINA} --date 2026-11-03 --dry-run --grappa ${WORK}/nina_stars
    --field 3.6)
file(GLOB stars_band ${WORK}/nina_stars/${stars_middle}/*)
file(REMOVE ${stars_band})
run(0 "0 of 1 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --grappa ${WORK}/nina_stars --field 0.4)
run(fail "the field above 0 to 10" ${NINA} --date 2026-11-03 --dry-run
    --field 0)
file(WRITE ${WORK}/nina/foreign.json "{\"Name\": \"my own sequence\"}")
run(fail "was not written by this command" ${NINA} --date 2026-11-03
    -o ${WORK}/nina/foreign.json --replace)
file(READ ${WORK}/nina/foreign.json foreign_text)
if(NOT foreign_text STREQUAL "{\"Name\": \"my own sequence\"}")
    message(FATAL_ERROR "nina changed a file it did not write")
endif()
run(0 "0 of 0 targets given a window" ${NINA} --date 2026-11-03 --dry-run
    --only 123)
run(fail "give KNOWN tables" ${OBJECTICA} report)
run(fail "give KNOWN tables" ${OBJECTICA} report ${WORK}/hand.psv)
run(fail "cannot be read" ${REPORT} --check ${WORK}/no_such_report.psv)
run(fail "unknown option" ${OBJECTICA} report --send)
run(fail "no data set 'weather'" ${DATA} fetch weather)
run(fail "name a set" ${DATA} fetch)
run(fail "Usage" ${DATA} remove orbits)
run(fail "not installed" ${OBJECTICA} data --dir ${WORK}/nothing check jpl)

# The database command. Nothing here reaches a server: every case stops
# before a connection is tried. The server tests are in store_test.
run(0 "objectica db init" ${OBJECTICA} db --help)
run(fail "say 'status' or 'init'" ${OBJECTICA} db)
run(fail "say 'status' or 'init'" ${OBJECTICA} db drop)
run(fail "unknown option" ${OBJECTICA} db status --force)
if(WITH_DB)
    run(fail "has no 'database' section" ${OBJECTICA} db status)
    file(WRITE ${WORK}/db_password "invented\n")
    file(CHMOD ${WORK}/db_password PERMISSIONS OWNER_READ OWNER_WRITE
        GROUP_READ)
    file(WRITE ${WORK}/observatory.json
        "{\"database\": {\"socket\": \"${WORK}/no.sock\", \"user\": \"u\", \"password_file\": \"${WORK}/db_password\"}}")
    run(fail "can be reached by others" ${OBJECTICA} db status)
    file(WRITE ${WORK}/observatory.json "{\"database\": {\"port\": 70000}}")
    run(fail "port must be from 0 to 65535" ${OBJECTICA} db status)
    file(WRITE ${WORK}/observatory.json "{}")
    run(fail "has no 'database' section" ${OBJECTICA} night --list)
else()
    run(fail "no database layer" ${OBJECTICA} db status)
    run(fail "no database layer" ${OBJECTICA} night --list)
endif()

# The review server's argument checks; none starts a server.
run(0 "/api/nights" ${OBJECTICA} serve --help)
run(fail "--tls-cert and --tls-key go together" ${OBJECTICA} serve
    --bind 0.0.0.0 --tls-cert ${WORK}/none.pem)
run(fail "--tls-cert and --tls-key go together" ${OBJECTICA} serve
    --tls-key ${WORK}/none.pem)
run(fail "--port takes a number" ${OBJECTICA} serve --port 70000)
run(fail "unknown argument" ${OBJECTICA} serve now)
if(WITH_DB)
    run(fail "has no 'database' section" ${OBJECTICA} serve)
    # Bound beyond this machine it fails the same way, before any
    # certificate is made or any port opened; a build without TLS refuses
    # it before that.
    if(WITH_TLS)
        run(fail "has no 'database' section" ${OBJECTICA} serve
            --bind 192.168.1.20)
    else()
        run(fail "cannot speak HTTPS" ${OBJECTICA} serve
            --bind 192.168.1.20)
    endif()
else()
    run(fail "no database layer" ${OBJECTICA} serve)
endif()

# Users. The argument checks reach no server.
run(0 "objectica user add <name>" ${OBJECTICA} user --help)
run(fail "say 'add <name>'" ${OBJECTICA} user)
run(fail "say 'add <name>'" ${OBJECTICA} user add)
run(fail "say 'add <name>'" ${OBJECTICA} user list extra)
run(fail "say 'add <name>'" ${OBJECTICA} user forget someone)
run(fail "unknown option" ${OBJECTICA} user list --all)
if(WITH_DB)
    run(fail "letters, digits" ${OBJECTICA} user add "two words")
    run(fail "has no 'database' section" ${OBJECTICA} user list)
else()
    run(fail "no database layer" ${OBJECTICA} user list)
endif()

# Recording a night. The argument checks reach no server.
run(0 "objectica night --run" ${OBJECTICA} night --help)
run(fail "give solved tables, or --run" ${OBJECTICA} night)
run(fail "give solved tables, or --run" ${OBJECTICA} night --list
    ${WORK}/field.sky.fits)
run(fail "go with --run" ${OBJECTICA} night --solve-only
    ${WORK}/field.sky.fits)
run(fail "go with tables, not with --run" ${OBJECTICA} night --run ${WORK}
    --known ${WORK}/known.fits)
run(fail "--jobs takes a number" ${OBJECTICA} night --run ${WORK} --jobs 0)
run(fail "unknown option" ${OBJECTICA} night --replace)

# With a test database (OBJ_TEST_DB names one ending in _test, which the
# store's own tests empty; the tests hold a lock so they never overlap):
# the tables are made, the workflow's solved table is recorded, and a
# folder holding its frame is solved and recorded by --run.
if(WITH_DB AND DEFINED ENV{OBJ_TEST_DB})
    set(spec "$ENV{OBJ_TEST_DB}")
    set(db_json "\"database\": {")
    foreach(key socket host database user)
        string(REGEX MATCH "(^|;)${key}=([^;]*)" found "${spec}")
        if(found)
            if(key STREQUAL "database")
                string(APPEND db_json "\"name\": \"${CMAKE_MATCH_2}\", ")
            else()
                string(APPEND db_json
                    "\"${key}\": \"${CMAKE_MATCH_2}\", ")
            endif()
        endif()
    endforeach()
    string(REGEX MATCH "(^|;)port=([^;]*)" found "${spec}")
    if(found)
        string(APPEND db_json "\"port\": ${CMAKE_MATCH_2}, ")
    endif()
    string(APPEND db_json "\"password_file\": \"\"}")
    string(REGEX MATCH "(^|;)password=([^;]*)" found "${spec}")
    set(ENV{OBJECTICA_DB_PASSWORD} "${CMAKE_MATCH_2}")
    file(WRITE ${WORK}/observatory.json "{${db_json}}")
    # The labels this test records under. An earlier run that was stopped
    # may have left them on record with their files gone; they are
    # forgotten before and after.
    set(night_labels "RA80.0+25.0__-_unknown-rig"
        "RA80.0+25.0_2026-03-04_-_rig-w")

    # When the store's tests ran first (they do in a full run, and leave
    # the database empty), nothing is made yet, and a command that needs
    # the tables says what to run.
    execute_process(COMMAND ${OBJECTICA} db status
        OUTPUT_VARIABLE db_state ERROR_VARIABLE db_state_err)
    if(db_state MATCHES "not made")
        run(fail "run 'objectica db init'" ${OBJECTICA} night --list)
        run(fail "run 'objectica db init'" ${OBJECTICA} night
            ${WORK}/field.sky.fits)
    endif()
    run(0 "tables                at step" ${OBJECTICA} db init)
    run(0 "tables                at step" ${OBJECTICA} db status)
    # A user is added with the password read from standard input, listed,
    # refused a second time, given another password, and removed.
    execute_process(COMMAND ${OBJECTICA} user remove workflow-user
        OUTPUT_QUIET ERROR_QUIET)
    file(WRITE ${WORK}/password.txt "an invented password\n")
    file(WRITE ${WORK}/short.txt "short\n")
    execute_process(COMMAND ${OBJECTICA} user add workflow-user
        INPUT_FILE ${WORK}/short.txt RESULT_VARIABLE code
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(code EQUAL 0 OR NOT "${err}" MATCHES "at least 10 characters")
        message(FATAL_ERROR "user add took a short password:\n${out}${err}")
    endif()
    execute_process(COMMAND ${OBJECTICA} user add workflow-user
        INPUT_FILE ${WORK}/password.txt RESULT_VARIABLE code
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT code EQUAL 0 OR NOT "${out}" MATCHES "added +workflow-user")
        message(FATAL_ERROR "user add failed:\n${out}${err}")
    endif()
    run(0 "workflow-user" ${OBJECTICA} user list)
    execute_process(COMMAND ${OBJECTICA} user add workflow-user
        INPUT_FILE ${WORK}/password.txt RESULT_VARIABLE code
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(code EQUAL 0 OR NOT "${err}" MATCHES "already")
        message(FATAL_ERROR "user add took a name twice:\n${out}${err}")
    endif()
    execute_process(COMMAND ${OBJECTICA} user password workflow-user
        INPUT_FILE ${WORK}/password.txt RESULT_VARIABLE code
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT code EQUAL 0 OR NOT "${out}" MATCHES "open sessions were closed")
        message(FATAL_ERROR "user password failed:\n${out}${err}")
    endif()
    run(0 "removed               workflow-user" ${OBJECTICA} user remove
        workflow-user)
    run(fail "there is no user" ${OBJECTICA} user remove workflow-user)

    # A folder that does not hold the pages stops the server before it
    # listens.
    run(fail "no index.html there" ${OBJECTICA} serve --port 0
        --pages ${WORK}/dark)
    foreach(label ${night_labels})
        execute_process(COMMAND ${OBJECTICA} night --forget ${label}
            OUTPUT_QUIET ERROR_QUIET)
    endforeach()
    run(fail "no night is on record as" ${OBJECTICA} night --forget
        "RA80.0+25.0__-_unknown-rig")
    run(0 "frames                1, 1 with a plate solution" ${OBJECTICA}
        night --frames ${WORK} ${WORK}/field.sky.fits)
    run(0 "known objects         not measured" ${OBJECTICA}
        night --frames ${WORK} ${WORK}/field.sky.fits)
    run(0 "frames found on disk  1 of 1" ${OBJECTICA}
        night --frames ${WORK} ${WORK}/field.sky.fits)
    # Other nights may be on record in a database that is used by hand
    # too, so only this night's files are looked for in what is said.
    execute_process(COMMAND ${OBJECTICA} night --check
        OUTPUT_VARIABLE checked ERROR_VARIABLE checked_err)
    if(NOT checked MATCHES "files on record +[0-9]+ tables")
        message(FATAL_ERROR "night --check said nothing of tables:\n"
            "${checked}${checked_err}")
    endif()
    if(checked MATCHES "workflow_test")
        message(FATAL_ERROR "night --check found a fault in a file just "
            "recorded:\n${checked}")
    endif()
    # The table edited after recording is noticed, and put back.
    file(COPY ${WORK}/field.sky.fits DESTINATION ${WORK}/keep)
    file(APPEND ${WORK}/field.sky.fits "x")
    run(fail "table       changed: ${WORK}/field.sky.fits" ${OBJECTICA}
        night --check)
    file(COPY ${WORK}/keep/field.sky.fits DESTINATION ${WORK})
    run(0 "(replacing its earlier record)" ${OBJECTICA}
        night ${WORK}/field.sky.fits)
    run(0 "frames found on disk  0 of 1" ${OBJECTICA}
        night ${WORK}/field.sky.fits)
    run(0 "     1      1       -" ${OBJECTICA} night --list)
    run(fail "could not open" ${OBJECTICA} night
        ${WORK}/no_such_table.sky.fits)

    # Tables of 2 nights are 2 sequences and are refused together. With a
    # site that every frame is taken to be at, a frame's night follows from
    # its time; the same table 3 days later belongs to another night.
    file(WRITE ${WORK}/observatory.json "{${db_json}, \"sites\": [{\"name\": \"Invented Hill\", \"latitude_deg\": 25.0, \"longitude_deg\": -100.0, \"elevation_m\": 500.0, \"match_tolerance_deg\": 0.05}], \"rigs\": [{\"name\": \"rig-w\", \"site\": \"Invented Hill\", \"match\": {\"focal_min_mm\": 1, \"focal_max_mm\": 100000}, \"time\": {\"source\": \"start_plus_half\", \"delay_s\": 0.0, \"clock\": \"unknown\"}}]}")
    run(0 "" ${PLANT_KNOWN} retime ${WORK}/field.sky.fits
        ${WORK}/later.sky.fits 259200)
    run(0 "recorded" ${OBJECTICA} night ${WORK}/later.sky.fits)
    run(fail "the frames belong to 2 sequences" ${OBJECTICA} night
        ${WORK}/field.sky.fits ${WORK}/later.sky.fits)
    file(WRITE ${WORK}/observatory.json "{${db_json}}")

    # --run: the folder's frame is solved by a run of this program, with
    # the options handed through, and recorded.
    file(MAKE_DIRECTORY ${WORK}/run_frames)
    file(COPY ${WORK}/field.fits DESTINATION ${WORK}/run_frames)
    set(night_solve --solve-option --cache --solve-option ${FIELD_CACHE}
        --solve-option --search --solve-option 0.1
        --solve-option --gain --solve-option 0.25)
    run(0 "solved                1 of 1 frames" ${OBJECTICA} night
        --run ${WORK}/run_frames --work ${WORK}/run_work --solve-only
        --jobs 2 ${night_solve})
    if(NOT EXISTS ${WORK}/run_work/tables/field.sky.fits)
        message(FATAL_ERROR "night --run wrote no table")
    endif()
    if(NOT EXISTS ${WORK}/run_work/logs/field.txt)
        message(FATAL_ERROR "night --run kept no log")
    endif()
    # Without the options the solve has no catalog to use: the frame is
    # recorded as not solved, with the reason solve gave.
    run(0 "not solved          field.fits: objectica solve: " ${OBJECTICA}
        night --run ${WORK}/run_frames --work ${WORK}/run_work
        --solve-only)
    run(fail "no .fits or .fit frame" ${OBJECTICA} night
        --run ${WORK}/run_work/logs)
    run(0 "its files were not touched" ${OBJECTICA} night --forget
        "RA80.0+25.0__-_unknown-rig")
    run(0 "forgotten" ${OBJECTICA} night --forget
        "RA80.0+25.0_2026-03-04_-_rig-w")
    if(NOT EXISTS ${WORK}/field.sky.fits)
        message(FATAL_ERROR "night --forget removed a file")
    endif()
    unset(ENV{OBJECTICA_DB_PASSWORD})
    file(WRITE ${WORK}/observatory.json "{}")
endif()

file(REMOVE_RECURSE ${WORK})
