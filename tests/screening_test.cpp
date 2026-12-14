// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          screening_test.cpp
// Purpose:       Tests of screening.cpp: the astrometric place and H, G
//                magnitude against rows of saved JPL Horizons tables
//                (tests/two_body_reference.hpp), the drift model against
//                the research report's table, and the screening of an
//                invented orbit catalog whose answer is known by
//                construction.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "earth_approx.hpp"
#include "screening.hpp"
#include "test_util.hpp"
#include "two_body_reference.hpp"

using namespace objectica;

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_degree = k_pi / 180.0;

// Against Horizons over 2 days from the elements' epoch, with Horizons' own
// Earth. Largest found: 0.0094 arcsecond, which is the Sun's own motion
// during the light-time, left out here; 0.0006 magnitude (Horizons prints
// 3 decimals); 6e-8 au; 0.003 degree of phase.
constexpr double k_place_limit_arcsec = 0.02;
constexpr double k_magnitude_limit = 0.0015;
constexpr double k_distance_limit_au = 2.0e-7;
constexpr double k_phase_limit_deg = 0.006;

// The elements of a saved Horizons object at the epoch JD 2461347.5 (TT),
// with its angles and mean motion turned from degrees to radians.
Elements
elements_of_object(const two_body_reference::Horizons_object &o)
{
    Elements el;
    el.epoch_jd_tt = 2461347.5;
    el.semimajor_axis_au = o.a;
    el.eccentricity = o.e;
    el.inclination = o.inclination * k_degree;
    el.ascending_node = o.node * k_degree;
    el.arg_perihelion = o.perihelion * k_degree;
    el.mean_anomaly = o.mean_anomaly * k_degree;
    el.mean_motion = o.mean_motion * k_degree;
    return el;
}

// With Horizons' own Earth, every saved row's place, magnitude, distances
// and phase angle must be matched within the limits above. With the
// approximate Earth the place must be off by something, and by no more than
// that Earth's stated error seen from the object's distance.
void
test_against_horizons()
{
    double worst_place = 0.0;
    double worst_mag = 0.0;
    double worst_distance = 0.0;
    double worst_phase = 0.0;
    double worst_approximate = 0.0;
    for (const two_body_reference::Horizons_object &o :
        two_body_reference::k_horizons) {
        const Elements el = elements_of_object(o);
        for (const two_body_reference::Horizons_row &row : o.rows) {
            Observer observer;
            observer.jd_tt = row.jd_tt;
            observer.heliocentric_au =
                {row.earth_x, row.earth_y, row.earth_z};
            const Sky_prediction p =
                predict_two_body(el, o.h, o.g, observer);
            worst_place = std::max(worst_place, 3600.0 * sky_separation_deg(
                p.ra_deg, p.dec_deg, row.ra_deg, row.dec_deg));
            worst_mag = std::max(worst_mag, std::fabs(p.v_mag - row.v_mag));
            worst_distance = std::max(worst_distance,
                std::fabs(p.r_au - row.r_au));
            worst_distance = std::max(worst_distance,
                std::fabs(p.delta_au - row.delta_au));
            worst_phase = std::max(worst_phase,
                std::fabs(p.phase_deg - row.phase_deg));
            // The same with the approximate Earth: off by no more than its
            // stated error seen from the object's distance.
            observer.heliocentric_au = approximate_earth(row.jd_tt);
            const Sky_prediction q =
                predict_two_body(el, o.h, o.g, observer);
            const double off = 3600.0 * sky_separation_deg(q.ra_deg,
                q.dec_deg, row.ra_deg, row.dec_deg);
            worst_approximate = std::max(worst_approximate, off /
                (k_approx_earth_error_au / row.delta_au / k_degree * 3600.0));
        }
    }
    test::check(worst_place < k_place_limit_arcsec,
        "places match Horizons within 0.02 arcsecond");
    test::check(worst_mag < k_magnitude_limit,
        "magnitudes match Horizons' printed ones");
    test::check(worst_distance < k_distance_limit_au,
        "distances match Horizons");
    test::check(worst_phase < k_phase_limit_deg,
        "phase angles match Horizons");
    test::check(worst_approximate < 1.0,
        "the approximate Earth costs no more than its stated error");
    test::check(worst_approximate > 0.01,
        "the approximate Earth does cost something");
}

// The light-time of a prediction must be its distance over the speed of
// light, 499.005 s for 1 au, and the place with no light-time must be off by
// 5 to 30 arcseconds for the first saved object.
void
test_light_time()
{
    const two_body_reference::Horizons_object &o =
        two_body_reference::k_horizons[0];
    const two_body_reference::Horizons_row &row = o.rows[0];
    const Elements el = elements_of_object(o);
    Observer observer;
    observer.jd_tt = row.jd_tt;
    observer.heliocentric_au = {row.earth_x, row.earth_y, row.earth_z};
    const Sky_prediction p = predict_two_body(el, o.h, o.g, observer);
    test::check(std::fabs(p.light_time_days -
        p.delta_au / k_light_au_per_day) < 1e-15,
        "light-time is the distance over the speed of light");
    // 1 au takes 499.005 s.
    test::check(std::fabs(86400.0 / k_light_au_per_day - 499.004784) < 1e-5,
        "light crosses 1 au in 499.005 seconds");
    // The place with no light-time is where the body is at the observer's
    // own instant: off by the body's motion in 20 minutes, 14 arcseconds
    // for Eros here.
    const Vec3 now = heliocentric_position(el, row.jd_tt);
    const Vec3 line = {now[0] - row.earth_x, now[1] - row.earth_y,
        now[2] - row.earth_z};
    double ra = std::atan2(line[1], line[0]) / k_degree;
    if (ra < 0.0) {
        ra += 360.0;
    }
    const double dec = std::asin(line[2] / norm(line)) / k_degree;
    const double shift =
        3600.0 * sky_separation_deg(ra, dec, p.ra_deg, p.dec_deg);
    test::check(shift > 5.0 && shift < 30.0,
        "leaving light-time out moves Eros by some 14 arcseconds");
}

// hg_magnitude must give H at unit distances and no phase whatever G is,
// follow the inverse square law, and dim with phase, more for a low G. No H
// gives no magnitude, and no G takes the default slope.
void
test_magnitude()
{
    // At 1 au from both and no phase the magnitude is H whatever G is.
    test::check(std::fabs(hg_magnitude(12.5, 0.15, 1.0, 1.0, 0.0) - 12.5) <
        1e-12, "H at unit distances and no phase");
    test::check(std::fabs(hg_magnitude(12.5, 0.6, 1.0, 1.0, 0.0) - 12.5) <
        1e-12, "G does not matter at no phase");
    // Twice as far from the observer: 5 log10(2) fainter.
    test::check(std::fabs(hg_magnitude(10.0, 0.15, 1.0, 2.0, 0.0) -
        (10.0 + 5.0 * std::log10(2.0))) < 1e-12, "the inverse square law");
    // Phase dims, and dims a low-G body more.
    const double low = hg_magnitude(10.0, 0.05, 1.0, 1.0, 0.5);
    const double high = hg_magnitude(10.0, 0.45, 1.0, 1.0, 0.5);
    test::check(low > high && high > 10.0, "phase dims; low G dims more");
    // No absolute magnitude, no prediction; no slope, the default.
    Elements el;
    el.semimajor_axis_au = 2.5;
    el.eccentricity = 0.1;
    Observer observer;
    observer.heliocentric_au = {-1.0, 0.0, 0.0};
    const double nan = std::nan("");
    test::check(std::isnan(predict_two_body(el, nan, 0.15, observer).v_mag),
        "no H gives no magnitude");
    test::check_eq(predict_two_body(el, 15.0, nan, observer).v_mag,
        predict_two_body(el, 15.0, k_default_slope, observer).v_mag,
        "no G takes the default");
}

// sky_separation_deg in degrees: along the equator, at declination 60
// against the dot product, across 0 hours, over the pole, and 0 for a point
// and itself.
void
test_separation()
{
    test::check(std::fabs(sky_separation_deg(10.0, 0.0, 11.0, 0.0) - 1.0) <
        1e-12, "1 degree along the equator");
    // By the dot product of the 2 directions: cos = sin^2(60) +
    // cos^2(60) cos(1 degree).
    const double by_dot = std::acos(0.75 + 0.25 * std::cos(k_degree)) /
        k_degree;
    test::check(std::fabs(sky_separation_deg(10.0, 60.0, 11.0, 60.0) -
        by_dot) < 1e-9, "1 degree of right ascension at 60 degrees");
    test::check(by_dot > 0.4999 && by_dot < 0.5,
        "which is just under half a degree");
    test::check(std::fabs(sky_separation_deg(359.5, 0.0, 0.5, 0.0) - 1.0) <
        1e-12, "across 0 hours");
    test::check(std::fabs(sky_separation_deg(0.0, 89.0, 180.0, 89.0) - 2.0) <
        1e-10, "over the pole");
    test::check_eq(sky_separation_deg(123.0, -45.0, 123.0, -45.0), 0.0,
        "a point and itself");
}

// two_body_drift_arcsec must give the research report's rows for main-belt
// and near-Earth orbits, grow as the square of the span under 30 days,
// ignore the span's sign, never shrink as the span grows, and at 3 times
// cover the 1 real case of 24 arcseconds after 212 days.
void
test_drift_model()
{
    // The research report's rows.
    test::check(std::fabs(two_body_drift_arcsec(30.0, false) - 1.3) < 1e-9,
        "main belt, 30 days");
    test::check(std::fabs(two_body_drift_arcsec(100.0, false) - 12.8) < 1e-9,
        "main belt, 100 days");
    test::check(std::fabs(two_body_drift_arcsec(500.0, false) - 663.0) < 1e-6,
        "main belt, 500 days");
    test::check(std::fabs(two_body_drift_arcsec(30.0, true) - 130.0) < 1e-9,
        "near-Earth, 30 days");
    test::check(std::fabs(two_body_drift_arcsec(500.0, true) - 1430.0) < 1e-6,
        "near-Earth, 500 days");
    // Quadratic under 30 days, the same for a span before the epoch, never
    // shrinking as the span grows.
    test::check(std::fabs(two_body_drift_arcsec(15.0, false) - 0.325) < 1e-9,
        "a quarter at half the first span");
    test::check_eq(two_body_drift_arcsec(-212.0, false),
        two_body_drift_arcsec(212.0, false), "the span's sign");
    test::check_eq(two_body_drift_arcsec(0.0, true), 0.0, "none at the epoch");
    for (int days = 1; days <= 2000; days += 3) {
        for (const bool near_earth : {false, true}) {
            const double now = two_body_drift_arcsec(days, near_earth);
            const double earlier =
                two_body_drift_arcsec(days - 1, near_earth);
            test::check(now >= earlier, "the drift never shrinks");
        }
    }
    // The one real case in hand when the rule was set: an object 24
    // arcseconds off after 212 days must be inside 3 times the model.
    test::check(3.0 * two_body_drift_arcsec(212.0, false) > 24.0,
        "the margin covers the one real case");
}

// The approximate observer must be on TT and about 1 au from the Sun. A site
// must be an Earth radius from the center, the stated error with no site
// larger by that radius, and a date before 1972 refused.
void
test_observer()
{
    const Leap_table &leap = Leap_table::built_in();
    const Utc_time when = *parse_utc("2026-11-03T06:00:00");
    const Observer center = approximate_observer(when, nullptr, leap);
    // 2026-11-03 06:00 UTC is JD 2461347.75; TT is 69.184 s later.
    test::check(std::fabs(center.jd_tt - (2461347.75 + 69.184 / 86400.0)) <
        1e-9, "the observer's instant in TT");
    const double from_sun = norm(center.heliocentric_au);
    test::check(from_sun > 0.98 && from_sun < 1.02,
        "the Earth is about 1 au from the Sun");
    Geodetic site;
    site.east_longitude = -70.0 * k_degree;
    site.latitude = -30.0 * k_degree;
    site.height_m = 2400.0;
    const Observer at_site = approximate_observer(when, &site, leap);
    const double apart_m = norm({
        at_site.heliocentric_au[0] - center.heliocentric_au[0],
        at_site.heliocentric_au[1] - center.heliocentric_au[1],
        at_site.heliocentric_au[2] - center.heliocentric_au[2]}) * k_au_m;
    test::check(apart_m > 6.35e6 && apart_m < 6.39e6,
        "a site is an Earth radius from the center");
    test::check(center.position_error_au > at_site.position_error_au,
        "with no site the stated error is larger");
    test::check(std::fabs((center.position_error_au -
        at_site.position_error_au) * k_au_m - 6378137.0) < 1.0,
        "larger by the Earth's radius");
    bool threw = false;
    try {
        approximate_observer(*parse_utc("1965-01-01T00:00:00"), nullptr,
            leap);
    } catch (const std::domain_error &) {
        threw = true;
    }
    test::check(threw, "a date before 1972 is refused");
}

// The shift of Eros between a site and the Earth's center, against the
// same shift in 2 saved Horizons tables. The approximate Earth's error is
// the same in both places and drops out, so this holds the site's vector,
// its direction included, to Horizons. Largest difference found: 0.0001
// arcsecond, of shifts between 1.0 and 3.2 arcseconds.
void
test_site_parallax()
{
    const Leap_table &leap = Leap_table::built_in();
    const Elements el =
        elements_of_object(two_body_reference::k_horizons[0]);
    Geodetic site;
    site.east_longitude =
        two_body_reference::k_site_east_longitude_deg * k_degree;
    site.latitude = two_body_reference::k_site_latitude_deg * k_degree;
    site.height_m = two_body_reference::k_site_height_km * 1000.0;
    double worst = 0.0;
    double smallest_shift = 1e9;
    for (const two_body_reference::Parallax_row &row :
        two_body_reference::k_parallax) {
        Utc_time utc;
        utc.ns = std::llround((row.jd_ut - 2440587.5) * 86400.0e9);
        const Sky_prediction at_site = predict_two_body(el, 10.4, 0.46,
            approximate_observer(utc, &site, leap));
        const Sky_prediction at_center = predict_two_body(el, 10.4, 0.46,
            approximate_observer(utc, nullptr, leap));
        const double cos_dec = std::cos(row.center_dec_deg * k_degree);
        const double got_east =
            (at_site.ra_deg - at_center.ra_deg) * cos_dec * 3600.0;
        const double got_north =
            (at_site.dec_deg - at_center.dec_deg) * 3600.0;
        const double want_east =
            (row.site_ra_deg - row.center_ra_deg) * cos_dec * 3600.0;
        const double want_north =
            (row.site_dec_deg - row.center_dec_deg) * 3600.0;
        worst = std::max(worst,
            std::hypot(got_east - want_east, got_north - want_north));
        smallest_shift = std::min(smallest_shift,
            std::hypot(want_east, want_north));
    }
    test::check(smallest_shift > 0.9,
        "the site shifts Eros by about 1 arcsecond or more in every row");
    test::check(worst < 0.005,
        "the shift from center to site matches Horizons");
}

// An orbit record at the epoch JD 2461347.5 (TT) from elements with angles
// in degrees, with the mean motion from the semimajor axis, absolute
// magnitude h, G of 0.15 and the near-Earth flag as asked.
Orbit_record
record_of(const char *packed, double a, double e, double incl_deg,
    double node_deg, double peri_deg, double mean_deg, float h,
    bool near_earth)
{
    Orbit_record r{};
    std::snprintf(r.packed, sizeof r.packed, "%s", packed);
    r.epoch_jd_tt = 2461347.5;
    r.semimajor_axis_au = a;
    r.eccentricity = e;
    r.inclination = incl_deg * k_degree;
    r.ascending_node = node_deg * k_degree;
    r.arg_perihelion = peri_deg * k_degree;
    r.mean_anomaly = mean_deg * k_degree;
    // Gauss's constant over a^1.5, radians a day.
    r.mean_motion = 0.01720209895 / std::pow(a, 1.5);
    r.h = h;
    r.g = 0.15f;
    r.flags = near_earth ? 0x0800 : 0;
    return r;
}

// An invented catalog around a field centered on its first object: the
// screening must return 4 candidates, brightest first and the one with no H
// last, with status, margin, rate and direction of motion as the rule gives
// them. Also covers no second observer, a brightness limit, no near-Earth
// reach, an object just outside the field, an old orbit's capped margin, 1
// thread, and an empty catalog.
void
test_screening()
{
    const Leap_table &leap = Leap_table::built_in();
    const Utc_time when = *parse_utc("2026-11-13T06:00:00");
    const Observer observer = approximate_observer(when, nullptr, leap);
    Utc_time after = when;
    after.ns += 600LL * 1000000000LL;
    const Observer later = approximate_observer(after, nullptr, leap);

    Orbit_catalog catalog;
    // The object the field is centered on, and a faint one on the same
    // orbit a little behind it.
    catalog.records.push_back(record_of("00101", 2.6, 0.12, 8.0, 40.0,
        100.0, 200.0, 12.0f, false));
    catalog.records.push_back(record_of("00102", 2.6, 0.12, 8.0, 40.0,
        100.0, 199.9, 19.5f, false));
    // No absolute magnitude, close to the first.
    catalog.records.push_back(record_of("00103", 2.6, 0.12, 8.0, 40.0,
        100.0, 200.05, std::nanf(""), false));
    // Somewhere else altogether.
    catalog.records.push_back(record_of("00104", 3.1, 0.05, 2.0, 200.0,
        10.0, 20.0, 10.0f, false));
    // Not an ellipse: passed over, not fatal.
    catalog.records.push_back(record_of("00105", 2.6, 1.3, 8.0, 40.0,
        100.0, 200.0, 12.0f, false));

    const Sky_prediction target = predict_two_body(
        elements_of(catalog.records[0]), 12.0, 0.15, observer);
    Screen_field field;
    field.ra_deg = target.ra_deg;
    field.dec_deg = target.dec_deg;
    field.radius_deg = 1.0;

    // 2 more, placed by construction: one on the orbit 1.3 degrees along,
    // marked near-Earth; found by stepping the mean anomaly until it is
    // between 1.2 and 1.6 degrees off.
    double step = 0.3;
    Orbit_record reach = catalog.records[0];
    for (int i = 0; i < 200; ++i) {
        reach = record_of("K26A00A", 2.6, 0.12, 8.0, 40.0, 100.0,
            200.0 + step, 12.5f, true);
        const Sky_prediction p = predict_two_body(elements_of(reach),
            12.5, 0.15, observer);
        const double off = sky_separation_deg(field.ra_deg, field.dec_deg,
            p.ra_deg, p.dec_deg);
        if (off > 1.2 && off < 1.6) {
            break;
        }
        step += 0.1;
    }
    catalog.records.push_back(reach);
    // The same place, not marked near-Earth: outside the margin, left out.
    Orbit_record outside = reach;
    std::snprintf(outside.packed, sizeof outside.packed, "00106");
    outside.flags = 0;
    catalog.records.push_back(outside);

    Screen_options options;
    const std::vector<Screen_candidate> all =
        screen_two_body(catalog, observer, &later, field, options);
    test::check_eq(static_cast<int>(all.size()), 4, "4 candidates");
    if (all.size() != 4) {
        return;
    }
    // Brightest first, the one of unknown brightness last.
    test::check_eq(std::string(catalog.records[all[0].index].packed),
        std::string("00101"), "the target comes first");
    test::check_eq(std::string(catalog.records[all[1].index].packed),
        std::string("K26A00A"), "then the near-Earth object");
    test::check_eq(std::string(catalog.records[all[2].index].packed),
        std::string("00102"), "then the faint one");
    test::check_eq(std::string(catalog.records[all[3].index].packed),
        std::string("00103"), "the one of unknown brightness last");
    test::check(all[0].status == Screen_status::InField, "target in field");
    test::check(all[0].from_center_deg < 1e-9, "target at the center");
    test::check(all[1].status == Screen_status::NearEarthReach,
        "the near-Earth object is kept for its reach");
    test::check(all[1].from_center_deg > 1.2 && all[1].from_center_deg < 1.6,
        "and is where it was put");
    test::check(std::isnan(all[3].at.v_mag), "no magnitude without H");
    test::check(std::fabs(all[0].span_days - (observer.jd_tt - 2461347.5)) <
        1e-12, "days from the orbit's epoch");
    // The margin: 3 times the drift model, plus the observer's error seen
    // from the object's distance.
    const double want_margin = 3.0 * two_body_drift_arcsec(
        all[0].span_days, false) + observer.position_error_au /
        all[0].at.delta_au / k_degree * 3600.0;
    test::check(std::fabs(all[0].margin_arcsec - want_margin) < 1e-9,
        "the margin is the rule's");
    // Motion: the same as 2 predictions 10 minutes apart.
    const Sky_prediction then = predict_two_body(
        elements_of(catalog.records[0]), 12.0, 0.15, later);
    const double moved = 3600.0 * sky_separation_deg(target.ra_deg,
        target.dec_deg, then.ra_deg, then.dec_deg);
    // The 10 minutes are a difference of Julian dates, good to 1 part in
    // 10 million.
    test::check(std::fabs(all[0].rate_arcsec_per_min - moved / 10.0) <
        1e-6 * moved, "the rate is the motion over the minutes");
    test::check(all[0].rate_arcsec_per_min > 0.05 &&
        all[0].rate_arcsec_per_min < 2.0, "a main-belt rate");
    test::check(all[0].motion_pa_deg >= 0.0 && all[0].motion_pa_deg < 360.0,
        "a position angle");
    // A step along the stated angle at the stated rate lands on the later
    // place.
    const double pa = all[0].motion_pa_deg * k_degree;
    const double ra_step = moved / 3600.0 * std::sin(pa) /
        std::cos(target.dec_deg * k_degree);
    const double dec_step = moved / 3600.0 * std::cos(pa);
    test::check(3600.0 * sky_separation_deg(target.ra_deg + ra_step,
        target.dec_deg + dec_step, then.ra_deg, then.dec_deg) < 1e-3,
        "the position angle points at the later place");

    // With no second observer there is no motion.
    const std::vector<Screen_candidate> still =
        screen_two_body(catalog, observer, nullptr, field, options);
    test::check(still.size() == 4 && std::isnan(still[0].rate_arcsec_per_min),
        "no motion without a second observer");

    // A brightness limit drops the faint one and keeps the unknown one.
    options.faintest_v = 18.0;
    const std::vector<Screen_candidate> bright =
        screen_two_body(catalog, observer, &later, field, options);
    test::check_eq(static_cast<int>(bright.size()), 3,
        "the faint one is dropped");
    test::check(all[2].at.v_mag > 18.0, "it was fainter than the limit");
    options.faintest_v = std::nan("");

    // No reach: the near-Earth object goes.
    options.near_earth_reach_deg = 0.0;
    test::check_eq(static_cast<int>(screen_two_body(catalog, observer,
        &later, field, options).size()), 3, "no reach, no near-Earth object");
    options.near_earth_reach_deg = 2.0;

    // A field that ends just short of an object keeps it in the margin.
    Screen_field tight = field;
    tight.radius_deg = all[2].from_center_deg - 1.0 / 3600.0;
    const std::vector<Screen_candidate> edge =
        screen_two_body(catalog, observer, &later, tight, options);
    bool in_margin = false;
    for (const Screen_candidate &c : edge) {
        if (std::string(catalog.records[c.index].packed) == "00102") {
            in_margin = c.status == Screen_status::InMargin;
        }
    }
    test::check(in_margin, "1 arcsecond outside the field is in the margin");
    test::check(all[2].margin_arcsec > 1.0, "the margin is over 1 arcsecond");

    // An orbit 20 years old asks for more margin than is allowed: it is
    // tested with the largest allowed and says so.
    Orbit_catalog old;
    old.records.push_back(catalog.records[0]);
    old.records[0].epoch_jd_tt -= 7300.0;
    old.records[0].mean_anomaly -= 7300.0 * old.records[0].mean_motion;
    const std::vector<Screen_candidate> aged =
        screen_two_body(old, observer, &later, field, options);
    test::check(aged.size() == 1 && aged[0].margin_capped &&
        std::fabs(aged[0].margin_arcsec - 1800.0) < 1e-9,
        "an old orbit's margin is capped at half a degree");
    test::check(aged.size() == 1 && aged[0].from_center_deg < 1e-6,
        "and the same ellipse from an older epoch is at the same place");
    test::check(!all[0].margin_capped, "a fresh orbit's margin is not");

    // The same answer on 1 thread.
    options.threads = 1;
    const std::vector<Screen_candidate> single =
        screen_two_body(catalog, observer, &later, field, options);
    bool same = single.size() == all.size();
    for (std::size_t i = 0; same && i < all.size(); ++i) {
        same = single[i].index == all[i].index &&
            single[i].at.ra_deg == all[i].at.ra_deg;
    }
    test::check(same, "1 thread and many agree");

    // An empty catalog gives nothing.
    test::check(screen_two_body(Orbit_catalog(), observer, &later, field,
        options).empty(), "an empty catalog");
}

}  // namespace

// Runs the screening tests: places against Horizons, light-time, magnitude,
// separation, the drift model, the observer, parallax and the screening.
int
main()
{
    test_against_horizons();
    test_light_time();
    test_magnitude();
    test_separation();
    test_drift_model();
    test_observer();
    test_site_parallax();
    test_screening();
    return test::test_result();
}
