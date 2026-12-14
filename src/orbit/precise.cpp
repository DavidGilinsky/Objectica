// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          precise.cpp
// Purpose:       The starting state from an orbit's elements, the observer
//                from the ephemeris's Earth and the site, the light-time
//                passes and the astrometric place; and the Ephemeris that
//                stands on ASSIST when it is compiled in. See precise.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "precise.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#ifdef OBJ_WITH_ASSIST
#include "assist_shim.h"
#endif

namespace objectica {

namespace {

constexpr double k_degree = k_pi / 180.0;
constexpr double k_j2000_jd = 2451545.0;

Vec3
minus(const Vec3 &a, const Vec3 &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vec3
plus(const Vec3 &a, const Vec3 &b)
{
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}

double
dot(const Vec3 &a, const Vec3 &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

#ifdef OBJ_WITH_ASSIST

State
state_of(const double s[6])
{
    State out;
    out.position = {s[0], s[1], s[2]};
    out.velocity = {s[3], s[4], s[5]};
    return out;
}

class Assist_ephemeris : public Ephemeris {
public:
    Assist_ephemeris(const std::string &planets, const std::string &asteroids)
    {
        char error[512] = "";
        ephem_ = obj_ephem_open(planets.c_str(), asteroids.c_str(), error,
            sizeof error);
        if (ephem_ == nullptr) {
            throw std::runtime_error(error);
        }
        double first = 0.0;
        double last = 0.0;
        obj_ephem_coverage(ephem_, &first, &last);
        char span[96];
        std::snprintf(span, sizeof span, ", covering JD %.1f to %.1f (TDB)",
            first + OBJ_EPHEM_EPOCH_JD, last + OBJ_EPHEM_EPOCH_JD);
        description_ = std::string(obj_ephem_versions()) + ", with " +
            planets + " and " + asteroids + span;
    }

    ~Assist_ephemeris() override
    {
        obj_ephem_close(ephem_);
    }

    Assist_ephemeris(const Assist_ephemeris &) = delete;
    Assist_ephemeris &operator=(const Assist_ephemeris &) = delete;

    State
    sun(double t) const override
    {
        return body(OBJ_EPHEM_SUN, t);
    }

    State
    earth(double t) const override
    {
        return body(OBJ_EPHEM_EARTH, t);
    }

    State
    moon(double t) const override
    {
        return body(OBJ_EPHEM_MOON, t);
    }

    std::vector<State>
    propagate(const State &start, double t0,
        const std::vector<double> &times) const override
    {
        const double s0[6] = {start.position[0], start.position[1],
            start.position[2], start.velocity[0], start.velocity[1],
            start.velocity[2]};
        std::vector<double> raw(6 * std::max<std::size_t>(times.size(), 1));
        char error[512] = "";
        if (obj_ephem_propagate(ephem_, t0, s0, times.size(), times.data(),
            reinterpret_cast<double (*)[6]>(raw.data()), error,
            sizeof error) != 0) {
            throw std::runtime_error(error);
        }
        std::vector<State> out;
        out.reserve(times.size());
        for (std::size_t i = 0; i < times.size(); ++i) {
            out.push_back(state_of(&raw[6 * i]));
        }
        return out;
    }

    std::string
    description() const override
    {
        return description_;
    }

private:
    State
    body(int which, double t) const
    {
        double s[6];
        if (obj_ephem_body(ephem_, which, t, s) != 0) {
            throw std::out_of_range("the time is outside JPL's files");
        }
        return state_of(s);
    }

    obj_ephem *ephem_ = nullptr;
    std::string description_;
};

#endif  // OBJ_WITH_ASSIST

}  // namespace

double
tdb_days_from_tt(Julian_date tt)
{
    const Julian_date tdb = tdb_from_tt(tt);
    return (tdb.day - k_j2000_jd) + tdb.fraction;
}

bool
assist_built_in()
{
#ifdef OBJ_WITH_ASSIST
    return true;
#else
    return false;
#endif
}

std::string
assist_versions()
{
#ifdef OBJ_WITH_ASSIST
    return obj_ephem_versions();
#else
    return "";
#endif
}

std::unique_ptr<Ephemeris>
open_assist_ephemeris(const std::string &planets, const std::string &asteroids)
{
#ifdef OBJ_WITH_ASSIST
    return std::make_unique<Assist_ephemeris>(planets, asteroids);
#else
    (void)planets;
    (void)asteroids;
    throw std::runtime_error("this program was built without ASSIST "
        "(OBJ_WITH_ASSIST=OFF), so it cannot compute precise positions");
#endif
}

Orbit_start
orbit_start(const Ephemeris &ephemeris, const Elements &elements)
{
    Orbit_start out;
    // The epoch is a whole Julian date in TT; split so that nothing is
    // lost in the step to TDB.
    const double whole = std::floor(elements.epoch_jd_tt);
    out.t = tdb_days_from_tt({whole, elements.epoch_jd_tt - whole});
    const State on_ellipse =
        heliocentric_state(elements, elements.epoch_jd_tt);
    const State sun = ephemeris.sun(out.t);
    out.barycentric.position = plus(on_ellipse.position, sun.position);
    out.barycentric.velocity = plus(on_ellipse.velocity, sun.velocity);
    return out;
}

Precise_observer
precise_observer(const Ephemeris &ephemeris, Utc_time utc,
    const Geodetic *site, const Leap_table &leap_seconds,
    const Earth_orientation &orientation)
{
    const auto leap = leap_seconds.lookup(utc);
    if (!leap) {
        throw std::domain_error("precise_observer: UTC before 1972 is not "
            "handled");
    }
    Precise_observer out;
    out.leap_seconds_confirmed = leap->confirmed;
    out.t = tdb_days_from_tt(tt_from_utc(utc, leap->seconds));
    out.barycentric_au = ephemeris.earth(out.t).position;
    if (site != nullptr) {
        // The site's vector is in the Earth's own celestial axes (GCRS),
        // which are parallel to the barycentric ones for this purpose.
        const Site_position place =
            site_in_gcrs(*site, utc, leap_seconds, orientation);
        for (int k = 0; k < 3; ++k) {
            out.barycentric_au[k] += place.gcrs_m[k] / k_au_m;
        }
    }
    return out;
}

Sky_prediction
predict_precise(const Ephemeris &ephemeris, const Orbit_start &start,
    const Precise_observer &observer, double h, double g,
    Orbit_start *arrived)
{
    // The light seen at the observer's time left the body earlier, by the
    // distance over the speed of light. The first pass takes the body at
    // the time of observation; each later pass moves it back by the
    // light-time of the pass before. A pass is wrong by the one before
    // times the body's speed over light's, about 1e-4, so the third is
    // good to 1e-12 au. Each pass starts where the last one stopped.
    Orbit_start at = start;
    double light_time = 0.0;
    Vec3 line{};
    double delta = 0.0;
    for (int pass = 0; pass < 3; ++pass) {
        const double t = observer.t - light_time;
        at.barycentric = ephemeris.propagate(at.barycentric, at.t, {t})[0];
        at.t = t;
        line = minus(at.barycentric.position, observer.barycentric_au);
        delta = norm(line);
        light_time = delta / k_light_au_per_day;
    }
    if (!(delta > 0.0)) {
        throw std::runtime_error("predict_precise: the body is at the "
            "observer");
    }
    if (arrived != nullptr) {
        *arrived = at;
    }
    const Vec3 sun_to_object =
        minus(at.barycentric.position, ephemeris.sun(at.t).position);

    Sky_prediction out;
    out.delta_au = delta;
    out.r_au = norm(sun_to_object);
    out.light_time_days = light_time;
    double ra = std::atan2(line[1], line[0]) / k_degree;
    if (ra < 0.0) {
        ra += 360.0;
    }
    out.ra_deg = ra;
    out.dec_deg = std::asin(std::clamp(line[2] / delta, -1.0, 1.0)) / k_degree;
    // The angle at the body between the Sun and the observer.
    const double cos_phase = dot(sun_to_object, line) / (out.r_au * delta);
    const double phase = std::acos(std::clamp(cos_phase, -1.0, 1.0));
    out.phase_deg = phase / k_degree;
    if (std::isfinite(h)) {
        out.v_mag = hg_magnitude(h, std::isfinite(g) ? g : k_default_slope,
            out.r_au, delta, phase);
    }
    return out;
}

}  // namespace objectica
