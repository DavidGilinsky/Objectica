// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/fit.cpp
// Purpose:       The Levenberg-Marquardt fit of a star profile to a source's
//                measured pixels.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "fit.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "small_solve.hpp"

namespace objectica {

namespace {

// The order of the quantities in the fit's working vectors.
enum {
    k_px = 0,
    k_py,
    k_pflux,
    k_pback,
    k_pa,
    k_pb,
    k_pc,
    k_pbeta,
    k_plength,    // trail length, pixels
    k_pangle,     // trail direction, radians
    k_count
};

constexpr double k_pi = 3.14159265358979323846;

struct Pixel {
    double x = 0.0;
    double y = 0.0;
    double value = 0.0;     // sky subtracted
    double noise2 = 0.0;    // variance from the sky, read noise and dark
    bool fine = false;      // integrate the profile over the pixel
};

struct Model {
    Profile_family family = Profile_family::Moffat;
    double p[k_count] = {0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 3.0, 0.0, 0.0};
    // A trail is summed at points no further apart than this along it:
    // half the star's width, at which the sum of such profiles differs
    // from the true integral by about 1 part in a million.
    double trail_spacing = 1.0;

    // The shape quantities as a Shape.
    Shape
    shape() const
    {
        Shape s;
        s.a = p[k_pa];
        s.b = p[k_pb];
        s.c = p[k_pc];
        s.beta = p[k_pbeta];
        return s;
    }

    // True when the flux is positive, the trail length is not negative
    // and the shape is a valid one for the family.
    bool
    valid() const
    {
        return p[k_pflux] > 0.0 && p[k_plength] >= 0.0 &&
            shape().valid(family);
    }
};

// The model at one pixel, the star's share of it, and the slope with
// respect to each quantity. A trailed source is the mean of the profile
// over points spread evenly along the trail.
void
evaluate(const Model &m, const Pixel &px, double &value, double &star,
    double grad[k_count])
{
    const double flux = m.p[k_pflux];
    const double dx = px.x - m.p[k_px];
    const double dy = px.y - m.p[k_py];
    const double length = m.p[k_plength];
    Profile_point pt;
    double d_length = 0.0;
    double d_angle = 0.0;
    if (length > 0.0) {
        const double c = std::cos(m.p[k_pangle]);
        const double s = std::sin(m.p[k_pangle]);
        const int n = std::max(2, std::min(2000,
            static_cast<int>(std::ceil(length / m.trail_spacing)) + 1));
        const Shape shape = m.shape();
        for (int k = 0; k < n; ++k) {
            // Along the trail, from -1/2 to 1/2 of its length.
            const double tau = (k + 0.5) / n - 0.5;
            const Profile_point q = profile_over_pixel(m.family, shape,
                dx - length * tau * c, dy - length * tau * s, px.fine);
            pt.value += q.value;
            pt.d_dx += q.d_dx;
            pt.d_dy += q.d_dy;
            pt.d_a += q.d_a;
            pt.d_b += q.d_b;
            pt.d_c += q.d_c;
            pt.d_beta += q.d_beta;
            d_length += -tau * (q.d_dx * c + q.d_dy * s);
            d_angle += length * tau * (q.d_dx * s - q.d_dy * c);
        }
        const double inv = 1.0 / n;
        pt.value *= inv;
        pt.d_dx *= inv;
        pt.d_dy *= inv;
        pt.d_a *= inv;
        pt.d_b *= inv;
        pt.d_c *= inv;
        pt.d_beta *= inv;
        d_length *= inv;
        d_angle *= inv;
    } else {
        pt = profile_over_pixel(m.family, m.shape(), dx, dy, px.fine);
    }
    star = flux * pt.value;
    value = star + m.p[k_pback];
    grad[k_px] = -flux * pt.d_dx;
    grad[k_py] = -flux * pt.d_dy;
    grad[k_pflux] = pt.value;
    grad[k_pback] = 1.0;
    grad[k_pa] = flux * pt.d_a;
    grad[k_pb] = flux * pt.d_b;
    grad[k_pc] = flux * pt.d_c;
    grad[k_pbeta] = flux * pt.d_beta;
    grad[k_plength] = flux * d_length;
    grad[k_pangle] = flux * d_angle;
}

// The weighted sum of squared residuals of the model over the pixels, with
// the weights given.
double
chi2_of(const Model &m, const std::vector<Pixel> &pixels,
    const std::vector<double> &weights)
{
    double chi2 = 0.0;
    double grad[k_count];
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        double value = 0.0;
        double star = 0.0;
        evaluate(m, pixels[i], value, star, grad);
        const double r = pixels[i].value - value;
        chi2 += weights[i] * r * r;
    }
    return chi2;
}

}  // namespace

// True for a pixel inside the image that is green on a mosaic, or any
// pixel inside a monochrome frame.
bool
Frame_view::measured(long x, long y) const
{
    if (x < 0 || y < 0 || x >= image->width || y >= image->height) {
        return false;
    }
    return layout == nullptr || layout->cell[(y % 2) * 2 + (x % 2)] == 'G';
}

// The background's sky at a frame position, which is first converted to
// detection pixels.
double
Frame_view::sky(double x, double y) const
{
    const double offset = 0.5 * (step - 1);
    return background->sky_at((x - offset) / step, (y - offset) / step);
}

// The background's noise at a frame position, scaled from a detection
// pixel to 1 frame pixel.
double
Frame_view::noise(double x, double y) const
{
    const double offset = 0.5 * (step - 1);
    return background->noise_at((x - offset) / step, (y - offset) / step) *
        std::sqrt(static_cast<double>(averaged));
}

// Checks that the pieces belong together and gathers pointers to them.
Frame_view
make_frame_view(const Image &image, const Cfa_layout *layout,
    const std::vector<std::uint8_t> *bad, float saturation,
    const Detection_image &detection, const Background &background,
    double electrons_per_adu)
{
    if (bad != nullptr && bad->size() != image.pixels.size()) {
        throw std::runtime_error(
            "fit: the bad pixel map does not match the frame's size");
    }
    if (background.width != detection.image.width ||
        background.height != detection.image.height) {
        throw std::runtime_error("fit: the background does not belong to "
                                 "this detection image");
    }
    Frame_view v;
    v.image = &image;
    v.layout = layout;
    v.bad = bad;
    v.saturation = saturation;
    v.background = &background;
    v.step = detection.step;
    v.averaged = detection.averaged;
    v.electrons_per_adu = electrons_per_adu;
    return v;
}

// The words for each failure; "unknown" for a value outside the list.
const char *
fit_failure_text(Fit_failure failure)
{
    switch (failure) {
    case Fit_failure::None:
        return "fitted";
    case Fit_failure::TooFewPixels:
        return "too few usable pixels";
    case Fit_failure::NoDescent:
        return "no improvement from the start";
    case Fit_failure::NotConverged:
        return "did not converge";
    case Fit_failure::Singular:
        return "not determined by the pixels";
    case Fit_failure::Wandered:
        return "position left the fitted region";
    }
    return "unknown";
}

// Gathers the usable pixels within reach, then iterates damped least
// squares steps (Levenberg-Marquardt), with weights from the sky noise
// and, when the gain is known, the model's own light. Uncertainties come
// from the inverse of the curvature matrix at the end.
Fit_result
fit_source(const Frame_view &frame, const Fit_start &start,
    const Fit_options &options)
{
    Fit_result out;
    out.x = start.x;
    out.y = start.y;
    out.flux = start.flux;
    out.background = start.background;
    out.shape = start.shape;
    out.trail_length = start.trail_length;
    out.trail_angle_deg = start.trail_angle_deg;
    if (!start.shape.valid(options.family)) {
        throw std::runtime_error("fit: the starting shape is not a shape");
    }
    if (start.trail_length < 0.0) {
        throw std::runtime_error("fit: a trail cannot have negative length");
    }

    const Shape_description initial =
        describe_shape(options.family, start.shape);
    const double radius = options.radius > 0.0 ? options.radius :
        std::max(6.0, 3.0 * initial.fwhm_major);
    const double fine_reach = 2.0 * initial.fwhm_major + 1.0;
    // A trail's own length already smooths the model along it, and a long
    // trail has many pixels, so the profile is averaged over each pixel
    // only for a star or a short trail.
    const bool may_be_fine = start.trail_length < 2.0 * initial.fwhm_major;
    const double half = 0.5 * start.trail_length;
    const double trail_c = std::cos(start.trail_angle_deg * k_pi / 180.0);
    const double trail_s = std::sin(start.trail_angle_deg * k_pi / 180.0);
    // Distance from the starting position, or from the starting trail.
    const auto distance = [&](double x, double y) {
        const double dx = x - start.x;
        const double dy = y - start.y;
        if (!(half > 0.0)) {
            return std::hypot(dx, dy);
        }
        const double along = std::max(-half,
            std::min(half, dx * trail_c + dy * trail_s));
        return std::hypot(dx - along * trail_c, dy - along * trail_s);
    };

    // The measured, trustworthy pixels within reach.
    std::vector<Pixel> pixels;
    const double box = radius + half;
    const long x0 = static_cast<long>(std::floor(start.x - box));
    const long x1 = static_cast<long>(std::ceil(start.x + box));
    const long y0 = static_cast<long>(std::floor(start.y - box));
    const long y1 = static_cast<long>(std::ceil(start.y + box));
    for (long y = y0; y <= y1; ++y) {
        for (long x = x0; x <= x1; ++x) {
            const double far = distance(static_cast<double>(x),
                static_cast<double>(y));
            if (far > radius || !frame.measured(x, y)) {
                continue;
            }
            const std::size_t at =
                static_cast<std::size_t>(y * frame.image->width + x);
            const float raw = frame.image->pixels[at];
            if ((frame.bad != nullptr && (*frame.bad)[at] != 0) ||
                raw >= frame.saturation || !std::isfinite(raw)) {
                ++out.excluded;
                continue;
            }
            Pixel p;
            p.x = static_cast<double>(x);
            p.y = static_cast<double>(y);
            p.value = raw - frame.sky(p.x, p.y);
            const double n = frame.noise(p.x, p.y);
            p.noise2 = n * n;
            p.fine = may_be_fine && far <= fine_reach;
            pixels.push_back(p);
        }
    }
    out.pixels = static_cast<int>(pixels.size());

    unsigned free_mask = options.free;
    if (options.family == Profile_family::Gaussian) {
        free_mask &= ~k_free_beta;
    }
    std::vector<int> free;
    if ((free_mask & k_free_position) != 0) {
        free.push_back(k_px);
        free.push_back(k_py);
    }
    if ((free_mask & k_free_flux) != 0) {
        free.push_back(k_pflux);
    }
    if ((free_mask & k_free_background) != 0) {
        free.push_back(k_pback);
    }
    if ((free_mask & k_free_shape) != 0) {
        free.push_back(k_pa);
        free.push_back(k_pb);
        free.push_back(k_pc);
    }
    if ((free_mask & k_free_beta) != 0) {
        free.push_back(k_pbeta);
    }
    if ((free_mask & k_free_trail) != 0) {
        free.push_back(k_plength);
        free.push_back(k_pangle);
    }
    const int n = static_cast<int>(free.size());
    out.dof = out.pixels - n;
    if (out.pixels < options.min_pixels || out.dof < 1) {
        out.failure = Fit_failure::TooFewPixels;
        return out;
    }
    for (const Pixel &p : pixels) {
        if (!(p.noise2 > 0.0)) {
            throw std::runtime_error("fit: the noise is not positive");
        }
    }

    Model model;
    model.family = options.family;
    model.p[k_px] = start.x;
    model.p[k_py] = start.y;
    model.p[k_pflux] = start.flux > 0.0 ? start.flux : 1.0;
    model.p[k_pback] = start.background;
    model.p[k_pa] = start.shape.a;
    model.p[k_pb] = start.shape.b;
    model.p[k_pc] = start.shape.c;
    model.p[k_pbeta] = start.shape.beta;
    model.p[k_plength] = start.trail_length;
    model.p[k_pangle] = start.trail_angle_deg * k_pi / 180.0;
    model.trail_spacing = initial.fwhm_minor / 2.0;

    const std::size_t nn = static_cast<std::size_t>(n * n);
    std::vector<double> weights(pixels.size());
    std::vector<double> curvature(nn);
    std::vector<double> slope(static_cast<std::size_t>(n));
    std::vector<double> trial_matrix(nn);
    std::vector<double> step(static_cast<std::size_t>(n));
    double grad[k_count];

    // Fills the weights from the model's own prediction of each pixel's
    // noise, then the curvature matrix and slope vector. Returns chi2.
    const auto linearize = [&]() {
        std::fill(curvature.begin(), curvature.end(), 0.0);
        std::fill(slope.begin(), slope.end(), 0.0);
        double chi2 = 0.0;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            double value = 0.0;
            double star = 0.0;
            evaluate(model, pixels[i], value, star, grad);
            double variance = pixels[i].noise2;
            if (frame.electrons_per_adu > 0.0) {
                variance += std::max(star, 0.0) / frame.electrons_per_adu;
            }
            const double w = 1.0 / variance;
            weights[i] = w;
            const double r = pixels[i].value - value;
            chi2 += w * r * r;
            for (int a = 0; a < n; ++a) {
                const double ga = grad[free[static_cast<std::size_t>(a)]];
                slope[static_cast<std::size_t>(a)] += w * ga * r;
                for (int b = 0; b <= a; ++b) {
                    curvature[static_cast<std::size_t>(a * n + b)] += w * ga *
                        grad[free[static_cast<std::size_t>(b)]];
                }
            }
        }
        for (int a = 0; a < n; ++a) {
            for (int b = a + 1; b < n; ++b) {
                curvature[static_cast<std::size_t>(a * n + b)] =
                    curvature[static_cast<std::size_t>(b * n + a)];
            }
        }
        return chi2;
    };

    double lambda = 1.0e-3;
    bool converged = false;
    bool moved = false;
    double chi2 = linearize();
    for (out.iterations = 0; out.iterations < options.max_iterations;
        ++out.iterations) {
        bool accepted = false;
        double gain = 0.0;
        double shift = 0.0;
        for (int attempt = 0; attempt < 12; ++attempt) {
            trial_matrix = curvature;
            for (int a = 0; a < n; ++a) {
                trial_matrix[static_cast<std::size_t>(a * n + a)] *=
                    1.0 + lambda;
            }
            step = slope;
            if (!cholesky_factor(trial_matrix, n)) {
                lambda *= 10.0;
                continue;
            }
            cholesky_solve(trial_matrix, n, step);
            Model trial = model;
            for (int a = 0; a < n; ++a) {
                trial.p[free[static_cast<std::size_t>(a)]] +=
                    step[static_cast<std::size_t>(a)];
            }
            if (!trial.valid()) {
                lambda *= 10.0;
                continue;
            }
            const double trial_chi2 = chi2_of(trial, pixels, weights);
            if (trial_chi2 < chi2) {
                gain = (chi2 - trial_chi2) / std::max(chi2, 1.0e-300);
                shift = std::hypot(trial.p[k_px] - model.p[k_px],
                    trial.p[k_py] - model.p[k_py]);
                model = trial;
                lambda = std::max(lambda / 10.0, 1.0e-9);
                accepted = true;
                moved = true;
                break;
            }
            lambda *= 10.0;
        }
        if (!accepted) {
            // Nothing better nearby: this is the minimum, unless no step
            // was ever taken.
            converged = moved;
            break;
        }
        chi2 = linearize();
        if (gain < 1.0e-8 && shift < 1.0e-4) {
            converged = true;
            ++out.iterations;
            break;
        }
    }

    out.x = model.p[k_px];
    out.y = model.p[k_py];
    out.flux = model.p[k_pflux];
    out.background = model.p[k_pback];
    out.shape = model.shape();
    out.trail_length = model.p[k_plength];
    out.trail_angle_deg =
        std::fmod(model.p[k_pangle] * 180.0 / k_pi, 180.0);
    if (out.trail_angle_deg < 0.0) {
        out.trail_angle_deg += 180.0;
    }
    out.chi2 = chi2;
    if (!converged) {
        out.failure = moved ? Fit_failure::NotConverged :
            Fit_failure::NoDescent;
        return out;
    }
    if (distance(out.x, out.y) > 0.5 * radius) {
        out.failure = Fit_failure::Wandered;
        return out;
    }

    std::vector<double> covariance;
    if (!invert_spd(curvature, n, covariance)) {
        out.failure = Fit_failure::Singular;
        return out;
    }
    const auto variance_of = [&](int quantity) {
        for (int a = 0; a < n; ++a) {
            if (free[static_cast<std::size_t>(a)] == quantity) {
                return covariance[static_cast<std::size_t>(a * n + a)];
            }
        }
        return 0.0;
    };
    out.sigma_x = std::sqrt(variance_of(k_px));
    out.sigma_y = std::sqrt(variance_of(k_py));
    out.sigma_flux = std::sqrt(variance_of(k_pflux));
    out.sigma_trail_length = std::sqrt(variance_of(k_plength));
    if ((free_mask & k_free_position) != 0 && out.sigma_x > 0.0 &&
        out.sigma_y > 0.0) {
        // Position is first among the free quantities when it is free.
        out.rho = covariance[1] / (out.sigma_x * out.sigma_y);
    }
    return out;
}

}  // namespace objectica
