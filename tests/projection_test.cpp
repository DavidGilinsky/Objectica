// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection_test.cpp
// Purpose:       Tests the tangent-plane projection and the linear solution.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cmath>

#include "projection.hpp"
#include "reference_catalog.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const double k_rad = 3.14159265358979323846 / 180.0;

// True when got and want differ by no more than the tolerance.
bool
near(double got, double want, double tolerance)
{
    return std::fabs(got - want) <= tolerance;
}

// The tangent point must project to the origin, north to positive eta and
// east to positive xi at the tangent of the angle, in degrees. A place 90
// degrees away or opposite the tangent point has no image.
void
test_projection()
{
    double xi = 1.0;
    double eta = 1.0;
    test::check(tan_project(50.0, 20.0, 50.0, 20.0, xi, eta) &&
        xi == 0.0 && eta == 0.0, "the tangent point is the origin");
    // 1 degree due north lies at the tangent of 1 degree.
    test::check(tan_project(50.0, 20.0, 50.0, 21.0, xi, eta) &&
        near(xi, 0.0, 1e-13) &&
        near(eta, std::tan(1.0 * k_rad) / k_rad, 1e-12), "due north");
    // East is positive xi; on the equator 1 degree of right ascension is
    // 1 degree of sky.
    test::check(tan_project(50.0, 0.0, 51.0, 0.0, xi, eta) &&
        near(xi, std::tan(1.0 * k_rad) / k_rad, 1e-12) &&
        near(eta, 0.0, 1e-13), "due east on the equator");
    // A star on the same declination circle falls north of the straight
    // line east, since that circle curves toward the pole.
    test::check(tan_project(50.0, 60.0, 51.0, 60.0, xi, eta) && xi > 0.0 &&
        eta > 0.0 && eta < 0.01, "a declination circle curves");
    test::check(!tan_project(50.0, 20.0, 230.0, -20.0, xi, eta),
        "the opposite point has no image");
    test::check(!tan_project(50.0, 20.0, 140.0, 0.0, xi, eta),
        "90 degrees away has no image");
}

// From 4 tangent points, 2 near the pole and 2 near 0 hours, a grid of plane
// positions taken to the sky and back must return to itself, with the
// distance on the sky the arc tangent of the distance on the plane.
void
test_round_trip()
{
    const double centers[4][2] = {{120.0, 31.5}, {359.95, 80.0},
        {0.02, -45.0}, {200.0, 89.5}};
    double worst = 0.0;
    for (const auto &c : centers) {
        for (double dx = -1.5; dx <= 1.5; dx += 0.75) {
            for (double dy = -1.5; dy <= 1.5; dy += 0.75) {
                double ra = 0.0;
                double dec = 0.0;
                double xi = 0.0;
                double eta = 0.0;
                tan_deproject(c[0], c[1], dx, dy, ra, dec);
                test::check(ra >= 0.0 && ra < 360.0,
                    "right ascension within 0 to 360");
                test::check(tan_project(c[0], c[1], ra, dec, xi, eta),
                    "a nearby place has an image");
                worst = std::max(worst, std::hypot(xi - dx, eta - dy));
                // The distance on the sky is the arc tangent of the
                // distance on the plane.
                const double on_sky =
                    angular_separation_deg(c[0], c[1], ra, dec);
                const double on_plane =
                    std::atan(std::hypot(dx, dy) * k_rad) / k_rad;
                worst = std::max(worst, std::fabs(on_sky - on_plane));
            }
        }
    }
    test::check(worst < 1e-11, "plane to sky and back, and the distances");
}

// A linear solution with 1 arcsecond pixels must report its scale, rotation
// and mirroring, north up, turned 30 degrees and with x reversed, and put
// north and east on the right sides. Pixel to sky and back must return the
// pixel, and a matrix that cannot be inverted is refused.
void
test_linear_wcs()
{
    // 1 arcsecond pixels, north up, east to the left: the sky as seen.
    Linear_wcs wcs;
    wcs.crval_ra = 120.0;
    wcs.crval_dec = 31.5;
    wcs.crpix_x = 1499.5;
    wcs.crpix_y = 999.5;
    wcs.cd11 = -1.0 / 3600.0;
    wcs.cd22 = 1.0 / 3600.0;
    test::check(near(wcs_scale_arcsec(wcs), 1.0, 1e-12), "scale");
    test::check(near(wcs_rotation_deg(wcs), 0.0, 1e-12), "north up");
    test::check(!wcs_mirrored(wcs), "east left of north is not mirrored");
    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(wcs, 1499.5, 999.5, ra, dec);
    test::check(near(ra, 120.0, 1e-12) && near(dec, 31.5, 1e-12),
        "the reference pixel is the tangent point");
    pixel_to_sky(wcs, 1499.5, 1999.5, ra, dec);
    test::check(near(ra, 120.0, 1e-10) && dec > 31.5 &&
        near(dec, 31.5 + std::atan(1000.0 / 3600.0 * k_rad) / k_rad, 1e-10),
        "up is north");
    pixel_to_sky(wcs, 2499.5, 999.5, ra, dec);
    test::check(ra < 120.0, "right is west");

    // Turned 30 degrees: the y axis points 30 degrees east of north.
    const double c = std::cos(30.0 * k_rad) / 3600.0;
    const double s = std::sin(30.0 * k_rad) / 3600.0;
    wcs.cd11 = -c;
    wcs.cd12 = s;
    wcs.cd21 = s;
    wcs.cd22 = c;
    test::check(near(wcs_rotation_deg(wcs), 30.0, 1e-10) &&
        !wcs_mirrored(wcs) && near(wcs_scale_arcsec(wcs), 1.0, 1e-12),
        "turned 30 degrees");
    pixel_to_sky(wcs, 1499.5, 1999.5, ra, dec);
    test::check(ra > 120.0 && dec > 31.5, "up is now north and east");
    // The same with x reversed is a mirror image.
    wcs.cd11 = c;
    wcs.cd21 = -s;
    test::check(near(wcs_rotation_deg(wcs), 30.0, 1e-10) &&
        wcs_mirrored(wcs), "x reversed is mirrored");

    double worst = 0.0;
    for (double x = 0.0; x <= 3000.0; x += 600.0) {
        for (double y = 0.0; y <= 2000.0; y += 500.0) {
            double bx = 0.0;
            double by = 0.0;
            pixel_to_sky(wcs, x, y, ra, dec);
            test::check(sky_to_pixel(wcs, ra, dec, bx, by),
                "a place in the frame has a pixel");
            worst = std::max(worst, std::hypot(bx - x, by - y));
        }
    }
    test::check(worst < 1e-8, "pixel to sky and back");
    Linear_wcs flat = wcs;
    flat.cd11 = 0.0;
    flat.cd12 = 0.0;
    double x = 0.0;
    double y = 0.0;
    test::check(!sky_to_pixel(flat, 120.0, 31.5, x, y),
        "a matrix that cannot be inverted is refused");
}

// poly_terms must count the terms of orders 1, 3, 5 and 6, and poly_basis
// must put each power u^p v^q where poly_index says, in order of degree.
void
test_polynomial()
{
    test::check_eq(poly_terms(1), 3, "a linear polynomial has 3 terms");
    test::check_eq(poly_terms(3), 10, "a cubic has 10");
    test::check_eq(poly_terms(5), 21, "order 5 has 21");
    test::check_eq(poly_terms(6), 28, "order 6 has 28");
    double basis[28];
    poly_basis(6, 1.5, -0.5, basis);
    bool right = true;
    int count = 0;
    for (int p = 0; p <= 6; ++p) {
        for (int q = 0; p + q <= 6; ++q) {
            right = right && near(basis[poly_index(p, q)],
                std::pow(1.5, p) * std::pow(-0.5, q), 1e-12);
            ++count;
        }
    }
    test::check(right && count == 28,
        "every term sits where poly_index says");
    test::check(poly_index(0, 0) == 0 && poly_index(1, 0) == 1 &&
        poly_index(0, 1) == 2 && poly_index(2, 0) == 3 &&
        poly_index(0, 2) == 5, "terms in order of degree, then of v");
}

// With no distortion a Sky_wcs must be its linear solution. With SIP terms
// that move the corner about 9 pixels, the forward polynomials must follow
// the SIP definition, pixel to sky and back must hold to a millionth of a
// pixel, and the fitted reverse polynomials to 0.005 pixel.
void
test_distortion()
{
    const int width = 4000;
    const int height = 3000;
    Sky_wcs wcs;
    wcs.linear.crval_ra = 10.0;
    wcs.linear.crval_dec = -35.0;
    wcs.linear.crpix_x = 0.5 * (width - 1);
    wcs.linear.crpix_y = 0.5 * (height - 1);
    wcs.linear.cd11 = -2.0e-4;
    wcs.linear.cd12 = 3.0e-5;
    wcs.linear.cd21 = 3.1e-5;
    wcs.linear.cd22 = 2.0e-4;

    // With no distortion it is the linear solution.
    double ra = 0.0;
    double dec = 0.0;
    double ra_linear = 0.0;
    double dec_linear = 0.0;
    pixel_to_sky(wcs, 123.0, 2345.0, ra, dec);
    pixel_to_sky(wcs.linear, 123.0, 2345.0, ra_linear, dec_linear);
    test::check(ra == ra_linear && dec == dec_linear,
        "order 0 is the linear solution");
    test::check(fit_sip_reverse(wcs, width, height) == 0.0 &&
        wcs.inverse_order == 0 && sip_largest_shift(wcs, width, height) ==
        0.0, "and has no reverse to fit");

    // A cubic that moves the corner by 9 pixels, and terms of every kind.
    const double r = 0.5 * std::hypot(width, height);
    wcs.order = 4;
    wcs.a[static_cast<std::size_t>(poly_index(3, 0))] = 9.0 / (r * r * r);
    wcs.a[static_cast<std::size_t>(poly_index(1, 2))] = 9.0 / (r * r * r);
    wcs.b[static_cast<std::size_t>(poly_index(2, 1))] = 9.0 / (r * r * r);
    wcs.b[static_cast<std::size_t>(poly_index(0, 3))] = 9.0 / (r * r * r);
    wcs.a[static_cast<std::size_t>(poly_index(2, 0))] = 1.0 / (r * r);
    wcs.b[static_cast<std::size_t>(poly_index(1, 1))] = -0.7 / (r * r);
    wcs.a[static_cast<std::size_t>(poly_index(0, 4))] = 0.5 / (r * r * r * r);
    wcs.b[static_cast<std::size_t>(poly_index(4, 0))] = -0.4 / (r * r * r * r);

    // By the definition: U = u + a u^2 + ..., then the linear solution.
    const double u = 1500.0;
    const double v = -900.0;
    double big_u = 0.0;
    double big_v = 0.0;
    sip_forward(wcs, u, v, big_u, big_v);
    const double k = 9.0 / (r * r * r);
    test::check(near(big_u, u + k * u * u * u + k * u * v * v +
        u * u / (r * r) + 0.5 * v * v * v * v / (r * r * r * r), 1e-9) &&
        near(big_v, v + k * u * u * v + k * v * v * v -
        0.7 * u * v / (r * r) - 0.4 * u * u * u * u / (r * r * r * r), 1e-9),
        "the forward polynomials are the SIP definition");
    pixel_to_sky(wcs, wcs.linear.crpix_x + u, wcs.linear.crpix_y + v, ra,
        dec);
    pixel_to_sky(wcs.linear, wcs.linear.crpix_x + big_u,
        wcs.linear.crpix_y + big_v, ra_linear, dec_linear);
    test::check(ra == ra_linear && dec == dec_linear,
        "and the linear solution is applied to what they give");
    const double shift = sip_largest_shift(wcs, width, height);
    test::check(shift > 8.0 && shift < 12.0,
        "the corner moves about 9 pixels, got " + std::to_string(shift));

    // There and back over the whole frame.
    double worst = 0.0;
    bool all = true;
    for (int j = 0; j <= 20; ++j) {
        for (int i = 0; i <= 20; ++i) {
            const double x = (width - 1.0) * i / 20.0;
            const double y = (height - 1.0) * j / 20.0;
            double back_x = 0.0;
            double back_y = 0.0;
            pixel_to_sky(wcs, x, y, ra, dec);
            all = all && sky_to_pixel(wcs, ra, dec, back_x, back_y);
            worst = std::max(worst, std::hypot(back_x - x, back_y - y));
        }
    }
    test::check(all && worst < 1.0e-6,
        "pixel to sky and back within a millionth of a pixel, got " +
        std::to_string(worst));

    // The reverse polynomials, for software that stops at them.
    const double left = fit_sip_reverse(wcs, width, height);
    test::check(wcs.inverse_order == 6, "the reverse is fitted to order 6");
    test::check(left >= 0.0 && left < 0.005,
        "and is good to 0.005 pixel, got " + std::to_string(left));
    double basis[28];
    poly_basis(6, big_u, big_v, basis);
    double back_u = big_u;
    double back_v = big_v;
    for (int n = 0; n < 28; ++n) {
        back_u += wcs.ap[static_cast<std::size_t>(n)] * basis[n];
        back_v += wcs.bp[static_cast<std::size_t>(n)] * basis[n];
    }
    test::check(std::hypot(back_u - u, back_v - v) <= left + 1.0e-9,
        "applied by their definition they return the pixel");

    // Behind the tangent point there is no pixel.
    double x = 0.0;
    double y = 0.0;
    test::check(!sky_to_pixel(wcs, 190.0, 35.0, x, y),
        "the far side of the sky has no pixel");
}

}  // namespace

// Runs the projection tests: the tangent plane, the round trip, the linear
// solution, the polynomial terms and the distortion.
int
main()
{
    test_projection();
    test_round_trip();
    test_linear_wcs();
    test_polynomial();
    test_distortion();
    return test::test_result();
}
