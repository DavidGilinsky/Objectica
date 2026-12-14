// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sky_sources.hpp
// Purpose:       A solved frame's sources on the sky: each one's position
//                and magnitude with uncertainties that the frame's own
//                reference stars have checked, and that check itself.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

#include "error_model.hpp"
#include "fits_file.hpp"
#include "measure.hpp"
#include "reference_catalog.hpp"
#include "solve.hpp"
#include "zero_point.hpp"

namespace objectica {

// How the frame's claimed uncertainties compare with the errors its
// reference stars show. Positions in arcseconds, in each coordinate;
// brightness in magnitudes.
struct Frame_errors {
    Error_model position;
    Error_model brightness;
};

// The residuals of the stars the plate solution was fitted to, against
// what was claimed for each: the source's own fit, the catalog's
// uncertainty at the frame's date, and the solution's at that pixel. And
// the same for the stars the brightness scale was fitted to.
Frame_errors check_frame_errors(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, const Plate_solution &solution,
    const Zero_point &zero, const Error_model_options &options);

struct Sky_source {
    double ra_deg = 0.0;            // not-a-number if not measured
    double dec_deg = 0.0;
    // Total uncertainty on the sky in each coordinate, arcseconds: the
    // source's own fit as the frame's check corrects it, and the plate
    // solution's at that pixel. The catalog's own errors are not in it.
    double sigma_ra_arcsec = 0.0;
    double sigma_dec_arcsec = 0.0;
    // On the frame's brightness scale at its pivot color, as a sunlit
    // body would be given; a star of another color is off by the color
    // term. Not-a-number without a scale or a flux above 0.
    double mag = 0.0;
    double sigma_mag = 0.0;
    // The catalog star the source is on, if any: its G magnitude and the
    // source's position less the star's, arcseconds.
    bool on_star = false;
    double star_g = 0.0;
    double d_ra_arcsec = 0.0;
    double d_dec_arcsec = 0.0;
};

// Every source's place on the sky, uncertainties and magnitude, 1 for
// each source in the order given. A source with no measured position,
// and every source of an unsolved frame, has not-a-number throughout. A
// source the solution matched also gets its star's G and its residual.
std::vector<Sky_source> sky_sources(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, const Plate_solution &solution,
    const Zero_point &zero, const Frame_errors &errors);

// The sky columns, added to a source table: RA, DEC, SIGMA_RA, SIGMA_DEC,
// MAG, SIGMA_MAG, STAR_G, STAR_DRA, STAR_DDEC. Columns of those names
// already there are replaced.
void add_sky_columns(Fits_table &table, const std::vector<Sky_source> &sky);

// The check as FITS header cards, and the test for a keyword of one.
std::vector<Card> frame_error_cards(const Frame_errors &errors);
// True for a keyword frame_error_cards writes.
bool is_frame_error_key(const std::string &key);

}  // namespace objectica
