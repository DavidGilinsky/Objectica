// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/extract/profile.hpp
// Purpose:       The shape of a star's image: a Moffat or Gaussian profile
//                that may be elongated in any direction, its value and
//                slopes at a point, and its mean over a pixel (design,
//                section 4.4).
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <string>

namespace objectica {

enum class Profile_family {
    Moffat,      // a core with broader wings
    Gaussian     // no wings
};

// "Moffat" or "Gaussian".
std::string profile_family_name(Profile_family family);

// A profile of unit total light centered on the origin:
//
//     q = a dx^2 + 2 b dx dy + c dy^2
//     Moffat:    (beta - 1) sqrt(a c - b^2) / pi * (1 + q)^-beta
//     Gaussian:  sqrt(a c - b^2) / (2 pi) * exp(-q / 2)
//
// (a, b, c) is used in the fits because it has no special case for a round
// star, where an orientation would be undefined. `beta` is the Moffat
// exponent and is ignored for a Gaussian.
struct Shape {
    double a = 1.0;
    double b = 0.0;
    double c = 1.0;
    double beta = 3.0;

    // True when the quadratic form is positive definite and, for a Moffat,
    // the exponent leaves the total light finite.
    bool valid(Profile_family family) const;
};

// The same shape in the terms a person uses.
struct Shape_description {
    double fwhm_major = 0.0;    // full width at half maximum, pixels
    double fwhm_minor = 0.0;
    double fwhm = 0.0;          // geometric mean of the 2
    double elongation = 1.0;    // major over minor, 1 for a round star
    double angle_deg = 0.0;     // of the major axis, from +x toward +y,
                                // in [0, 180); meaningless when round
};

// A shape from a description. `fwhm_major` is in pixels, `elongation` is
// major over minor (1 or more), `angle_deg` is the major axis's direction
// from +x toward +y. Throws std::runtime_error when the width is not
// positive or the elongation is under 1.
Shape make_shape(Profile_family family, double fwhm_major,
    double elongation, double angle_deg, double beta);
// The widths, elongation and angle of a shape. The shape must be valid.
Shape_description describe_shape(Profile_family family, const Shape &shape);

// The profile at one point and its slopes there.
struct Profile_point {
    double value = 0.0;
    double d_dx = 0.0;      // with respect to the offset from the center
    double d_dy = 0.0;
    double d_a = 0.0;
    double d_b = 0.0;
    double d_c = 0.0;
    double d_beta = 0.0;    // 0 for a Gaussian
};

// The profile's value and slopes at offset (dx, dy), in pixels, from the
// center. The shape must be valid.
Profile_point profile_at(Profile_family family, const Shape &shape,
    double dx, double dy);

// The mean of the profile, and of each slope, over the unit pixel centered
// at offset (dx, dy) from the star. With `fine` the pixel is integrated on
// a 3 x 3 Gauss-Legendre grid, exact for a surface of degree 5; without it
// the value at the pixel's center is used, which is enough far from the
// star.
Profile_point profile_over_pixel(Profile_family family, const Shape &shape,
    double dx, double dy, bool fine);

}  // namespace objectica
