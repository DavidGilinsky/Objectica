// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          solve.hpp
// Purpose:       The plate solution of a frame: its measured sources matched
//                to reference stars, and the fit between them, linear with
//                polynomial distortion as far as the stars show it.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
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
    int max_rounds = 30;
    // The order of the distortion polynomial: 2 to 5, or 1 for none. It
    // is lowered when the clean stars number under `stars_per_term` for
    // each term of the polynomial, or when they leave more than
    // 9 - `min_cells` of the frame's 9 parts (3 by 3) empty, since a
    // polynomial is not to be trusted where no star held it.
    int distortion_order = 3;
    double stars_per_term = 5.0;
    int min_cells = 7;
    // A polynomial of higher order is less sure of itself wherever stars
    // are thin, the corners above all, so no more of it is fitted than
    // the stars call for: the order used is the lowest that fits them as
    // well as any order up to the one asked for, within what chance
    // would make of the difference. False fits the order asked for
    // whenever the stars can hold it.
    bool order_by_evidence = true;
    // Refusals. The unexplained scatter may not pass this many pixels;
    // the fitted scale must be within the guess's tolerance; and of the
    // `verify_sources` brightest sources this share must be on a star.
    double max_unexplained_pixels = 0.25;
    double min_bright_share = 0.5;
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
    Sky_wcs wcs;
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
    // the residuals. Distortion the polynomial does not follow shows up
    // here.
    double unexplained_arcsec = 0.0;
    // The distortion: the order asked for, the order fitted (1 is none),
    // why if they differ, the farthest it moves any pixel, and the worst
    // error of the reverse polynomials written for other software.
    int order_asked = 0;
    int order_used = 0;
    std::string order_reason;
    double distortion_pixels = 0.0;
    double reverse_error_pixels = 0.0;
    // Of the brightest sources, how many were tried and how many are on a
    // catalog star.
    int bright_tried = 0;
    int bright_matched = 0;
    // The solution's own uncertainty: the covariance of the polynomial's
    // coefficients, for pixel offsets in units of `fit_unit`. Use
    // solution_sigma_arcsec.
    std::vector<double> covariance;
    double fit_unit = 1.0;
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
// it to a fit about the frame's middle: a linear matrix with SIP
// distortion, of an order no higher than the options ask and lowered when
// the stars cannot hold it or do not show it.
// Never throws for a frame it cannot solve: `solved` is false and `reason`
// says why.
Plate_solution solve_plate(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, int width, int height,
    const Solve_hint &hint, const Solve_options &options);

// What the solution itself is uncertain by at a pixel, in arcseconds in
// each coordinate: how well the reference stars pin the fit down there.
// It does not include the star catalog's own errors or anything the
// polynomial cannot follow.
double solution_sigma_arcsec(const Plate_solution &solution, double x,
    double y);

}  // namespace objectica
