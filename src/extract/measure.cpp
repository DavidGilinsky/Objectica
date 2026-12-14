// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/measure.cpp
// Purpose:       Measures each source and converts the list to and from a
//                table.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "measure.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "parallel.hpp"

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;

// The share of the unit pixel centered (dx, dy) from a circle's center
// that lies inside the circle, on a 5 x 5 grid. Whole pixels well inside
// or outside are settled without the grid.
double
share_inside(double dx, double dy, double radius)
{
    const double far = std::hypot(dx, dy);
    if (far <= radius - 0.75) {
        return 1.0;
    }
    if (far >= radius + 0.75) {
        return 0.0;
    }
    int inside = 0;
    for (int j = 0; j < 5; ++j) {
        for (int i = 0; i < 5; ++i) {
            const double sx = dx - 0.5 + (i + 0.5) / 5.0;
            const double sy = dy - 0.5 + (j + 0.5) / 5.0;
            inside += sx * sx + sy * sy <= radius * radius;
        }
    }
    return inside / 25.0;
}

// The sum above the local sky inside a circle, from the measured pixels.
// On a mosaic only the green pixels are there to be summed, so their mean
// is scaled to the circle's whole area: the flux a sensor of all-green
// pixels would have gathered.
void
aperture(const Frame_view &frame, double width, const Measure_options &o,
    Source &s)
{
    const double radius = o.aperture_widths * width;
    const double ring_in = o.ring_inner_widths * width;
    const double ring_out = o.ring_outer_widths * width;
    s.aperture_radius = radius;

    const long x0 = static_cast<long>(std::floor(s.x - ring_out));
    const long x1 = static_cast<long>(std::ceil(s.x + ring_out));
    const long y0 = static_cast<long>(std::floor(s.y - ring_out));
    const long y1 = static_cast<long>(std::ceil(s.y + ring_out));
    if (x0 < 0 || y0 < 0 || x1 >= frame.image->width ||
        y1 >= frame.image->height) {
        s.flags |= k_src_aperture_partial;
    }

    struct Sample {
        double value;
        double share;
    };
    std::vector<Sample> inside;
    std::vector<float> ring;
    for (long y = std::max(0L, y0);
        y <= std::min(frame.image->height - 1, y1); ++y) {
        for (long x = std::max(0L, x0);
            x <= std::min(frame.image->width - 1, x1); ++x) {
            if (!frame.measured(x, y)) {
                continue;
            }
            const double dx = static_cast<double>(x) - s.x;
            const double dy = static_cast<double>(y) - s.y;
            const double far = std::hypot(dx, dy);
            const std::size_t at =
                static_cast<std::size_t>(y * frame.image->width + x);
            const float value = frame.image->pixels[at];
            const bool unusable =
                (frame.bad != nullptr && (*frame.bad)[at] != 0) ||
                value >= frame.saturation || !std::isfinite(value);
            if (far >= ring_in && far <= ring_out) {
                if (!unusable) {
                    ring.push_back(value);
                }
                continue;
            }
            const double share = share_inside(dx, dy, radius);
            if (share <= 0.0) {
                continue;
            }
            if (unusable) {
                s.flags |= k_src_aperture_partial;
                continue;
            }
            inside.push_back({value, share});
        }
    }
    if (inside.empty() || ring.size() < 10) {
        s.flags |= k_src_aperture_partial;
        return;
    }
    const std::size_t mid = ring.size() / 2;
    std::nth_element(ring.begin(), ring.begin() + static_cast<long>(mid),
        ring.end());
    const double sky = ring[mid];

    double sum = 0.0;
    double weight = 0.0;
    double variance = 0.0;
    const double noise = frame.noise(s.x, s.y);
    for (const Sample &p : inside) {
        const double above = p.value - sky;
        sum += p.share * above;
        weight += p.share;
        double v = noise * noise;
        if (frame.electrons_per_adu > 0.0) {
            v += std::max(above, 0.0) / frame.electrons_per_adu;
        }
        variance += p.share * p.share * v;
    }
    const double scale = k_pi * radius * radius / weight;
    s.aperture_flux = sum * scale;
    // The ring's median has its own uncertainty, which every pixel of the
    // aperture shares.
    const double sky_error =
        1.2533 * noise / std::sqrt(static_cast<double>(ring.size()));
    s.sigma_aperture = std::sqrt(variance * scale * scale +
        std::pow(k_pi * radius * radius * sky_error, 2));
}

// Measures one source. `counts` is filled by the caller from the flags.
Source
measure_one(const Frame_view &frame, const Candidate &c,
    const Psf_field &psf, const Measure_options &o, Fit_failure &failure,
    bool &checked)
{
    Source s;
    s.x = c.x;
    s.y = c.y;
    s.peak_snr = c.snr;
    s.flags = c.flags;
    checked = false;

    const Shape shape = psf.shape_at(c.x, c.y);
    const Shape_description frame_shape = describe_shape(psf.family, shape);
    s.fwhm = frame_shape.fwhm;
    s.elongation = frame_shape.elongation;
    s.angle_deg = frame_shape.angle_deg;

    Fit_start start;
    start.x = c.x;
    start.y = c.y;
    start.flux = c.flux;
    start.shape = shape;
    Fit_options fixed;
    fixed.family = psf.family;
    fixed.free = k_free_position | k_free_flux;
    const Fit_result fit = fit_source(frame, start, fixed);
    failure = fit.failure;
    if (!fit.ok()) {
        s.flags |= k_src_not_measured;
        aperture(frame, frame_shape.fwhm, o, s);
        return s;
    }
    s.x = fit.x;
    s.y = fit.y;
    s.sigma_x = fit.sigma_x;
    s.sigma_y = fit.sigma_y;
    s.rho = fit.rho;
    s.flux = fit.flux;
    s.sigma_flux = fit.sigma_flux;
    s.chi2 = fit.reduced_chi2();
    s.pixels = fit.pixels;

    // Brighter sources: is this the frame's star shape at all?
    if (c.snr >= o.shape_check_snr) {
        checked = true;
        Fit_start again = start;
        again.x = fit.x;
        again.y = fit.y;
        again.flux = fit.flux;
        Fit_options free = fixed;
        free.free = k_free_position | k_free_flux | k_free_background |
            k_free_shape;
        const Fit_result own = fit_source(frame, again, free);
        if (!own.ok()) {
            s.flags |= k_src_shape_differs;
        } else {
            const Shape_description mine =
                describe_shape(psf.family, own.shape);
            s.fwhm = mine.fwhm;
            s.elongation = mine.elongation;
            s.angle_deg = mine.angle_deg;
            if (std::fabs(mine.fwhm / frame_shape.fwhm - 1.0) >
                o.shape_tolerance ||
                std::fabs(mine.elongation / frame_shape.elongation - 1.0) >
                o.shape_tolerance) {
                s.flags |= k_src_shape_differs;
            }
            // Stretched: the frame's star drawn out along a line may be
            // what this is. A Gaussian's variance along a segment of
            // length L grows by L^2 / 12, which gives a first length.
            if (mine.elongation >
                o.trail_elongation * frame_shape.elongation) {
                const double to_sigma = 1.0 / 2.3548200450309493;
                const double extra =
                    std::pow(mine.fwhm_major * to_sigma, 2) -
                    std::pow(frame_shape.fwhm * to_sigma, 2);
                Fit_start trail = again;
                trail.trail_length = std::sqrt(12.0 * std::max(extra, 0.25));
                trail.trail_angle_deg = mine.angle_deg;
                Fit_options trailed = fixed;
                trailed.free |= k_free_trail;
                trailed.max_iterations = 30;
                Fit_result t;
                t.failure = Fit_failure::NoDescent;
                if (trail.trail_length <=
                    o.max_trail_widths * frame_shape.fwhm) {
                    t = fit_source(frame, trail, trailed);
                }
                // The 2 fits cover different pixels, so they are compared
                // per degree of freedom, scaled to the trailed fit's.
                if (t.ok() && t.trail_length >= 0.5 * frame_shape.fwhm &&
                    t.trail_length <=
                    o.max_trail_widths * frame_shape.fwhm &&
                    (fit.reduced_chi2() - t.reduced_chi2()) * t.dof >=
                    o.trail_gain) {
                    s.x = t.x;
                    s.y = t.y;
                    s.sigma_x = t.sigma_x;
                    s.sigma_y = t.sigma_y;
                    s.rho = t.rho;
                    s.flux = t.flux;
                    s.sigma_flux = t.sigma_flux;
                    s.chi2 = t.reduced_chi2();
                    s.pixels = t.pixels;
                    s.trail_length = t.trail_length;
                    s.trail_angle_deg = t.trail_angle_deg;
                    s.flags |= k_src_trailed;
                }
            }
        }
    }
    aperture(frame, frame_shape.fwhm, o, s);
    return s;
}

const char *const k_columns[] = {"x", "y", "sigma_x", "sigma_y", "rho",
    "flux", "sigma_flux", "aperture_flux", "sigma_aperture",
    "aperture_radius", "peak_snr", "fwhm", "elongation", "angle",
    "trail_length", "trail_angle", "chi2", "pixels", "flags"};
const char *const k_units[] = {"pixel", "pixel", "pixel", "pixel", "",
    "adu", "adu", "adu", "adu", "pixel", "", "pixel", "", "deg", "pixel",
    "deg", "", "", ""};
constexpr int k_column_count = 19;
constexpr int k_first_integer = 17;    // "pixels", then "flags"

// The members behind the first 17 columns, in order.
double Source::*const k_members[k_first_integer] = {&Source::x, &Source::y,
    &Source::sigma_x, &Source::sigma_y, &Source::rho, &Source::flux,
    &Source::sigma_flux, &Source::aperture_flux, &Source::sigma_aperture,
    &Source::aperture_radius, &Source::peak_snr, &Source::fwhm,
    &Source::elongation, &Source::angle_deg, &Source::trail_length,
    &Source::trail_angle_deg, &Source::chi2};

// A source's value for a table column, by the column's index in
// `k_columns`.
double
field(const Source &s, int column)
{
    if (column < k_first_integer) {
        return s.*k_members[column];
    }
    return column == k_first_integer ? s.pixels : s.flags;
}

// Sets the member behind a table column; the 2 integer columns are
// rounded to the nearest whole number.
void
set_field(Source &s, int column, double value)
{
    if (column < k_first_integer) {
        s.*k_members[column] = value;
    } else if (column == k_first_integer) {
        s.pixels = static_cast<int>(std::lround(value));
    } else {
        s.flags = static_cast<std::uint16_t>(std::lround(value));
    }
}

}  // namespace

// Measures the sources in parallel, then counts the outcomes from their
// flags.
Measure_result
measure_sources(const Frame_view &frame, const std::vector<Candidate> &found,
    const Psf_field &psf, const Measure_options &options)
{
    if (psf.width != frame.image->width ||
        psf.height != frame.image->height) {
        throw std::runtime_error("measuring: the star profile does not "
                                 "belong to this frame");
    }
    Measure_result out;
    out.sources.resize(found.size());
    std::vector<Fit_failure> failures(found.size(), Fit_failure::None);
    std::vector<char> checked(found.size(), 0);
    // Sources cost unequal work (a bright one is fitted 2 or 3 times), so
    // they are handed out in small pieces as threads come free.
    parallel_chunks(static_cast<long>(found.size()), options.threads, 0,
        [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                const std::size_t k = static_cast<std::size_t>(i);
                bool was_checked = false;
                out.sources[k] = measure_one(frame, found[k], psf, options,
                    failures[k], was_checked);
                checked[k] = was_checked;
            }
        });
    for (std::size_t k = 0; k < found.size(); ++k) {
        const std::uint16_t flags = out.sources[k].flags;
        ++out.failures[static_cast<int>(failures[k])];
        out.not_measured += (flags & k_src_not_measured) != 0;
        out.measured += (flags & k_src_not_measured) == 0;
        out.shape_checked += checked[k] != 0;
        out.shape_differs += (flags & k_src_shape_differs) != 0;
        out.trailed += (flags & k_src_trailed) != 0;
    }
    return out;
}

// Builds the SOURCES table, 1 column for each name in `k_columns`.
Fits_table
sources_to_table(const std::vector<Source> &sources)
{
    Fits_table table;
    table.name = "SOURCES";
    for (int c = 0; c < k_column_count; ++c) {
        Table_column column;
        column.name = k_columns[c];
        column.unit = k_units[c];
        column.integer = c >= k_first_integer;
        column.values.reserve(sources.size());
        for (const Source &s : sources) {
            column.values.push_back(field(s, c));
        }
        table.columns.push_back(std::move(column));
    }
    return table;
}

// Reads the sources from a table's columns, found by name. Extra columns
// are ignored.
std::vector<Source>
sources_from_table(const Fits_table &table)
{
    std::vector<Source> sources;
    for (int c = 0; c < k_column_count; ++c) {
        const Table_column *column = table.column(k_columns[c]);
        if (column == nullptr) {
            throw std::runtime_error(std::string("source table: no column "
                "named '") + k_columns[c] + "'");
        }
        if (c == 0) {
            sources.resize(column->values.size());
        }
        if (column->values.size() != sources.size()) {
            throw std::runtime_error("source table: columns differ in "
                                     "length");
        }
        for (std::size_t r = 0; r < sources.size(); ++r) {
            set_field(sources[r], c, column->values[r]);
        }
    }
    return sources;
}

}  // namespace objectica
