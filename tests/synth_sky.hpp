// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          synth_sky.hpp
// Purpose:       An invented star field and the sources a frame of known
//                plate solution would show of it, for the solver's tests.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "measure.hpp"
#include "projection.hpp"
#include "reference_catalog.hpp"

namespace synth {

// Stars spread evenly over a cone, faint ones more numerous than bright,
// brightest first.
inline std::vector<objectica::Reference_star>
make_stars(std::mt19937 &rng, double ra_deg, double dec_deg,
    double radius_deg, int count)
{
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<objectica::Reference_star> stars;
    for (int i = 0; i < count; ++i) {
        const double r = radius_deg * std::sqrt(unit(rng));
        const double a = 6.283185307179586 * unit(rng);
        objectica::Reference_star s;
        s.source_id = 1000 + i;
        objectica::tan_deproject(ra_deg, dec_deg, r * std::cos(a),
            r * std::sin(a), s.ra_deg, s.dec_deg);
        s.sigma_ra_mas = 0.5;
        s.sigma_dec_mas = 0.5;
        // From 8 to 19, with the count tripling about every magnitude.
        s.g_mag = 19.0 + std::log(unit(rng) * (1.0 - 6.0e-6) + 6.0e-6) /
            std::log(3.0);
        s.bp_mag = s.g_mag + 0.4;
        s.rp_mag = s.g_mag - 0.5;
        stars.push_back(s);
    }
    std::sort(stars.begin(), stars.end(),
        [](const objectica::Reference_star &a,
        const objectica::Reference_star &b) {
            return a.g_mag < b.g_mag;
        });
    return stars;
}

// A plate solution from familiar terms, with the tangent point at the
// frame's middle.
inline objectica::Linear_wcs
make_wcs(double ra_deg, double dec_deg, int width, int height,
    double scale_arcsec, double rotation_deg, bool mirrored)
{
    const double t = rotation_deg * 3.14159265358979323846 / 180.0;
    const double s = scale_arcsec / 3600.0;
    objectica::Linear_wcs wcs;
    wcs.crval_ra = ra_deg;
    wcs.crval_dec = dec_deg;
    wcs.crpix_x = 0.5 * (width - 1);
    wcs.crpix_y = 0.5 * (height - 1);
    // The y axis points `rotation` east of north; the x axis is a quarter
    // turn clockwise from it on an unmirrored frame.
    wcs.cd12 = s * std::sin(t);
    wcs.cd22 = s * std::cos(t);
    wcs.cd11 = (mirrored ? 1.0 : -1.0) * s * std::cos(t);
    wcs.cd21 = (mirrored ? -1.0 : 1.0) * s * std::sin(t);
    return wcs;
}

struct Frame_options {
    double faintest = 17.5;         // stars fainter are not detected
    double missed = 0.05;           // share of the rest not detected
    int false_sources = 150;        // sources that are no star
    int saturated = 15;             // the brightest, poorly placed
    double bright_sigma = 0.02;     // pixels, for the brightest stars
    double faint_sigma = 0.30;      // pixels, at `faintest`
};

// What the frame shows: each star's place under the solution, with the
// error its brightness gives. `truth` gets the star behind each source, or
// -1.
inline std::vector<objectica::Source>
make_sources(std::mt19937 &rng,
    const std::vector<objectica::Reference_star> &stars,
    const objectica::Sky_wcs &wcs, int width, int height,
    const Frame_options &options, std::vector<int> *truth = nullptr)
{
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> normal(0.0, 1.0);
    std::vector<objectica::Source> sources;
    int seen = 0;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        double x = 0.0;
        double y = 0.0;
        if (stars[i].g_mag > options.faintest ||
            !objectica::sky_to_pixel(wcs, stars[i].ra_deg, stars[i].dec_deg,
            x, y) || x < 2.0 || y < 2.0 || x > width - 3.0 ||
            y > height - 3.0) {
            continue;
        }
        ++seen;
        if (unit(rng) < options.missed) {
            continue;
        }
        objectica::Source s;
        // The error grows with faintness as the noise of a faint star's
        // fit does: tenfold in 5 magnitudes at least.
        double sigma = options.faint_sigma * std::pow(10.0,
            -0.4 * (options.faintest - stars[i].g_mag));
        sigma = std::max(sigma, options.bright_sigma);
        if (seen <= options.saturated) {
            s.flags |= objectica::k_src_saturated;
            sigma = 0.5;
        }
        s.x = x + sigma * normal(rng);
        s.y = y + sigma * normal(rng);
        s.sigma_x = sigma;
        s.sigma_y = sigma;
        // The camera's band is not the catalog's: 0.2 magnitude of
        // scatter between the 2 rankings.
        s.flux = std::pow(10.0,
            -0.4 * (stars[i].g_mag + 0.2 * normal(rng) - 25.0));
        s.sigma_flux = std::sqrt(s.flux);
        s.peak_snr = 10.0;
        s.fwhm = 3.0;
        sources.push_back(s);
        if (truth != nullptr) {
            truth->push_back(static_cast<int>(i));
        }
    }
    for (int i = 0; i < options.false_sources; ++i) {
        objectica::Source s;
        s.x = 2.0 + unit(rng) * (width - 5.0);
        s.y = 2.0 + unit(rng) * (height - 5.0);
        s.sigma_x = options.faint_sigma;
        s.sigma_y = options.faint_sigma;
        s.flux = std::pow(10.0,
            -0.4 * (options.faintest - 2.0 * unit(rng) - 25.0));
        s.sigma_flux = std::sqrt(s.flux);
        s.peak_snr = 4.5;
        s.fwhm = 3.0;
        sources.push_back(s);
        if (truth != nullptr) {
            truth->push_back(-1);
        }
    }
    return sources;
}

// The same for a solution with no distortion.
inline std::vector<objectica::Source>
make_sources(std::mt19937 &rng,
    const std::vector<objectica::Reference_star> &stars,
    const objectica::Linear_wcs &wcs, int width, int height,
    const Frame_options &options, std::vector<int> *truth = nullptr)
{
    objectica::Sky_wcs sky;
    sky.linear = wcs;
    return make_sources(rng, stars, sky, width, height, options, truth);
}

// Distortion as a lens gives it, added to a solution: mostly a cubic
// stretch outward that moves the frame's corner by `corner_pixels`, with a
// little of second order as a tilted sensor adds.
inline void
add_distortion(objectica::Sky_wcs &wcs, int width, int height,
    double corner_pixels)
{
    const double r = 0.5 * std::hypot(width, height);
    const double cubic = corner_pixels / (r * r * r);
    const double square = corner_pixels / (r * r);
    wcs.order = 3;
    wcs.a.fill(0.0);
    wcs.b.fill(0.0);
    wcs.a[static_cast<std::size_t>(objectica::poly_index(3, 0))] = cubic;
    wcs.a[static_cast<std::size_t>(objectica::poly_index(1, 2))] = cubic;
    wcs.b[static_cast<std::size_t>(objectica::poly_index(2, 1))] = cubic;
    wcs.b[static_cast<std::size_t>(objectica::poly_index(0, 3))] = cubic;
    wcs.a[static_cast<std::size_t>(objectica::poly_index(2, 0))] =
        0.15 * square;
    wcs.b[static_cast<std::size_t>(objectica::poly_index(1, 1))] =
        -0.10 * square;
}

}  // namespace synth
