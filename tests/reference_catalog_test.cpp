// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/reference_catalog_test.cpp
// Purpose:       Tests separations on the sky, proper motion to a date and its
//                uncertainty, and the choice of a cone's stars.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <limits>
#include <vector>

#include "reference_catalog.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const double k_nan = std::numeric_limits<double>::quiet_NaN();

// True when got and want differ by no more than the tolerance.
bool
near(double got, double want, double tolerance)
{
    return std::fabs(got - want) <= tolerance;
}

// A catalog row at a place (degrees) with G magnitude g, epoch 2016, no
// proper motion, small uncertainties, both colors and a good fit. The source
// id is 1000 times g.
Catalog_row
row_at(double ra, double dec, double g)
{
    Catalog_row r;
    r.source_id = static_cast<std::int64_t>(g * 1000.0);
    r.ra_deg = ra;
    r.dec_deg = dec;
    r.ra_error_mas = 0.03;
    r.dec_error_mas = 0.04;
    r.pm_ra_mas_yr = 0.0;
    r.pm_dec_mas_yr = 0.0;
    r.pm_ra_error = 0.02;
    r.pm_dec_error = 0.05;
    r.epoch_year = 2016.0;
    r.g_mag = g;
    r.bp_mag = g + 0.4;
    r.rp_mag = g - 0.5;
    r.ruwe = 1.0;
    return r;
}

// Separations on the sky must be right along the equator, in declination,
// across the pole and across 0 hours, and julian_year must give 2000 at
// J2000 and 2010 after 3652.5 days.
void
test_separation()
{
    test::check(near(angular_separation_deg(10.0, 0.0, 11.0, 0.0), 1.0,
        1e-12), "1 degree along the equator");
    test::check(near(angular_separation_deg(10.0, 20.0, 10.0, 20.5), 0.5,
        1e-12), "half a degree in declination");
    // Across the pole: 0.1 degree from it on opposite sides.
    test::check(near(angular_separation_deg(10.0, 89.9, 190.0, 89.9), 0.2,
        1e-10), "across the pole");
    // At declination 60 a degree of right ascension is half a degree.
    test::check(near(angular_separation_deg(0.0, 60.0, 0.01, 60.0), 0.005,
        1e-7), "right ascension shrinks with declination");
    test::check(near(angular_separation_deg(359.9, 0.0, 0.1, 0.0), 0.2,
        1e-10), "across 0 hours");
    test::check(near(julian_year(2451545.0), 2000.0, 1e-12), "J2000");
    test::check(near(julian_year(2451545.0 + 3652.5), 2010.0, 1e-12),
        "10 Julian years on");
}

// A star with proper motion taken 10 years forward and back must move by the
// motion times the years, with right ascension allowing for declination,
// and its uncertainty must grow with the years. A star moving over the pole
// keeps a valid declination and turns 180 degrees in right ascension.
void
test_motion()
{
    // 100 mas a year east and 50 north for 10 years, at declination 60:
    // 1 arcsecond on the sky east is 2 arcseconds of right ascension.
    Catalog_row r = row_at(100.0, 60.0, 12.0);
    r.pm_ra_mas_yr = 100.0;
    r.pm_dec_mas_yr = 50.0;
    const Reference_star s = propagate(r, 2026.0);
    test::check(near((s.ra_deg - 100.0) * 3600.0, 2.0, 2e-5),
        "right ascension moved 2 arcseconds");
    test::check(near((s.dec_deg - 60.0) * 3600.0, 0.5, 2e-5),
        "declination moved half an arcsecond");
    test::check(near(s.sigma_ra_mas, std::hypot(0.03, 0.2), 1e-12),
        "uncertainty along right ascension grows with the years");
    test::check(near(s.sigma_dec_mas, std::hypot(0.04, 0.5), 1e-12),
        "uncertainty along declination grows with the years");
    test::check_eq(static_cast<int>(s.flags), 0, "an ordinary star");

    // Backward in time moves the other way.
    const Reference_star back = propagate(r, 2006.0);
    test::check(near((back.dec_deg - 60.0) * 3600.0, -0.5, 2e-5),
        "ten years earlier, half an arcsecond south");

    // At the catalog's epoch nothing moves.
    const Reference_star same = propagate(r, 2016.0);
    test::check(near(same.ra_deg, 100.0, 1e-12) &&
        near(same.dec_deg, 60.0, 1e-12), "no motion at the epoch");
    test::check(near(same.sigma_ra_mas, 0.03, 1e-12), "catalog uncertainty");

    // A star 1 arcsecond from the pole moving 0.5 arcsecond a year north
    // crosses it: the declination stays valid and the right ascension
    // turns by 180 degrees.
    Catalog_row polar = row_at(30.0, 90.0 - 1.0 / 3600.0, 12.0);
    polar.pm_dec_mas_yr = 500.0;
    const Reference_star over = propagate(polar, 2026.0);
    test::check(over.dec_deg <= 90.0 &&
        near((90.0 - over.dec_deg) * 3600.0, 4.0, 1e-3),
        "over the pole, 4 arcseconds down the far side");
    test::check(near(over.ra_deg, 210.0, 1e-6), "on the far side");
}

// A row with no proper motion, no color and the duplicated mark must carry
// those 3 flags and stay where the catalog has it, and a RUWE of 2.3 must be
// marked as a poor fit.
void
test_flags()
{
    Catalog_row r = row_at(10.0, 10.0, 15.0);
    r.pm_ra_mas_yr = k_nan;
    r.pm_dec_mas_yr = k_nan;
    r.pm_ra_error = k_nan;
    r.pm_dec_error = k_nan;
    r.bp_mag = k_nan;
    r.ruwe = k_nan;
    r.duplicated = true;
    const Reference_star s = propagate(r, 2030.0);
    test::check_eq(static_cast<int>(s.flags),
        k_ref_no_proper_motion | k_ref_no_color | k_ref_duplicated,
        "no motion, no color, duplicated");
    test::check(s.ra_deg == 10.0 && s.dec_deg == 10.0,
        "a star with no proper motion is left where the catalog has it");
    test::check_eq(s.pm_ra_mas_yr, 0.0, "its motion reads as 0");

    Catalog_row wobbly = row_at(10.0, 10.0, 15.0);
    wobbly.ruwe = 2.3;
    test::check_eq(static_cast<int>(propagate(wobbly, 2026.0).flags),
        static_cast<int>(k_ref_poor_fit), "a poor fit is marked");
}

// Of 6 rows, a cone of 0.5 degree to magnitude 17 at 2026 must return 3,
// brightest first: not the star outside, the one too faint or the one with
// no magnitude, but the one proper motion carried in. At 2016 that one is
// still outside.
void
test_cone()
{
    std::vector<Catalog_row> rows;
    rows.push_back(row_at(50.0, 20.0, 14.0));       // center
    rows.push_back(row_at(50.0, 20.4, 11.0));       // inside, brighter
    rows.push_back(row_at(50.0, 20.6, 10.0));       // outside
    rows.push_back(row_at(50.1, 20.0, 18.5));       // too faint
    Catalog_row dark = row_at(50.0, 20.1, 12.0);    // no magnitude
    dark.g_mag = k_nan;
    rows.push_back(dark);
    // 2 arcseconds outside in 2016, moving inward 1 arcsecond a year.
    Catalog_row mover = row_at(50.0, 20.5 + 2.0 / 3600.0, 13.0);
    mover.pm_dec_mas_yr = -1000.0;
    rows.push_back(mover);

    Cone cone;
    cone.ra_deg = 50.0;
    cone.dec_deg = 20.0;
    cone.radius_deg = 0.5;
    cone.faintest = 17.0;
    cone.epoch_year = 2026.0;
    const std::vector<Reference_star> at_2026 = select_cone(rows, cone);
    test::check_eq(at_2026.size(), std::size_t(3),
        "center, the inside star and the one that moved in");
    test::check(at_2026.size() == 3 && at_2026[0].g_mag == 11.0 &&
        at_2026[1].g_mag == 13.0 && at_2026[2].g_mag == 14.0,
        "brightest first");

    cone.epoch_year = 2016.0;
    test::check_eq(select_cone(rows, cone).size(), std::size_t(2),
        "at the catalog's epoch the mover is still outside");
}

}  // namespace

// Runs the reference catalog tests: separations, proper motion, flags and
// the cone.
int
main()
{
    test_separation();
    test_motion();
    test_flags();
    test_cone();
    return test::test_result();
}
