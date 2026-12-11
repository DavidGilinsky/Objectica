// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          projection_test.cpp
// Purpose:       Tests the tangent-plane projection and the linear solution.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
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

bool
near(double got, double want, double tolerance)
{
    return std::fabs(got - want) <= tolerance;
}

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

}  // namespace

int
main()
{
    test_projection();
    test_round_trip();
    test_linear_wcs();
    return test::test_result();
}
