// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/psf_field.cpp
// Purpose:       Picks the stars, fits them, and fits polynomials in
//                position to their shapes.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "psf_field.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "parallel.hpp"
#include "small_solve.hpp"

namespace objectica {

namespace {

// The median of the values; the mean of the 2 middle ones for an even
// count, and 0 for none.
double
median_of(std::vector<double> v)
{
    if (v.empty()) {
        return 0.0;
    }
    const std::size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(mid), v.end());
    double m = v[mid];
    if (v.size() % 2 == 0) {
        m = 0.5 * (m +
            *std::max_element(v.begin(), v.begin() + static_cast<long>(mid)));
    }
    return m;
}

// How many terms a polynomial of that degree in 2 variables has.
int
term_count(int order)
{
    return (order + 1) * (order + 2) / 2;
}

// The polynomial's terms at a position scaled to -1..1 along each axis:
// 1, u, v, u^2, u v, v^2, ...
void
terms_at(int order, long width, long height, double x, double y,
    std::vector<double> &terms)
{
    const double u = width > 1 ? 2.0 * x / (width - 1.0) - 1.0 : 0.0;
    const double v = height > 1 ? 2.0 * y / (height - 1.0) - 1.0 : 0.0;
    terms.clear();
    for (int degree = 0; degree <= order; ++degree) {
        for (int j = 0; j <= degree; ++j) {
            terms.push_back(std::pow(u, degree - j) * std::pow(v, j));
        }
    }
}

// The polynomial's value: the sum of each coefficient times its term.
double
evaluate(const std::vector<double> &coefficients,
    const std::vector<double> &terms)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        sum += coefficients[i] * terms[i];
    }
    return sum;
}

// The inverse of the shape's matrix, as (xx, xy, yy).
void
inverse_of(const Shape &s, double w[3])
{
    const double det = s.a * s.c - s.b * s.b;
    w[0] = s.c / det;
    w[1] = -s.b / det;
    w[2] = s.a / det;
}

// Least squares polynomial through the values at the points marked `use`.
// False when the system cannot be solved.
bool
fit_polynomial(const std::vector<std::vector<double>> &terms,
    const std::vector<double> &values, const std::vector<char> &use,
    int count, std::vector<double> &coefficients)
{
    std::vector<double> normal(static_cast<std::size_t>(count * count), 0.0);
    std::vector<double> right(static_cast<std::size_t>(count), 0.0);
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!use[i]) {
            continue;
        }
        for (int a = 0; a < count; ++a) {
            const double ta = terms[i][static_cast<std::size_t>(a)];
            right[static_cast<std::size_t>(a)] += ta * values[i];
            for (int b = 0; b < count; ++b) {
                normal[static_cast<std::size_t>(a * count + b)] +=
                    ta * terms[i][static_cast<std::size_t>(b)];
            }
        }
    }
    if (!cholesky_factor(normal, count)) {
        return false;
    }
    cholesky_solve(normal, count, right);
    coefficients = right;
    return true;
}

}  // namespace

// Evaluates the 3 polynomials at (x, y), frame pixels, and inverts the
// matrix they give; a round star of the median width where that is not
// positive definite.
Shape
Psf_field::shape_at(double x, double y) const
{
    std::vector<double> terms;
    terms_at(order, width, height, x, y, terms);
    const double xx = evaluate(wxx, terms);
    const double xy = evaluate(wxy, terms);
    const double yy = evaluate(wyy, terms);
    const double det = xx * yy - xy * xy;
    if (!(xx > 0.0) || !(yy > 0.0) || !(det > 0.0)) {
        // No shape here: the polynomials have run past what the stars
        // held them to. A round star of the frame's width stands in.
        const double width_px = median_fwhm > 0.0 ? median_fwhm : fwhm_start;
        return make_shape(family, width_px, 1.0, 0.0, beta);
    }
    Shape s;
    s.a = yy / det;
    s.b = -xy / det;
    s.c = xx / det;
    s.beta = beta;
    return s;
}

// True when the 3 polynomials at (x, y) give a positive definite matrix.
bool
Psf_field::described_at(double x, double y) const
{
    std::vector<double> terms;
    terms_at(order, width, height, x, y, terms);
    const double xx = evaluate(wxx, terms);
    const double xy = evaluate(wxy, terms);
    const double yy = evaluate(wyy, terms);
    return xx > 0.0 && yy > 0.0 && xx * yy - xy * xy > 0.0;
}

// Picks the brightest clean stars of each cell, fits each with its shape
// free, fits them again with 1 Moffat exponent for the frame, and passes
// polynomials in position through the shapes, leaving out outlying stars.
// Throws also when the options are out of range or the polynomials cannot
// be solved.
Psf_field
measure_psf(const Frame_view &frame, const std::vector<Candidate> &sources,
    const Psf_options &options)
{
    if (options.cells_x < 1 || options.cells_y < 1 || options.per_cell < 1 ||
        options.order < 0 || options.order > 3) {
        throw std::runtime_error("star profile: the cells and the count per "
            "cell must be positive, and the polynomial degree 0 to 3");
    }
    Psf_field field;
    field.family = options.family;
    field.width = frame.image->width;
    field.height = frame.image->height;

    // The brightest eligible stars of each cell. The sources arrive
    // brightest first.
    const std::uint8_t unfit = k_src_edge | k_src_saturated | k_src_blended;
    std::vector<int> taken(
        static_cast<std::size_t>(options.cells_x * options.cells_y), 0);
    for (const Candidate &c : sources) {
        if ((c.flags & unfit) != 0 || c.snr < options.min_snr) {
            continue;
        }
        ++field.eligible;
        const long cx = std::min<long>(options.cells_x - 1, std::max(0L,
            static_cast<long>(c.x * options.cells_x / field.width)));
        const long cy = std::min<long>(options.cells_y - 1, std::max(0L,
            static_cast<long>(c.y * options.cells_y / field.height)));
        int &count = taken[static_cast<std::size_t>(
            cy * options.cells_x + cx)];
        if (count >= options.per_cell) {
            continue;
        }
        ++count;
        Psf_star s;
        s.x = c.x;
        s.y = c.y;
        s.snr = c.snr;
        s.found_flux = c.flux;
        field.stars.push_back(s);
    }
    field.tried = static_cast<int>(field.stars.size());
    const long count = static_cast<long>(field.stars.size());

    // First pass: everything free, each star from the same starting shape.
    // The starting width also sets how far out each fit reaches, so if the
    // stars turn out more than 20% wider or narrower than the guess, the
    // pass is run once more from the width found.
    const unsigned all_free = k_free_position | k_free_flux |
        k_free_background | k_free_shape;
    field.fwhm_start = options.fwhm_guess;
    for (int pass = 0; pass < 2; ++pass) {
        const Shape guess = make_shape(options.family, field.fwhm_start,
            1.0, 0.0, options.beta_guess);
        parallel_chunks(count, options.threads, 0,
            [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                Psf_star &s = field.stars[static_cast<std::size_t>(i)];
                Fit_start start;
                start.x = s.x;
                start.y = s.y;
                start.flux = s.found_flux;
                start.shape = guess;
                Fit_options fit;
                fit.family = options.family;
                fit.free = all_free | k_free_beta;
                s.fit = fit_source(frame, start, fit);
            }
        });
        std::vector<double> widths;
        for (const Psf_star &s : field.stars) {
            if (s.fit.ok()) {
                widths.push_back(
                    describe_shape(options.family, s.fit.shape).fwhm_major);
            }
        }
        if (widths.size() < 10) {
            break;
        }
        const double found = median_of(widths);
        if (std::fabs(found / field.fwhm_start - 1.0) <= 0.2) {
            break;
        }
        field.fwhm_start = found;
    }

    // A Moffat exponent trades against the width star by star, so the
    // frame takes one value, the median, and the stars are fitted again
    // with it held. That includes the stars whose first fit failed: with
    // narrow stars the exponent of a single star can drift without
    // settling, and holding it is what lets those be fitted.
    field.beta = options.beta_guess;
    if (options.family == Profile_family::Moffat) {
        std::vector<double> betas;
        for (const Psf_star &s : field.stars) {
            if (s.fit.ok()) {
                betas.push_back(s.fit.shape.beta);
            }
        }
        if (betas.size() >= 10) {
            field.beta = median_of(betas);
            parallel_chunks(count, options.threads, 0,
                [&](long begin, long end) {
                    for (long i = begin; i < end; ++i) {
                        Psf_star &s =
                            field.stars[static_cast<std::size_t>(i)];
                        Fit_start start;
                        if (s.fit.ok()) {
                            const Shape_description was =
                                describe_shape(options.family, s.fit.shape);
                            start.x = s.fit.x;
                            start.y = s.fit.y;
                            start.flux = s.fit.flux;
                            start.background = s.fit.background;
                            start.shape = make_shape(options.family,
                                was.fwhm_major, was.elongation,
                                was.angle_deg, field.beta);
                        } else {
                            start.x = s.x;
                            start.y = s.y;
                            start.flux = s.found_flux;
                            start.shape = make_shape(options.family,
                                field.fwhm_start, 1.0, 0.0, field.beta);
                        }
                        Fit_options fit;
                        fit.family = options.family;
                        fit.free = all_free;
                        s.fit = fit_source(frame, start, fit);
                    }
                });
        }
    }

    std::vector<std::size_t> good;
    for (std::size_t i = 0; i < field.stars.size(); ++i) {
        if (field.stars[i].fit.ok()) {
            good.push_back(i);
        }
    }
    field.fitted = static_cast<int>(good.size());
    if (field.fitted < 10) {
        throw std::runtime_error("star profile: only " +
            std::to_string(field.fitted) + " of " +
            std::to_string(field.tried) + " stars could be fitted (" +
            std::to_string(field.eligible) + " were bright and clean "
            "enough); at least 10 are needed");
    }

    // Polynomials in position through the stars' shapes, leaving out
    // stars far from the rest, twice over.
    field.order = options.order;
    while (field.order > 0 &&
        field.fitted < 4 * term_count(field.order)) {
        --field.order;
    }
    const int terms_n = term_count(field.order);
    std::vector<std::vector<double>> terms(good.size());
    std::vector<double> values[3];
    std::vector<char> use(good.size(), 1);
    for (std::size_t k = 0; k < good.size(); ++k) {
        const Fit_result &f = field.stars[good[k]].fit;
        terms_at(field.order, field.width, field.height, f.x, f.y, terms[k]);
        double w[3];
        inverse_of(f.shape, w);
        for (int q = 0; q < 3; ++q) {
            values[q].push_back(w[q]);
        }
    }
    std::vector<double> *coefficients[3] = {&field.wxx, &field.wxy,
        &field.wyy};
    for (int round = 0; round < 3; ++round) {
        for (int q = 0; q < 3; ++q) {
            if (!fit_polynomial(terms, values[q], use, terms_n,
                *coefficients[q])) {
                throw std::runtime_error("star profile: the stars do not "
                    "cover the frame well enough to describe its shape");
            }
        }
        if (round == 2) {
            break;
        }
        // A star is left out when any of its 3 values lies more than 3
        // robust standard deviations from the description.
        for (int q = 0; q < 3; ++q) {
            std::vector<double> residual;
            for (std::size_t k = 0; k < good.size(); ++k) {
                residual.push_back(values[q][k] -
                    evaluate(*coefficients[q], terms[k]));
            }
            std::vector<double> magnitude;
            for (std::size_t k = 0; k < good.size(); ++k) {
                if (use[k]) {
                    magnitude.push_back(std::fabs(residual[k]));
                }
            }
            const double sigma = 1.4826 * median_of(magnitude);
            for (std::size_t k = 0; k < good.size(); ++k) {
                if (std::fabs(residual[k]) > 3.0 * sigma) {
                    use[k] = 0;
                }
            }
        }
    }

    std::vector<double> fwhms;
    std::vector<double> elongations;
    std::vector<double> chi2s;
    double scatter = 0.0;
    for (std::size_t k = 0; k < good.size(); ++k) {
        Psf_star &s = field.stars[good[k]];
        s.used = use[k] != 0;
        if (!s.used) {
            continue;
        }
        ++field.used;
        const Shape_description own =
            describe_shape(field.family, s.fit.shape);
        const Shape_description smooth = describe_shape(field.family,
            field.shape_at(s.fit.x, s.fit.y));
        fwhms.push_back(own.fwhm);
        elongations.push_back(own.elongation);
        chi2s.push_back(s.fit.reduced_chi2());
        scatter += (own.fwhm - smooth.fwhm) * (own.fwhm - smooth.fwhm);
    }
    field.median_fwhm = median_of(fwhms);
    field.median_elongation = median_of(elongations);
    field.median_reduced_chi2 = median_of(chi2s);
    field.fwhm_scatter =
        field.used > 0 ? std::sqrt(scatter / field.used) : 0.0;
    int without = 0;
    for (int j = 0; j < 9; ++j) {
        for (int i = 0; i < 9; ++i) {
            without += field.described_at(
                (i + 0.5) / 9.0 * static_cast<double>(field.width),
                (j + 0.5) / 9.0 * static_cast<double>(field.height)) ? 0 : 1;
        }
    }
    field.unusable_share = without / 81.0;
    return field;
}

}  // namespace objectica
