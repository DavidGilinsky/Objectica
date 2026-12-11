// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve.hpp
// Purpose:       The plate solution of a frame: its measured sources matched
//                to reference stars, and the linear fit between them.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "measure.hpp"
#include "projection.hpp"
#include "reference_catalog.hpp"

namespace objectica {

// The starting guess. The pixel scale is required: without it no triangle
// can be pruned, and the frame is reported unsolved.
struct Solve_hint {
    double ra_deg = 0.0;            // field center
    double dec_deg = 0.0;
    double scale_arcsec = 0.0;      // per pixel
    double scale_tolerance = 0.03;  // as a fraction
    std::optional<double> rotation_deg;     // as wcs_rotation_deg
    double rotation_tolerance_deg = 5.0;
    std::optional<bool> mirrored;           // as wcs_mirrored
    std::string source;             // where the guess came from, in words
};

struct Solve_options {
    // How many of the brightest sources go into the triangles. The catalog
    // list is this long times the area it covers over the frame's, times
    // `catalog_factor`, since the 2 lists do not rank stars alike.
    int bright_sources = 60;
    double catalog_factor = 1.5;
    int catalog_most = 300;
    double ratio_tolerance = 0.005;
    // The first test of a transformation uses this many bright sources.
    int verify_sources = 300;
    // A solution needs this many matched stars, and this many times what
    // chance alone would match within the final radius.
    int min_matches = 12;
    double chance_factor = 10.0;
    // A source is matched to a star within this many times what is
    // expected of it: its own uncertainty and the scatter the fit leaves
    // unexplained, added in quadrature. The radius never falls below
    // `min_radius`.
    double clip = 3.0;
    double min_radius_arcsec = 0.3;
    // The unexplained scatter is measured each round from the stars
    // fitted, and is never taken as less than this.
    double floor_arcsec = 0.05;
    int max_rounds = 20;
};

struct Star_residual {
    int source = 0;         // index into the sources given
    int star = 0;           // index into the stars given
    // Measured position less catalog position, arcseconds on the sky.
    double d_ra_arcsec = 0.0;
    double d_dec_arcsec = 0.0;
    bool used = false;      // took part in the fit
};

struct Plate_solution {
    bool solved = false;
    std::string reason;             // when not solved, why
    Linear_wcs wcs;
    double scale_arcsec = 0.0;
    double rotation_deg = 0.0;
    bool mirrored = false;
    int stars_matched = 0;          // sources with a catalog star within
                                    // the final radius
    int stars_used = 0;             // of those, clean ones the fit used
    double rms_ra = 0.0;            // of the stars used, arcseconds
    double rms_dec = 0.0;
    // What the fit leaves unexplained however well a star is measured:
    // the scatter that, added to each star's own uncertainty, accounts for
    // the residuals. Distortion not yet fitted shows up here.
    double unexplained_arcsec = 0.0;
    double match_radius_arcsec = 0.0;   // for a perfectly measured source
    double chance_matches = 0.0;    // what chance alone would match
    int rounds = 0;
    std::vector<Star_residual> residuals;
    std::string hint_source;
    double hint_offset_arcsec = 0.0;    // solved center from the guess
    // How the match was found.
    int sources_in_triangles = 0;
    int stars_in_triangles = 0;
    long triangle_pairs = 0;
    int votes = 0;                  // for the transformation taken
    int votes_next = 0;             // for the best other one
    int candidates_tried = 0;
};

// Matches the sources of a frame `width` by `height` pixels to the stars,
// which must already be at the frame's date and should cover the frame and
// the guess's uncertainty, brightest first. Finds the transformation by
// triangles, confirms it by how many sources land on a star, and refines
// it to a linear fit about the frame's middle. Distortion is not fitted.
// Never throws for a frame it cannot solve: `solved` is false and `reason`
// says why.
Plate_solution solve_plate(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, int width, int height,
    const Solve_hint &hint, const Solve_options &options);

}  // namespace objectica
