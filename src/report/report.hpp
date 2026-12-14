// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/report.hpp
// Purpose:       From measured positions of known objects to an ADES file:
//                which positions go in, how each is printed, the header
//                from the observer's own file, and the extra rules of an
//                observatory code application.
// Created:       2026-12-12
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Sources, saved under evidence/mpc/ and quoted in the research report
// under evidence/m3/mpc/ (sections 5 to 10):
//   - Times are UTC at mid-exposure. rmsRA and rmsDec are 1 sigma in
//     arcseconds, rmsRA with the cosine of declination in it; they carry 2
//     significant figures and positions carry "DP = CEILING(1 -
//     LOG10(SIGMA))" decimals (ADES description).
//   - The band reported "is the same as that of the reference star
//     magnitudes", and photCat names their catalog.
//   - "Three to five observations of each object from each night", and
//     "Reporting more than five measurements in a single night is
//     generally not useful" (the MPC's page on observatory codes).
//   - The code application: at least 10 numbered near-Earth asteroids,
//     each fainter than magnitude 16, each on 2 nights, at least 1
//     magnitude an object a night, code XXX, and a comment line "Long. 123
//     45 67.8 E, Lat. 12 34 56.7 N, Alt. 123m, Google Earth".
//
// Choices made here and not by a source: at most 5 positions an object a
// night are reported, spread evenly through the night's track; an object
// with fewer than 3 on a night is left out; "fainter than 16" is judged on
// the predicted V magnitude; the longitude in the comment line is east,
// 0 to 360, as in the MPC's example; an uncertainty under 0.001 arcsecond
// is printed as 0.001; a trailed image whose position was fitted as a
// star is left out unless asked for, because its uncertainty along the
// motion is understated.
#pragma once

#include <string>
#include <vector>

#include "ades.hpp"
#include "ades_check.hpp"
#include "fits_file.hpp"
#include "observatory.hpp"
#include "utc_time.hpp"

namespace objectica {

// 1 measured position of a known object, as 'known --measure -o' records
// it. Angles in degrees, uncertainties in arcseconds on the sky, times
// UTC at mid-exposure.
struct Report_position {
    std::string packed;         // the MPC's packed designation
    std::string frame;
    std::string rig;
    std::string catalog;        // the MPC's name of the star catalog
    // The band of the magnitude scale as the solution names it,
    // "Gaia G".
    std::string band;
    Utc_time when;
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double sigma_ra_arcsec = 0.0;
    double sigma_dec_arcsec = 0.0;
    double mag = 0.0;           // NaN when there is none
    double sigma_mag = 0.0;
    double exposure_s = 0.0;    // NaN when unknown
    double rms_fit_arcsec = 0.0;    // of the plate solution; NaN if unknown
    long stars = 0;             // reference stars in the solution; 0 unknown
    double predicted_v = 0.0;   // NaN when unknown
    bool near_earth = false;
    bool numbered = false;
    bool suspect_time = false;
    // The image: how far the object moved during the exposure (its rate
    // times the exposure; NaN when either is unknown), the stars' width
    // in the frame (NaN when unknown), and whether the position comes
    // from a fit of that trail or of a star's shape.
    double trail_arcsec = 0.0;
    double seeing_arcsec = 0.0;
    bool fitted_as_trail = false;
    int night = 0;              // set by select_positions
};

// The positions a KNOWN table holds that were found, kept and judged.
// Throws std::runtime_error when the table lacks a column, which a table
// written before this version does.
std::vector<Report_position> positions_from_known(const Fits_table &table,
    const std::string &path);

struct Report_options {
    int least_per_night = 3;
    int most_per_night = 5;     // 0 for no limit
    bool suspect_times = false; // report positions whose time is suspect
    // Report positions of trailed images that were fitted as stars.
    bool star_fits = false;
    int time_decimals = 2;
};

// True when the object moved at least half a star width during the
// exposure, or at least 1 arcsecond where the stars' width is unknown.
// Measured (design-known-objects.md, section 13): fitted as stars, such
// images' positions scatter 1.9 times their claimed uncertainty along the
// motion, and shorter ones 1.2 times. The MPC's note for it is 't',
// "Trailed image".
bool is_trailed_image(const Report_position &position);

struct Report_selection {
    std::vector<Report_position> kept;      // by object, then time
    std::vector<std::string> notes;         // what was left out, and why
    long suspect_dropped = 0;
    long star_fits_dropped = 0;     // trailed images fitted as stars
    long star_fits_kept = 0;        // the same, let in by star_fits
    long nights = 0;
};

// Nights are told apart by gaps of more than 12 hours between positions,
// over all objects together.
Report_selection select_positions(std::vector<Report_position> positions,
    const Report_options &options);

// The MPC's code for the band a solution's brightness scale is in: "G"
// for "Gaia G" (the MPC's band list: "G Gaia G"). Throws
// std::runtime_error for a scale Objectica has no code for, so that no
// magnitude goes out under a guessed band.
std::string mpc_band(const std::string &scale);

// The comment line a code application needs, from a site and the words
// for where its position came from.
std::string application_comment(const Site &site,
    const std::string &source);

// The file, 1 block for each rig. Throws std::runtime_error naming what
// the observatory file lacks (the submitter, a rig's telescope, the
// site of a rig in an application). `software` goes in the header as the
// program that measured, as "Objectica 0.3.0".
Ades_file build_ades(const std::vector<Report_position> &kept,
    const Observatory &observatory, const Report_options &options,
    bool application, const std::string &software);

// Where 1 object stands toward a code application.
struct Application_object {
    std::string packed;
    bool numbered = false;
    bool near_earth = false;
    double predicted_v = 0.0;       // the brightest it is predicted; NaN
                                    // when unknown
    std::vector<long> positions;    // on each night it has any, in order
    bool qualifies = false;         // meets every rule
    // It meets every rule but the 2 nights: 1 good night is in hand, and
    // another like it would make it qualify.
    bool needs_a_night = false;
};

// The extra rules of a code application, judged on the positions and the
// file built from them. With `progress` given, it is filled with 1 entry
// an object, in the order of the positions.
std::vector<Ades_finding> check_application(const Ades_file &file,
    const std::vector<Report_position> &kept,
    std::vector<Application_object> *progress = nullptr);

}  // namespace objectica
