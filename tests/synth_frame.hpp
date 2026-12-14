// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/synth_frame.hpp
// Purpose:       Draws frames whose contents are known exactly: a sky with a
//                slope, stars of chosen position, flux and width, and the
//                noise a camera adds, on a color-mosaic or monochrome grid.
//                The extraction tests measure these and compare with the
//                truth (design, section 11). All values are invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "fits_file.hpp"

namespace synth {

struct Star {
    double x = 0.0;       // frame pixels, integer values at pixel centers
    double y = 0.0;
    double flux = 0.0;    // total, in camera units, as a green pixel sees it
    // This star's own shape. A width of 0 takes the frame's (Options::fwhm)
    // for the major axis. The elongation is major width over minor, and
    // the angle that of the major axis from +x toward +y.
    double fwhm = 0.0;
    double elongation = 1.0;
    double angle_deg = 0.0;
    // A source that moved during the exposure: its light is spread evenly
    // along a segment of this length centered on (x, y), pointing this way
    // from +x toward +y. 0 is a star.
    double trail_length = 0.0;
    double trail_angle_deg = 0.0;
};

struct Options {
    long width = 512;
    long height = 512;
    // Sky in camera units at pixel (0, 0), as a green pixel sees it, and
    // its slope per pixel along each axis.
    double sky = 1000.0;
    double sky_slope_x = 0.0;
    double sky_slope_y = 0.0;
    double gain = 0.25;          // electrons per camera unit
    double read_noise_e = 2.0;   // electrons
    // Star shape: a Moffat profile of this full width at half maximum, in
    // frame pixels, and this exponent.
    double fwhm = 5.5;
    double beta = 3.0;
    // An RGGB mosaic when true. Red and blue pixels see the sky and the
    // stars scaled by these factors, so a measurement that used them by
    // mistake would be visibly wrong.
    bool mosaic = true;
    double red_response = 0.55;
    double blue_response = 0.75;
    bool noise = true;
    std::uint64_t seed = 20261210;
};

// The noise, in camera units, of one green pixel at the given level.
inline double
pixel_noise(const Options &o, double level)
{
    return std::sqrt(level * o.gain + o.read_noise_e * o.read_noise_e) /
        o.gain;
}

// How a pixel responds to light relative to a green one: the red or blue
// factor on an RGGB mosaic's red (even x, even y) and blue (odd x, odd y)
// pixels, 1 elsewhere and on a monochrome grid.
inline double
response(const Options &o, long x, long y)
{
    if (!o.mosaic) {
        return 1.0;
    }
    const bool even_x = x % 2 == 0;
    const bool even_y = y % 2 == 0;
    if (even_x && even_y) {
        return o.red_response;
    }
    if (!even_x && !even_y) {
        return o.blue_response;
    }
    return 1.0;
}

// The frame the options describe, in camera units: the sloped sky, each star
// as an elongated Moffat profile (a trail as copies of the star along its
// segment), each pixel scaled by its color response, and photon and read
// noise from the options' seed when noise is on.
inline objectica::Image
make_frame(const Options &o, const std::vector<Star> &stars)
{
    const double pi = 3.14159265358979323846;
    objectica::Image im;
    im.width = o.width;
    im.height = o.height;
    std::vector<double> light(static_cast<std::size_t>(o.width * o.height));
    for (long y = 0; y < o.height; ++y) {
        for (long x = 0; x < o.width; ++x) {
            light[static_cast<std::size_t>(y * o.width + x)] =
                o.sky + o.sky_slope_x * static_cast<double>(x) +
                o.sky_slope_y * static_cast<double>(y);
        }
    }

    // Moffat, elongated: with u along the major axis and v across it,
    //     I = F (beta - 1) / (pi A B) (1 + u^2 / A^2 + v^2 / B^2)^-beta
    // where the full width at half maximum along an axis is
    // 2 sqrt(2^(1/beta) - 1) times its A or B. Written out here on its own,
    // not shared with the code under test.
    const double per_fwhm =
        1.0 / (2.0 * std::sqrt(std::pow(2.0, 1.0 / o.beta) - 1.0));
    // Within 2 widths of the center each pixel is integrated on a 5 x 5
    // grid; further out the profile is smooth enough that its value at the
    // pixel's center serves, to better than 1 part in 1000 of the peak.
    const int fine = 5;
    // A trail is drawn as many copies of the star, a quarter pixel apart
    // or closer, sharing its flux.
    std::vector<Star> drawn;
    for (const Star &s : stars) {
        if (!(s.trail_length > 0.0)) {
            drawn.push_back(s);
            continue;
        }
        const int copies =
            static_cast<int>(std::ceil(s.trail_length / 0.25)) + 1;
        const double tc = std::cos(s.trail_angle_deg * pi / 180.0);
        const double ts = std::sin(s.trail_angle_deg * pi / 180.0);
        for (int k = 0; k < copies; ++k) {
            const double along =
                s.trail_length * ((k + 0.5) / copies - 0.5);
            Star piece = s;
            piece.x = s.x + along * tc;
            piece.y = s.y + along * ts;
            piece.flux = s.flux / copies;
            piece.trail_length = 0.0;
            drawn.push_back(piece);
        }
    }
    for (const Star &s : drawn) {
        const double major = s.fwhm > 0.0 ? s.fwhm : o.fwhm;
        const double big = major * per_fwhm;
        const double small = big / s.elongation;
        const double peak = (o.beta - 1.0) / (pi * big * small);
        const double ct = std::cos(s.angle_deg * pi / 180.0);
        const double st = std::sin(s.angle_deg * pi / 180.0);
        const long reach = static_cast<long>(std::ceil(6.0 * major));
        const double fine_reach = 2.0 * major;
        const long cx = std::lround(s.x);
        const long cy = std::lround(s.y);
        for (long y = cy - reach; y <= cy + reach; ++y) {
            for (long x = cx - reach; x <= cx + reach; ++x) {
                if (x < 0 || y < 0 || x >= o.width || y >= o.height) {
                    continue;
                }
                const double far = std::hypot(
                    static_cast<double>(x) - s.x,
                    static_cast<double>(y) - s.y);
                const int sub = far <= fine_reach ? fine : 1;
                double sum = 0.0;
                for (int sy = 0; sy < sub; ++sy) {
                    for (int sx = 0; sx < sub; ++sx) {
                        const double dx = static_cast<double>(x) - 0.5 +
                            (sx + 0.5) / sub - s.x;
                        const double dy = static_cast<double>(y) - 0.5 +
                            (sy + 0.5) / sub - s.y;
                        const double u = (dx * ct + dy * st) / big;
                        const double v = (-dx * st + dy * ct) / small;
                        sum += std::pow(1.0 + u * u + v * v, -o.beta);
                    }
                }
                light[static_cast<std::size_t>(y * o.width + x)] +=
                    s.flux * peak * sum / (sub * sub);
            }
        }
    }

    std::mt19937_64 rng(o.seed);
    std::normal_distribution<double> normal(0.0, 1.0);
    im.pixels.resize(light.size());
    for (long y = 0; y < o.height; ++y) {
        for (long x = 0; x < o.width; ++x) {
            const std::size_t at = static_cast<std::size_t>(y * o.width + x);
            double level = light[at] * response(o, x, y);
            if (o.noise) {
                // Photon noise as a normal deviate: every level drawn here
                // is thousands of electrons, where the two agree.
                const double electrons = std::max(0.0, level * o.gain);
                const double sigma_e = std::sqrt(
                    electrons + o.read_noise_e * o.read_noise_e);
                level += sigma_e * normal(rng) / o.gain;
            }
            im.pixels[at] = static_cast<float>(level);
        }
    }
    return im;
}

}  // namespace synth
