// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/profile.cpp
// Purpose:       Evaluates the star profiles and converts between the fit's
//                shape parameters and width, elongation and angle.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "profile.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;

// q at half maximum: the profile falls to half where q reaches this.
double
half_q(Profile_family family, double beta)
{
    if (family == Profile_family::Gaussian) {
        return 2.0 * std::log(2.0);
    }
    return std::pow(2.0, 1.0 / beta) - 1.0;
}

}  // namespace

// The family's name as text.
std::string
profile_family_name(Profile_family family)
{
    return family == Profile_family::Moffat ? "Moffat" : "Gaussian";
}

// Tests that a, c and the determinant are positive and, for a Moffat, that
// beta is above 1.
bool
Shape::valid(Profile_family family) const
{
    if (!(a > 0.0) || !(c > 0.0) || !(a * c - b * b > 0.0)) {
        return false;
    }
    return family == Profile_family::Gaussian || beta > 1.0;
}

// Turns the 2 widths into the quadratic form's values along the axes and
// rotates them by the angle.
Shape
make_shape(Profile_family family, double fwhm_major, double elongation,
    double angle_deg, double beta)
{
    if (!(fwhm_major > 0.0) || !(elongation >= 1.0)) {
        throw std::runtime_error("star shape: the width must be positive "
                                 "and the elongation at least 1");
    }
    // Along an axis where q = lambda r^2, the full width at half maximum
    // is 2 sqrt(half_q / lambda).
    const double hq = half_q(family, beta);
    const double fwhm_minor = fwhm_major / elongation;
    const double l_major = 4.0 * hq / (fwhm_major * fwhm_major);
    const double l_minor = 4.0 * hq / (fwhm_minor * fwhm_minor);
    const double t = angle_deg * k_pi / 180.0;
    const double ct = std::cos(t);
    const double st = std::sin(t);
    Shape s;
    s.a = l_major * ct * ct + l_minor * st * st;
    s.b = (l_major - l_minor) * ct * st;
    s.c = l_major * st * st + l_minor * ct * ct;
    s.beta = beta;
    return s;
}

// Finds the widths from the eigenvalues of [[a, b], [b, c]] and the angle
// of the major axis, in [0, 180).
Shape_description
describe_shape(Profile_family family, const Shape &shape)
{
    // Eigenvalues of [[a, b], [b, c]]: the smaller belongs to the major
    // axis.
    const double mean = 0.5 * (shape.a + shape.c);
    const double diff = 0.5 * (shape.a - shape.c);
    const double root = std::sqrt(diff * diff + shape.b * shape.b);
    const double l_major = mean - root;
    const double l_minor = mean + root;
    const double hq = half_q(family, shape.beta);
    Shape_description d;
    d.fwhm_major = 2.0 * std::sqrt(hq / l_major);
    d.fwhm_minor = 2.0 * std::sqrt(hq / l_minor);
    d.fwhm = std::sqrt(d.fwhm_major * d.fwhm_minor);
    d.elongation = d.fwhm_major / d.fwhm_minor;
    // The major axis is the eigenvector of the smaller eigenvalue.
    double angle = 0.5 * std::atan2(-2.0 * shape.b, shape.c - shape.a);
    angle = angle * 180.0 / k_pi;
    if (angle < 0.0) {
        angle += 180.0;
    }
    if (angle >= 180.0) {
        angle -= 180.0;
    }
    d.angle_deg = angle;
    return d;
}

// Evaluates the Gaussian or Moffat formula and its analytic slopes.
Profile_point
profile_at(Profile_family family, const Shape &s, double dx, double dy)
{
    const double det = s.a * s.c - s.b * s.b;
    const double q = s.a * dx * dx + 2.0 * s.b * dx * dy + s.c * dy * dy;
    // Slopes of q.
    const double q_dx = 2.0 * (s.a * dx + s.b * dy);
    const double q_dy = 2.0 * (s.b * dx + s.c * dy);
    // Slopes of the logarithm of the normalization, sqrt(det) times a
    // constant.
    const double n_a = 0.5 * s.c / det;
    const double n_b = -s.b / det;
    const double n_c = 0.5 * s.a / det;

    Profile_point p;
    if (family == Profile_family::Gaussian) {
        const double v = std::sqrt(det) / (2.0 * k_pi) * std::exp(-0.5 * q);
        p.value = v;
        p.d_dx = -0.5 * v * q_dx;
        p.d_dy = -0.5 * v * q_dy;
        p.d_a = v * (n_a - 0.5 * dx * dx);
        p.d_b = v * (n_b - dx * dy);
        p.d_c = v * (n_c - 0.5 * dy * dy);
        return p;
    }
    const double u = 1.0 + q;
    const double v =
        (s.beta - 1.0) * std::sqrt(det) / k_pi * std::pow(u, -s.beta);
    const double slope = -s.beta * v / u;    // dv / dq
    p.value = v;
    p.d_dx = slope * q_dx;
    p.d_dy = slope * q_dy;
    p.d_a = v * n_a + slope * dx * dx;
    p.d_b = v * n_b + slope * 2.0 * dx * dy;
    p.d_c = v * n_c + slope * dy * dy;
    p.d_beta = v * (1.0 / (s.beta - 1.0) - std::log(u));
    return p;
}

// The value at the pixel's center, or with `fine` the weighted mean over
// 9 points inside the pixel.
Profile_point
profile_over_pixel(Profile_family family, const Shape &shape, double dx,
    double dy, bool fine)
{
    if (!fine) {
        return profile_at(family, shape, dx, dy);
    }
    // 3-point Gauss-Legendre on [-1/2, 1/2].
    static const double k_node[3] = {-0.3872983346207417, 0.0,
        0.3872983346207417};
    static const double k_weight[3] = {5.0 / 18.0, 8.0 / 18.0, 5.0 / 18.0};
    Profile_point sum;
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            const Profile_point p = profile_at(family, shape,
                dx + k_node[i], dy + k_node[j]);
            const double w = k_weight[i] * k_weight[j];
            sum.value += w * p.value;
            sum.d_dx += w * p.d_dx;
            sum.d_dy += w * p.d_dy;
            sum.d_a += w * p.d_a;
            sum.d_b += w * p.d_b;
            sum.d_c += w * p.d_c;
            sum.d_beta += w * p.d_beta;
        }
    }
    return sum;
}

}  // namespace objectica
