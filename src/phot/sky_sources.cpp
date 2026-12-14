// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          sky_sources.cpp
// Purpose:       A solved frame's sources on the sky: each one's position
//                and magnitude with uncertainties that the frame's own
//                reference stars have checked, and that check itself.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "sky_sources.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace objectica {

namespace {

constexpr double k_mag_per_relative = 1.0857362047581294;

// What a source's own fit says of its place on the sky, as variances in
// each coordinate, arcseconds squared: the pixel uncertainties taken
// through the solution's matrix. The distortion changes the matrix by a
// part in a thousand or so across a frame, which an uncertainty does not
// notice.
void
sky_variance(const Linear_wcs &wcs, const Source &s, double &var_ra,
    double &var_dec)
{
    const double j11 = wcs.cd11 * 3600.0;
    const double j12 = wcs.cd12 * 3600.0;
    const double j21 = wcs.cd21 * 3600.0;
    const double j22 = wcs.cd22 * 3600.0;
    const double xx = s.sigma_x * s.sigma_x;
    const double yy = s.sigma_y * s.sigma_y;
    const double rho = std::isfinite(s.rho) ? s.rho : 0.0;
    const double xy = rho * s.sigma_x * s.sigma_y;
    var_ra = j11 * j11 * xx + j12 * j12 * yy + 2.0 * j11 * j12 * xy;
    var_dec = j21 * j21 * xx + j22 * j22 * yy + 2.0 * j21 * j22 * xy;
    var_ra = std::max(var_ra, 0.0);
    var_dec = std::max(var_dec, 0.0);
}

// True for a measured source with a finite position and finite position
// uncertainties.
bool
has_position(const Source &s)
{
    return (s.flags & k_src_not_measured) == 0 && std::isfinite(s.x) &&
        std::isfinite(s.y) && std::isfinite(s.sigma_x) &&
        std::isfinite(s.sigma_y);
}

// A card holding a number, written with 6 decimals.
Card
number_card(const std::string &key, double value, const std::string &comment)
{
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.6f", value);
    Card card;
    card.key = key;
    card.value = buffer;
    card.comment = comment;
    return card;
}

// A card holding a whole number.
Card
count_card(const std::string &key, int value, const std::string &comment)
{
    Card card;
    card.key = key;
    card.value = std::to_string(value);
    card.comment = comment;
    return card;
}

// Replaces the values and unit of the column of that name, or adds the
// column when the table has none.
void
set_column(Fits_table &table, const std::string &name,
    const std::string &unit, std::vector<double> values)
{
    for (Table_column &column : table.columns) {
        if (column.name == name) {
            column.unit = unit;
            column.integer = false;
            column.values = std::move(values);
            return;
        }
    }
    Table_column column;
    column.name = name;
    column.unit = unit;
    column.values = std::move(values);
    table.columns.push_back(std::move(column));
}

}  // namespace

// Gathers the residual and the claimed uncertainty of each star used, in
// each coordinate and in magnitude, and fits an error model to each set.
Frame_errors
check_frame_errors(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, const Plate_solution &solution,
    const Zero_point &zero, const Error_model_options &options)
{
    Frame_errors out;
    std::vector<double> residual;
    std::vector<double> claimed;
    if (solution.solved) {
        for (const Star_residual &r : solution.residuals) {
            if (!r.used) {
                continue;
            }
            const Source &s = sources[static_cast<std::size_t>(r.source)];
            const Reference_star &star =
                stars[static_cast<std::size_t>(r.star)];
            double var_ra = 0.0;
            double var_dec = 0.0;
            sky_variance(solution.wcs.linear, s, var_ra, var_dec);
            double own = solution_sigma_arcsec(solution, s.x, s.y);
            if (!std::isfinite(own)) {
                own = 0.0;
            }
            const double cat_ra = 1.0e-3 * star.sigma_ra_mas;
            const double cat_dec = 1.0e-3 * star.sigma_dec_mas;
            residual.push_back(r.d_ra_arcsec);
            claimed.push_back(std::sqrt(var_ra + own * own +
                (std::isfinite(cat_ra) ? cat_ra * cat_ra : 0.0)));
            residual.push_back(r.d_dec_arcsec);
            claimed.push_back(std::sqrt(var_dec + own * own +
                (std::isfinite(cat_dec) ? cat_dec * cat_dec : 0.0)));
        }
    }
    // 2 residuals from each star: the counts asked for are of stars.
    Error_model_options doubled = options;
    doubled.min_count *= 2;
    doubled.min_count_floor *= 2;
    out.position = fit_error_model(residual, claimed, doubled);

    residual.clear();
    claimed.clear();
    if (zero.fitted) {
        for (const Star_magnitude &m : zero.stars) {
            if (m.used) {
                residual.push_back(m.d_mag);
                claimed.push_back(std::hypot(m.sigma_mag,
                    zero.sigma_zero_point));
            }
        }
    }
    out.brightness = fit_error_model(residual, claimed, options);
    return out;
}

// Fills each source's sky position, uncertainties and magnitude, then
// marks the sources the solution matched to a star.
std::vector<Sky_source>
sky_sources(const std::vector<Source> &sources,
    const std::vector<Reference_star> &stars, const Plate_solution &solution,
    const Zero_point &zero, const Frame_errors &errors)
{
    const double nan = std::nan("");
    std::vector<Sky_source> out(sources.size());
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const Source &s = sources[i];
        Sky_source &sky = out[i];
        sky.ra_deg = nan;
        sky.dec_deg = nan;
        sky.sigma_ra_arcsec = nan;
        sky.sigma_dec_arcsec = nan;
        sky.mag = nan;
        sky.sigma_mag = nan;
        sky.star_g = nan;
        sky.d_ra_arcsec = nan;
        sky.d_dec_arcsec = nan;
        if (!solution.solved || !has_position(s)) {
            continue;
        }
        pixel_to_sky(solution.wcs, s.x, s.y, sky.ra_deg, sky.dec_deg);
        double var_ra = 0.0;
        double var_dec = 0.0;
        sky_variance(solution.wcs.linear, s, var_ra, var_dec);
        double own = solution_sigma_arcsec(solution, s.x, s.y);
        if (!std::isfinite(own)) {
            own = 0.0;
        }
        sky.sigma_ra_arcsec =
            std::hypot(errors.position.apply(std::sqrt(var_ra)), own);
        sky.sigma_dec_arcsec =
            std::hypot(errors.position.apply(std::sqrt(var_dec)), own);
        if (zero.fitted && s.flux > 0.0 && s.sigma_flux > 0.0 &&
            std::isfinite(s.flux) && std::isfinite(s.sigma_flux)) {
            sky.mag = zero.zero_point - 2.5 * std::log10(s.flux);
            sky.sigma_mag = std::hypot(errors.brightness.apply(
                k_mag_per_relative * s.sigma_flux / s.flux),
                zero.sigma_zero_point);
        }
    }
    if (solution.solved) {
        for (const Star_residual &r : solution.residuals) {
            Sky_source &sky = out[static_cast<std::size_t>(r.source)];
            sky.on_star = true;
            sky.star_g = stars[static_cast<std::size_t>(r.star)].g_mag;
            sky.d_ra_arcsec = r.d_ra_arcsec;
            sky.d_dec_arcsec = r.d_dec_arcsec;
        }
    }
    return out;
}

// Sets the 9 sky columns from the list, 1 value for each source.
void
add_sky_columns(Fits_table &table, const std::vector<Sky_source> &sky)
{
    const char *k_names[] = {"RA", "DEC", "SIGMA_RA", "SIGMA_DEC", "MAG",
        "SIGMA_MAG", "STAR_G", "STAR_DRA", "STAR_DDEC"};
    const char *k_units[] = {"deg", "deg", "arcsec", "arcsec", "mag", "mag",
        "mag", "arcsec", "arcsec"};
    for (int c = 0; c < 9; ++c) {
        std::vector<double> values;
        values.reserve(sky.size());
        for (const Sky_source &s : sky) {
            const double fields[] = {s.ra_deg, s.dec_deg, s.sigma_ra_arcsec,
                s.sigma_dec_arcsec, s.mag, s.sigma_mag, s.star_g,
                s.d_ra_arcsec, s.d_dec_arcsec};
            values.push_back(fields[c]);
        }
        set_column(table, k_names[c], k_units[c], std::move(values));
    }
}

// 4 cards for the position check and 4 for the brightness check, each
// group only if that check was made.
std::vector<Card>
frame_error_cards(const Frame_errors &errors)
{
    std::vector<Card> cards;
    if (errors.position.checked) {
        cards.push_back(number_card("OBJPSCAL", errors.position.scale,
            "position uncertainties multiplied by this"));
        cards.push_back(number_card("OBJPFLOR", errors.position.floor,
            "and this added in quadrature, arcsec"));
        cards.push_back(number_card("OBJPRAT", errors.position.ratio_before,
            "star residual over claim before; 1 is right"));
        cards.push_back(count_card("OBJPN", errors.position.count / 2,
            "stars the position check used"));
    }
    if (errors.brightness.checked) {
        cards.push_back(number_card("OBJMSCAL", errors.brightness.scale,
            "magnitude uncertainties multiplied by this"));
        cards.push_back(number_card("OBJMFLOR", errors.brightness.floor,
            "and this added in quadrature, mag"));
        cards.push_back(number_card("OBJMRAT",
            errors.brightness.ratio_before,
            "star residual over claim before; 1 is right"));
        cards.push_back(count_card("OBJMN", errors.brightness.count,
            "stars the brightness check used"));
    }
    return cards;
}

// True for 1 of the 8 keywords of the check.
bool
is_frame_error_key(const std::string &key)
{
    static const char *k_keys[] = {"OBJPSCAL", "OBJPFLOR", "OBJPRAT",
        "OBJPN", "OBJMSCAL", "OBJMFLOR", "OBJMRAT", "OBJMN"};
    for (const char *k : k_keys) {
        if (key == k) {
            return true;
        }
    }
    return false;
}

}  // namespace objectica
