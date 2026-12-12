// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          precise_test.cpp
// Purpose:       Tests of stage 2 that need no data file: the velocity on
//                the ellipse against a difference of positions and against
//                the energy the semimajor axis implies; and the starting
//                state, the observer and the light-time passes through a
//                stand-in ephemeris, whose answer must agree with the
//                two-body prediction of screening.hpp. The stand-in moves
//                the body by its own step-by-step integration, so the 2
//                sides share the starting ellipse and nothing after it.
//                The tests against JPL's files are in assist_test.cpp.
// Created:       2026-12-12
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "earth_approx.hpp"
#include "precise.hpp"
#include "precise_reference.hpp"
#include "screening.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr double k_j2000 = 2451545.0;

Elements
make_elements(double a, double e, double incl_deg, double node_deg,
    double peri_deg, double mean_deg, double epoch)
{
    Elements el;
    el.epoch_jd_tt = epoch;
    el.semimajor_axis_au = a;
    el.eccentricity = e;
    el.inclination = incl_deg * k_deg;
    el.ascending_node = node_deg * k_deg;
    el.arg_perihelion = peri_deg * k_deg;
    el.mean_anomaly = mean_deg * k_deg;
    el.mean_motion = k_gauss / (a * std::sqrt(a));
    return el;
}

double
length(const Vec3 &v)
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

Vec3
difference(const Vec3 &a, const Vec3 &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// A solar system of the Sun alone, which drifts in a straight line from
// the barycenter so that a mistake between the 2 origins shows. The Earth
// is the approximate one of earth_approx.hpp about that Sun. A body is
// moved by fourth-order Runge-Kutta steps of 0.02 day under the Sun's
// attraction.
class Stand_in : public Ephemeris {
public:
    State
    sun(double t) const override
    {
        State s;
        s.position = {0.004 + 1.0e-6 * t, -0.002 + 2.0e-6 * t,
            0.001 - 1.5e-6 * t};
        s.velocity = {1.0e-6, 2.0e-6, -1.5e-6};
        return s;
    }

    State
    earth(double t) const override
    {
        if (!(std::fabs(t) < 20000.0)) {
            throw std::out_of_range("stand-in: outside its span");
        }
        State s = sun(t);
        const Vec3 e = approximate_earth(k_j2000 + t);
        for (int k = 0; k < 3; ++k) {
            s.position[k] += e[k];
        }
        return s;
    }

    std::vector<State>
    propagate(const State &start, double t0,
        const std::vector<double> &times) const override
    {
        std::vector<State> out;
        State s = start;
        double t = t0;
        for (double goal : times) {
            while (t != goal) {
                double h = goal - t;
                if (std::fabs(h) > 0.02) {
                    h = h > 0.0 ? 0.02 : -0.02;
                }
                s = step(s, t, h);
                t = std::fabs(goal - (t + h)) < 1e-13 ? goal : t + h;
            }
            out.push_back(s);
        }
        return out;
    }

    std::string
    description() const override
    {
        return "a stand-in";
    }

private:
    struct Rate {
        Vec3 v;
        Vec3 a;
    };

    Rate
    rate(const State &s, double t) const
    {
        const Vec3 d = difference(s.position, sun(t).position);
        const double r = length(d);
        const double f = -k_gauss * k_gauss / (r * r * r);
        return {s.velocity, {f * d[0], f * d[1], f * d[2]}};
    }

    static State
    advanced(const State &s, const Rate &k, double h)
    {
        State out = s;
        for (int i = 0; i < 3; ++i) {
            out.position[i] += h * k.v[i];
            out.velocity[i] += h * k.a[i];
        }
        return out;
    }

    State
    step(const State &s, double t, double h) const
    {
        const Rate k1 = rate(s, t);
        const Rate k2 = rate(advanced(s, k1, 0.5 * h), t + 0.5 * h);
        const Rate k3 = rate(advanced(s, k2, 0.5 * h), t + 0.5 * h);
        const Rate k4 = rate(advanced(s, k3, h), t + h);
        State out = s;
        for (int i = 0; i < 3; ++i) {
            out.position[i] += h / 6.0 *
                (k1.v[i] + 2.0 * k2.v[i] + 2.0 * k3.v[i] + k4.v[i]);
            out.velocity[i] += h / 6.0 *
                (k1.a[i] + 2.0 * k2.a[i] + 2.0 * k3.a[i] + k4.a[i]);
        }
        return out;
    }
};

const Elements k_cases[] = {
    make_elements(2.7655, 0.0797, 10.59, 80.25, 73.29, 274.42, 2461200.5),
    make_elements(1.4583, 0.2228, 10.83, 304.27, 178.90, 110.78, 2461200.5),
    make_elements(1.2711, 0.8898, 22.26, 265.22, 322.19, 12.5, 2461200.5),
    make_elements(3.9000, 0.0010, 0.02, 10.0, 200.0, 359.9, 2461000.5),
    make_elements(0.9200, 0.1900, 3.30, 204.4, 126.4, 180.0, 2461200.5),
};

void
test_state_on_ellipse()
{
    double worst_place = 0.0;
    double worst_speed = 0.0;
    double worst_energy = 0.0;
    for (const Elements &el : k_cases) {
        for (double days : {0.0, 17.25, -240.5, 800.0}) {
            const double jd = el.epoch_jd_tt + days;
            const State s = heliocentric_state(el, jd);
            const Vec3 p = heliocentric_position(el, jd);
            worst_place = std::max(worst_place,
                length(difference(s.position, p)));
            // Central differences over spans of 1/64 and 1/128 day, which
            // a Julian date holds exactly, combined (Richardson) so that
            // the error left goes as the fourth power of the span.
            const auto diff = [&](double h) {
                const Vec3 ahead = heliocentric_position(el, jd + h);
                const Vec3 behind = heliocentric_position(el, jd - h);
                return Vec3{(ahead[0] - behind[0]) / (2.0 * h),
                    (ahead[1] - behind[1]) / (2.0 * h),
                    (ahead[2] - behind[2]) / (2.0 * h)};
            };
            const Vec3 d1 = diff(1.0 / 64.0);
            const Vec3 d2 = diff(1.0 / 128.0);
            const Vec3 numeric = {(4.0 * d2[0] - d1[0]) / 3.0,
                (4.0 * d2[1] - d1[1]) / 3.0, (4.0 * d2[2] - d1[2]) / 3.0};
            const double speed = length(s.velocity);
            worst_speed = std::max(worst_speed,
                length(difference(s.velocity, numeric)) / speed);
            // The energy the semimajor axis implies (vis-viva).
            const double r = length(s.position);
            const double expected = k_gauss * k_gauss *
                (2.0 / r - 1.0 / el.semimajor_axis_au);
            worst_energy = std::max(worst_energy,
                std::fabs(speed * speed - expected) / expected);
        }
    }
    std::printf("state on the ellipse: place %.1e au from "
        "heliocentric_position, velocity %.1e of the speed from a "
        "difference of positions, energy %.1e from vis-viva\n", worst_place,
        worst_speed, worst_energy);
    test::check(worst_place == 0.0, "the state's place is the position's");
    test::check(worst_speed < 2.0e-9,
        "the velocity is the rate of change of the position");
    test::check(worst_energy < 1.0e-13,
        "the speed has the energy of the semimajor axis");

    // An orbit file rounds the mean motion. The speed must still be the
    // one the semimajor axis implies, or an integrator would be handed a
    // slightly different orbit.
    Elements rounded = k_cases[0];
    rounded.mean_motion *= 1.000001;
    const State r = heliocentric_state(rounded, rounded.epoch_jd_tt);
    const double speed = length(r.velocity);
    const double expected = k_gauss * k_gauss *
        (2.0 / length(r.position) - 1.0 / rounded.semimajor_axis_au);
    test::check(std::fabs(speed * speed - expected) / expected < 1.0e-13,
        "a rounded mean motion does not change the speed");

    // The Gaussian constant squared is the Sun's gravitational parameter,
    // which Horizons states to 17 digits from JPL's own ephemeris; the 2
    // differ by 5e-12 of the value.
    test::check(std::fabs(k_gauss * k_gauss /
        precise_reference::k_keplerian_gm - 1.0) < 1.0e-10,
        "the Gaussian constant agrees with Horizons' value for the Sun");

    Elements bad = k_cases[0];
    bad.eccentricity = 1.0;
    bool threw = false;
    try {
        heliocentric_state(bad, bad.epoch_jd_tt);
    } catch (const std::domain_error &) {
        threw = true;
    }
    test::check(threw, "a parabola is refused");
}

// What screening.hpp makes of the same body, given the stand-in's Sun and
// Earth and its clock. screening.hpp works from the Sun's center and takes
// the Sun as still while the light travels; this Sun moves, so the
// observer is placed from where the Sun was when the light left.
Sky_prediction
two_body_view(const Stand_in &world, const Elements &el,
    const Orbit_start &start, const Precise_observer &obs,
    double light_time_days, double h, double g)
{
    Elements shifted = el;
    shifted.epoch_jd_tt = k_j2000 + start.t;
    Observer o;
    o.jd_tt = k_j2000 + obs.t;
    o.heliocentric_au = difference(obs.barycentric_au,
        world.sun(obs.t - light_time_days).position);
    return predict_two_body(shifted, h, g, o);
}

void
test_against_two_body()
{
    const Stand_in world;
    const Leap_table leap = Leap_table::built_in();
    Geodetic site;
    site.east_longitude = -70.0 * k_deg;
    site.latitude = -30.0 * k_deg;
    site.height_m = 2400.0;
    double worst_place = 0.0;
    double worst_delta = 0.0;
    double worst_mag = 0.0;
    double worst_phase = 0.0;
    const char *when[] = {"2026-06-20T04:00:00", "2026-07-30T09:30:00.5",
        "2026-05-01T01:15:00"};
    for (const Elements &el : k_cases) {
        if (el.epoch_jd_tt != 2461200.5) {
            continue;       // a year of 0.02 day steps proves nothing more
        }
        const Orbit_start start = orbit_start(world, el);
        for (const char *text : when) {
            const Utc_time utc = *parse_utc(text);
            const Precise_observer obs = precise_observer(world, utc, &site,
                leap, Earth_orientation());
            const Sky_prediction a =
                predict_precise(world, start, obs, 15.0, 0.15);
            const Sky_prediction b =
                two_body_view(world, el, start, obs, a.light_time_days,
                15.0, 0.15);
            worst_place = std::max(worst_place, 3600.0 *
                sky_separation_deg(a.ra_deg, a.dec_deg, b.ra_deg, b.dec_deg));
            worst_delta = std::max(worst_delta,
                std::fabs(a.delta_au - b.delta_au));
            worst_delta = std::max(worst_delta, std::fabs(a.r_au - b.r_au));
            worst_delta = std::max(worst_delta, k_light_au_per_day *
                std::fabs(a.light_time_days - b.light_time_days));
            worst_mag = std::max(worst_mag, std::fabs(a.v_mag - b.v_mag));
            worst_phase = std::max(worst_phase,
                std::fabs(a.phase_deg - b.phase_deg));
        }
    }
    std::printf("stand-in against two-body: place %.2e arcsec, distances "
        "%.2e au, magnitude %.1e, phase %.1e deg\n", worst_place,
        worst_delta, worst_mag, worst_phase);
    test::check(worst_place < 1.0e-5,
        "the place agrees with the two-body prediction");
    test::check(worst_delta < 1.0e-10, "the distances agree");
    test::check(worst_mag < 1.0e-8, "the magnitude agrees");
    test::check(worst_phase < 1.0e-7, "the phase angle agrees");
}

void
test_start_and_observer()
{
    const Stand_in world;
    const Leap_table leap = Leap_table::built_in();
    const Elements &el = k_cases[0];
    const Orbit_start start = orbit_start(world, el);
    // TDB is within 0.002 second of TT.
    test::check(std::fabs(start.t - (el.epoch_jd_tt - k_j2000)) * 86400.0 <
        0.002, "the start is at the epoch, in TDB");
    const State on_ellipse = heliocentric_state(el, el.epoch_jd_tt);
    const State sun = world.sun(start.t);
    test::check(length(difference(difference(start.barycentric.position,
        sun.position), on_ellipse.position)) < 1e-15,
        "the start is the ellipse's place moved to the barycenter");
    test::check(length(difference(difference(start.barycentric.velocity,
        sun.velocity), on_ellipse.velocity)) < 1e-17,
        "and its velocity likewise");

    const Utc_time utc = *parse_utc("2026-06-20T04:00:00");
    const Precise_observer center = precise_observer(world, utc, nullptr,
        leap, Earth_orientation());
    Geodetic site;
    site.east_longitude = 30.0 * k_deg;
    site.latitude = 45.0 * k_deg;
    site.height_m = 0.0;
    const Precise_observer there = precise_observer(world, utc, &site, leap,
        Earth_orientation());
    const double apart = k_au_m *
        length(difference(there.barycentric_au, center.barycentric_au));
    test::check(std::fabs(apart - 6367490.0) < 100.0,
        "a site at 45 degrees is 6367 km from the Earth's center");
    test::check(center.t == there.t, "site and center share the instant");
    // The site is where site_position.hpp puts it, on that side of the
    // Earth and not the other.
    const Site_position place =
        site_in_gcrs(site, utc, leap, Earth_orientation());
    const Vec3 offset =
        difference(there.barycentric_au, center.barycentric_au);
    test::check(k_au_m * length(difference(offset, {place.gcrs_m[0] / k_au_m,
        place.gcrs_m[1] / k_au_m, place.gcrs_m[2] / k_au_m})) < 0.01,
        "the site is on its own side of the Earth");
    // The Earth turns 15.04 arcseconds a second, so half a second of UT1 -
    // UTC carries a site at 45 degrees 164 m east.
    Earth_orientation half;
    half.ut1_minus_utc = 0.5;
    const Precise_observer turned = precise_observer(world, utc, &site, leap,
        half);
    const double carried = k_au_m *
        length(difference(turned.barycentric_au, there.barycentric_au));
    test::check(std::fabs(carried - 164.2) < 1.0,
        "UT1 - UTC turns the site with the Earth");
    // 2026-06-20 04:00 UTC is 37 + 32.184 s behind TT.
    const double expected_t = 2461211.5 - k_j2000 +
        (4.0 * 3600.0 + 69.184) / 86400.0;
    test::check(std::fabs(center.t - expected_t) * 86400.0 < 0.002,
        "the observer's clock is TDB");
    test::check(center.leap_seconds_confirmed,
        "an instant the leap second table covers is vouched for");
    const Precise_observer far = precise_observer(world,
        *parse_utc("2035-01-01T00:00:00"), nullptr, leap,
        Earth_orientation());
    test::check(!far.leap_seconds_confirmed,
        "an instant past the table's word is marked");

    bool threw = false;
    try {
        precise_observer(world, *parse_utc("1970-01-01T00:00:00"), nullptr,
            leap, Earth_orientation());
    } catch (const std::domain_error &) {
        threw = true;
    }
    test::check(threw, "an instant before 1972 is refused");
}

void
test_arrived()
{
    const Stand_in world;
    const Leap_table leap = Leap_table::built_in();
    const Elements &el = k_cases[1];
    const Orbit_start start = orbit_start(world, el);
    const Precise_observer first = precise_observer(world,
        *parse_utc("2026-06-20T04:00:00"), nullptr, leap,
        Earth_orientation());
    const Precise_observer second = precise_observer(world,
        *parse_utc("2026-06-20T04:10:00"), nullptr, leap,
        Earth_orientation());
    Orbit_start arrived;
    const Sky_prediction a =
        predict_precise(world, start, first, 15.0, 0.15, &arrived);
    test::check(std::fabs(arrived.t - (first.t - a.light_time_days)) < 1e-9,
        "the state handed back is at the instant the light left");
    const Sky_prediction direct =
        predict_precise(world, start, second, 15.0, 0.15);
    const Sky_prediction onward =
        predict_precise(world, arrived, second, 15.0, 0.15);
    test::check(3600.0 * sky_separation_deg(direct.ra_deg, direct.dec_deg,
        onward.ra_deg, onward.dec_deg) < 1.0e-6,
        "going on from the state handed back gives the same place");
    // Motion on the sky from the 2 places, taken in either order: the
    // direction of travel is the same, though the second place is earlier.
    double rate = 0.0;
    double pa = 0.0;
    double rate_back = 0.0;
    double pa_back = 0.0;
    sky_motion(a, direct, 10.0, rate, pa);
    sky_motion(direct, a, -10.0, rate_back, pa_back);
    test::check(rate > 0.01 && std::fabs(rate - rate_back) < 1.0e-9,
        "the rate of motion is the same from either end");
    test::check(std::fabs(pa - pa_back) < 0.01,
        "and so is its direction");
    const Sky_prediction none = predict_precise(world, start, first,
        std::numeric_limits<double>::quiet_NaN(), 0.15);
    test::check(std::isnan(none.v_mag),
        "no absolute magnitude gives no magnitude");
}

void
test_no_files()
{
    bool threw = false;
    std::string message;
    try {
        open_assist_ephemeris("/no/such/de440.bsp", "/no/such/sb441-n16.bsp");
    } catch (const std::runtime_error &e) {
        threw = true;
        message = e.what();
    }
    test::check(threw, "files that are not there are refused");
    if (assist_built_in()) {
        test::check(message.find("/no/such/de440.bsp") != std::string::npos,
            "and the message names the file");
    } else {
        test::check(message.find("without ASSIST") != std::string::npos,
            "and the message says the build has no ASSIST");
    }
}

}  // namespace

int
main()
{
    test_state_on_ellipse();
    test_against_two_body();
    test_start_and_observer();
    test_arrived();
    test_no_files();
    return test::test_result();
}
